"""Build the optional Ryujinx homebrew profile support without editing the checkout.

Requires a Ryubing 1.4.0 source tree and its normal .NET 10 build prerequisites.
"""
from __future__ import annotations

import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import tempfile
import xml.etree.ElementTree as ET


HERE = Path(__file__).resolve().parent
TRANSLATOR = "ARMeilleure/Translation/Translator.cs"
HOST = "Ryujinx.Cpu/Jit/MemoryManagerHostMapped.cs"
SHADER = "Ryujinx.Graphics.Gpu/Shader/ShaderCache.cs"
APP = "Ryujinx/Headless/Windows/WindowBase.cs"
BSD = "Ryujinx.HLE/HOS/Services/Sockets/Bsd/IClient.cs"
# Match the files from a2b812725bc48c27f7bab7cf45b3c41a127f1019.
SOURCES = {
    APP: "f6a5165255f617fb51b42c08ee5ed3ed8439b27e42ddd90d12e7a9b40c9b1fbc",
    BSD: "719fbb930ae670513280b837d381f8a38304d099f8ea17103a8e3c727b57d767",
    TRANSLATOR: "565260a5fbf203d14dc65d38788e18d415a33920b9354d5b919ee71ce2ec9080",
    HOST: "5cc44b3fe6f00adb10101a559cae0e2619519e628245138f7813b6e1c5204860",
    SHADER: "76ed94effa371eed8cffecdfab50aa5b33a7753212dae4de7c8e30e812edec48",
}


def change(src: str, mark: str, *, before="", after="", replace=None) -> str:
    if src.count(mark) != 1:
        raise ValueError(f"Expected one occurrence of {mark!r}")
    return src.replace(mark, before + (mark if replace is None else replace) + after)


def patch_translator(src: str) -> str:
    src = change(src, "        private readonly IJitMemoryAllocator _allocator;",
                 before="        private readonly Warmup _warmup;\n")
    src = change(src, "            FunctionTable.Fill = (ulong)Stubs.SlowDispatchStub;",
                 after="\n            _warmup = Warmup.Attach(this);")
    src = change(src, "                Queue.Dispose();", before="                _warmup?.Dispose();\n")
    src = change(src, "                func = Translate(address, mode, highCq: false);",
                 before="                long started = _warmup == null ? 0 : Stopwatch.GetTimestamp();\n")
    src = change(src, "                RegisterFunction(address, func);", after="""
                if (mode == ARMeilleure.State.ExecutionMode.Aarch64)
                {
                    _warmup?.Observe(address, started);
                }""")
    return change(src, "            ulong[] overlapAddresses = [];",
                  before="            using var pause = _warmup?.BeginInvalidate();\n")


def patch_host(src: str) -> str:
    src = change(src, "            UnmapEvent?.Invoke(va, size);", before="""\
            if (ARMeilleure.Translation.Warmup.TryGet(this, out var warm))
            {
                warm.Remove(va, size);
            }
""")
    return change(src, """\
        public void Reprotect(ulong va, ulong size, MemoryPermission protection)
        {
            // TODO""", replace="""\
        public void Reprotect(ulong va, ulong size, MemoryPermission protection)
        {
            if (ARMeilleure.Translation.Warmup.TryGet(this, out var warm))
            {
                warm.Remove(va, size);
                if (protection == MemoryPermission.ReadAndExecute && size >= 0x100000 &&
                    size <= 0x10000000 && IsRangeMapped(va, size))
                {
                    warm.Ready(va, size, () => System.Convert.ToHexString(
                        System.Security.Cryptography.SHA256.HashData(GetSpan(va, (int)size))));
                }
            }""")


def patch_shader(src: str) -> str:
    return change(src, "            return GraphicsConfig.EnableShaderCache && GraphicsConfig.TitleId != null",
                  before="""\
            string custom = System.Environment.GetEnvironmentVariable("NX_SHADER_DIRECTORY");
            if (GraphicsConfig.EnableShaderCache && GraphicsConfig.TitleId == null &&
                !string.IsNullOrEmpty(custom) && Path.IsPathFullyQualified(custom))
            {
                return custom;
            }
""")


def patch_poll(src: str) -> str:
    # A zero-timeout poll is a readiness check. Sleeping after an empty
    # result stalls every Python event loop callback by a full 50 ms.
    return change(src, """\
                    // If we are here, that mean nothing was available, sleep for 50ms
                    context.Device.System.KernelContext.Syscall.SleepThread(50 * 1000000);""", replace="""\
                    long remaining = budgetLeftMilliseconds - PerformanceCounter.ElapsedMilliseconds;
                    if (timeout == 0 || remaining <= 0 || IsUnexpectedLinuxError(errno))
                    {
                        break;
                    }

                    long interval = timeout is > 0 and <= 50 ? 1 : 50;
                    context.Device.System.KernelContext.Syscall.SleepThread(Math.Min(remaining, interval) * 1000000);""")


