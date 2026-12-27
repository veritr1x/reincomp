"""Cross-build Bunker's own Go server for the libnx runtime.

Run in the prepared Bunker server module with Go 1.27.5 on PATH. The overlay
affects just this invocation. No changes to GOROOT or Bunker are necessary.
"""

from __future__ import annotations

import argparse
import base64
import json
import os
from pathlib import Path
import re
import struct
import subprocess
import tempfile


# Go reserves the ARM64 platform register R18. The loader sets it to the
# calling thread's NX context. Use IP0/IP1, which are scratch in these leaf
# system-call stubs, to preserve LR and enter the libnx adapter. Use WORD for
# the call so the assembler keeps the syscall's original NOFRAME semantics.
ENTER = """MOVD R30, R16
    WORD $0xf9400251 // ldr x17, [x18]
    WORD $0xd63f0220 // blr x17
    MOVD R16, R30"""
ASM = ("runtime/sys_linux_arm64.s",
       "syscall/asm_linux_arm64.s", "internal/runtime/syscall/linux/asm_linux_arm64.s")


def compass(markup: str) -> str:
    """Inline Bunker's cross-SVG symbol references for the small renderer."""
    def symbol(name: str) -> str:
        match = re.search(r'<symbol id="' + name + r'"[^>]*>(.*?)</symbol>', markup, re.DOTALL)
        if not match:
            raise RuntimeError(f"Check Bunker's {name} symbol")
        return match.group(1)

    emblem = '<g transform="translate(100 110) scale(2)">' + symbol("emblem") + "</g>"
    dial = re.sub(r'<use href="#emblem"[^>]*/>', lambda _: emblem, symbol("compass"))
    svg = ('<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 400 400" width="400" height="400" '
           'stroke="#898470" stroke-width="2.4" fill="none">' + symbol("orbit") + dial + '</svg>')
    return "data:image/svg+xml;base64," + base64.b64encode(svg.replace("currentColor", "#898470").encode()).decode()


def overlay(root: Path, work: Path, programs: Path, test_only: bool = False) -> Path:
    paths = {}

    def put(source: Path, text: str) -> None:
        dest = work / source.relative_to(root)
        dest.parent.mkdir(parents=True, exist_ok=True)
        dest.write_text(text, encoding="utf-8")
        paths[str(source)] = str(dest)

    for part in ASM:
        source = root / "src" / part
        text = source.read_text(encoding="utf-8")
        if re.search(r"\bR1[678]\b", re.sub(r"//[^\n]*", "", text)):
            raise RuntimeError(f"Check register usage in {part} before using this toolchain")
        text, n = re.subn(r"(?m)^[ \t]*SVC[ \t]*(?://[^\n]*)?$", "\t" + ENTER, text)
        if not n:
            raise RuntimeError(f"No ARM64 syscall stubs in {part}")
        put(source, text)
    # Like the existing iOS/ARM64 port, avoid sparse reservations for a
    # 48-bit desktop and large default arenas on a memory-constrained device.
    alloc = root / "src/runtime/malloc.go"
    text = alloc.read_text(encoding="utf-8")
    for key, value in (("heapAddrBits", 40), ("logHeapArenaBytes", 22)):
        text, n = re.subn(rf"(?m)^\s*{key} = .+$", f"\n\t{key} = {value}", text)
        if n != 1:
            raise RuntimeError(f"Go runtime changed: check {key}")
    put(alloc, text)
    if test_only:
        paths.clear()  # Host tests must run with their native Go runtime.
    # Include the on-device web view in the server binary so it can render
    # the same Overview as Bunker's mobile and desktop launchers.
    src = Path(__file__).resolve().with_name("browser")
    cmd = Path.cwd() / "cmd/bunker-server"
    if not (cmd / "main.go").is_file():
        raise RuntimeError("Run this command in the prepared Bunker server module")
    main = (cmd / "main.go").read_text(encoding="utf-8")
    start = "fmt.Println(mobile.Ports())"
    if main.count(start) != 1:
        raise RuntimeError("Check the Bunker startup sequence")
    # Publish the optional mesh cache before Unity registers its file loader.
    ready = "prepareSwitchFields(*assets)\n\tgo runSwitchBrowser(*data, *assets)\n\t"
    (work / "main.go").write_text(main.replace(start, ready + start), encoding="utf-8")
    paths[str(cmd / "main.go")] = str(work / "main.go")
    overview = Path.cwd() / "mobile/overview"
    page = overview / "page.go"
    text = page.read_text(encoding="utf-8")
    if text.count("p.Art = images(") != 1:
        raise RuntimeError("Check the new Overview image cache inputs")
    (work / "page.go").write_text(text.replace("p.Art = images(", "p.Art = cachedImages("), encoding="utf-8")
    paths[str(page)] = str(work / "page.go")
    paths[str(overview / "switch_cache.go")] = str(src / "overview/cache.go")
    for source in src.glob("*.go"):
        if test_only or not source.name.endswith("_test.go"):
            paths[str(cmd / ("switch_" + source.name))] = str(source)
    web = work / "web.go"
    web.write_text("package main\nconst homeCSS = " +
                   json.dumps((src / "home.css").read_text(encoding="utf-8"), ensure_ascii=False) +
                   "\nconst compassArt = " + json.dumps(compass((overview / "home.html").read_text(encoding="utf-8"))) +
                   "\nconst panelCSS = " +
                   json.dumps((src / "panel.css").read_text(encoding="utf-8"), ensure_ascii=False) +
                   "\nconst podHTML = " + json.dumps(programs.read_text(encoding="utf-8"), ensure_ascii=False) + "\n",
                   encoding="utf-8")
    paths[str(cmd / "switch_web.go")] = str(web)
    config = work / "overlay.json"
    config.write_text(json.dumps({"Replace": paths}), encoding="utf-8")
    return config