def patch_app(src: str) -> str:
    # In --no-gui mode a homebrew svcExitProcess can otherwise leave an
    # empty host loop alive forever. Use Ryujinx's own kernel process check,
    # and only when the private single-game launcher explicitly asks for it.
    # A threaded renderer stops its backend and joins it from Dispose.
    # The backend itself cannot reach FinalizeWindowRenderer until that
    # has happened. Let the owning SDL thread perform the Vulkan shutdown
    # after the CPU has stopped, as in the graphical AppHost.
    src = change(src, "            FinalizeWindowRenderer();", replace="""\
            if (!CloseThreadedVulkan)
            {
                FinalizeWindowRenderer();
            }""")
    src = change(src, "        protected virtual void Dispose(bool disposing)", before="""\
        private bool CloseThreadedVulkan => this is VulkanWindow && Device?.Gpu.Renderer is ThreadedRenderer
            && System.Environment.GetEnvironmentVariable("NX_EXIT_ON_GUEST_END") == "1";

""")
    src = change(src, "                SDL3Driver.Instance.UnregisterWindow(_windowId);", before="""\
                if (CloseThreadedVulkan)
                {
                    Device.DisposeGpu();
                }
""")
    return change(src, """\
            while (_isActive)
            {
                UpdateFrame();""", before="""\
            bool stopWithGuest = System.Environment.GetEnvironmentVariable("NX_EXIT_ON_GUEST_END") == "1"
                                 && Device.Processes.ActiveApplication != null;
            int nextCheck = 0;
""", after="""
                if (stopWithGuest && ++nextCheck >= 300)
                {
                    if (Device.Processes.ActiveApplication == null)
                    {
                        _isActive = false;
                        break;
                    }
                    nextCheck = 0;
                }
""")


def prepare(source: Path, temp: Path) -> Path:
    project = ET.Element("Project")
    # The pinned HLE tree's JsonWebTokens dependency otherwise brings in
    # Microsoft.Bcl.Cryptography 10.0.2 (GHSA-jhxf-6qff-p2jg).
    hle = ET.SubElement(project, "ItemGroup", Condition="'$(MSBuildProjectName)' == 'Ryujinx.HLE'")
    ET.SubElement(hle, "PackageVersion", Include="Microsoft.Bcl.Cryptography", Version="10.0.16")
    ET.SubElement(hle, "PackageReference", Include="Microsoft.Bcl.Cryptography")
    for file, patch in ((APP, patch_app), (TRANSLATOR, patch_translator), (HOST, patch_host), (SHADER, patch_shader), (BSD, patch_poll)):
        name, relative = file.split("/", 1)
        code = (source / "src" / file).read_text(encoding="utf-8-sig")
        if hashlib.sha256(code.encode()).hexdigest() != SOURCES[file]:
            raise ValueError(f"Unexpected {file}. Use the revision in README.md.")
        staged = temp / Path(file).name
        staged.write_text(patch(code), encoding="utf-8")
        group = ET.SubElement(project, "ItemGroup", Condition=f"'$(MSBuildProjectName)' == '{name}'")
        ET.SubElement(group, "Compile", Remove=relative)
        ET.SubElement(group, "Compile", Include=str(staged), Link=relative)
        if file == TRANSLATOR:
            ET.SubElement(group, "Compile", Include=str(HERE / "Warmup.cs"), Link="Translation/Warmup.cs")
    targets = temp / "profile.targets"
    ET.ElementTree(project).write(targets, encoding="utf-8")
    return targets


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("source", type=Path)
    ap.add_argument("output", type=Path, help="empty directory for the local emulator")
    ap.add_argument("--dotnet", default="dotnet")
    ap.add_argument("--no-restore", action="store_true", help="use a prepared build tree")
    args = ap.parse_args()
    source = args.source.resolve()
    dest = args.output.resolve()
    if dest.exists() and (not dest.is_dir() or any(dest.iterdir())):
        ap.error("Choose an empty output directory.")
    if dest.is_relative_to(source):
        ap.error("Keep the output outside the emulator source tree.")
    with tempfile.TemporaryDirectory(prefix="switch-profile-") as tmp:
        targets = prepare(source, Path(tmp))
        cmd = [args.dotnet, "build", str(source / "src/Ryujinx/Ryujinx.csproj"),
               "--configuration", "Release", "--runtime", "win-x64", "--output", str(dest),
               "-p:Version=1.4.0", "-p:GeneratePackageOnBuild=false",
               f"-p:CustomAfterMicrosoftCommonTargets={targets}"]
        if args.no_restore:
            cmd.append("--no-restore")
        subprocess.run(cmd, cwd=source, check=True)
    for library in ("Ryujinx.exe", "Ryujinx.Cpu.dll", "Ryujinx.Graphics.Gpu.dll", "ARMeilleure.dll"):
        if not (dest / library).is_file():
            raise FileNotFoundError(dest / library)
    dependencies = json.loads((dest / "Ryujinx.deps.json").read_text(encoding="utf-8-sig"))
    if "Microsoft.Bcl.Cryptography/10.0.16" not in dependencies["libraries"]:
        raise ValueError("Stale package assets. Run the build with restore into an empty output.")
    # Require the corresponding patched runtime even if the SDK targets 10.0.0.
    runtime = dest / "Ryujinx.runtimeconfig.json"
    config = json.loads(runtime.read_text(encoding="utf-8-sig"))
    framework = config["runtimeOptions"]["framework"]
    if framework["name"] != "Microsoft.NETCore.App":
        raise ValueError("Expected a .NET runtime-dependent build.")
    if tuple(map(int, framework["version"].split("."))) < (10, 0, 16):
        framework["version"] = "10.0.16"
        runtime.write_text(json.dumps(config, indent=2) + "\n", encoding="utf-8")
    print(dest / "Ryujinx.exe")


if __name__ == "__main__":
    main()