def validate(image: bytes) -> None:
    if image[:6] != b"\x7fELF\x02\x01" or struct.unpack_from("<HH", image, 16) != (3, 183):
        raise ValueError("Expected an ARM64 PIE")
    sections = struct.unpack_from("<Q", image, 40)[0]
    length, count = struct.unpack_from("<HH", image, 58)
    calls = 0
    for i in range(count):
        _, kind, flags, _, pos, size = struct.unpack_from("<II4Q", image, sections + i * length)
        if kind == 4:  # SHT_RELA
            for _, relocation, _ in struct.iter_unpack("<QQq", image[pos:pos + size]):
                if relocation != 1027:  # R_AARCH64_RELATIVE
                    raise ValueError(f"Unsupported relocation {relocation}")
        if flags & 4 and kind == 1:  # SHF_EXECINSTR, SHT_PROGBITS
            part = image[pos:pos + size]
            calls += part.count(struct.pack("<II", 0xF9400251, 0xD63F0220))
            if any((op & 0xFFE0001F) == 0xD4000001 for op, in struct.iter_unpack("<I", part)):
                raise ValueError("An unported system call remains in the server")
    if not calls:
        raise ValueError("Missing Switch runtime adapter")


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("output", type=Path, nargs="?")
    ap.add_argument("--test-only", action="store_true", help="run the browser tests on the build host")
    ap.add_argument("--version", required=True)
    ap.add_argument("--programs", type=Path, required=True, help="HTML produced by prepare_browser.py")
    args = ap.parse_args()
    if not args.output and not args.test_only:
        ap.error("specify the output ELF or --test-only")
    root = Path(subprocess.check_output(["go", "env", "GOROOT"], text=True).strip())
    if not (root / "VERSION").read_text().startswith("go1.27."):
        ap.error("This adapter requires Go 1.27.5")
    env = dict(os.environ, GOOS="linux", GOARCH="arm64", CGO_ENABLED="0")
    with tempfile.TemporaryDirectory() as tmp:
        work = Path(tmp)
        config = overlay(root, work, args.programs, args.test_only)
        mod = work / "switch.mod"
        mod.write_text(Path("go.mod").read_text(encoding="utf-8").replace("go 1.25.8", "go 1.27.5") +
                       "\nrequire github.com/go-webengine/engine v0.55.13\n", encoding="utf-8")
        mod.with_suffix(".sum").write_text(Path("go.sum").read_text(encoding="utf-8") +
                                            Path(__file__).with_name("browser").joinpath("switch.sum").read_text(encoding="utf-8"),
                                            encoding="utf-8")
        if args.test_only:
            subprocess.run(["go", "test", "-v", "-buildvcs=false", "-tags=webengine_nonet",
                            "-mod=mod", "-modfile", str(mod), "-overlay", str(config),
                            "./cmd/bunker-server"], check=True)
            return
        flags = "-s -w -X lunar-tear/server/internal/bunkerversion.Version=" + args.version
        subprocess.run(["go", "build", "-buildvcs=false", "-buildmode=pie", "-trimpath",
                        "-mod=mod", "-modfile", str(mod), "-tags=webengine_nonet",
                        "-overlay", str(config), "-ldflags", flags, "-o", str(work / "server"),
                        "./cmd/bunker-server"], env=env, check=True)
        image = (work / "server").read_bytes()
        validate(image)
        args.output.write_bytes(image)


if __name__ == "__main__":
    main()
