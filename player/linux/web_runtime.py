"""Package a tested native Linux runtime for the Bunker web builder on Linux."""
import argparse
import gzip
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tarfile
import tempfile

from bunker_runtime import add_bunker, check
from stage import FIREBASE_LINUX_SHA256, GRPC_LINUX_SHA256, UNITY_FILES, check_assembly
from upscalers import build_upscalers
import game_regions

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
sys.path.insert(0, str(ROOT / "release"))
import reuse


def digest(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def build_shader_builder(out):
    """Compile the program that prepares the game's shaders before it starts (launcher/shaders.go)."""
    subprocess.run([os.environ.get("CXX", "c++"), "-std=c++17", "-O2", "-static-libstdc++", "-static-libgcc",
                    HERE / "shader-builder.cpp", "-o", out, "-lGL", "-lX11", "-pthread"], check=True)


def package(args):
    version = (ROOT / "launcher/VERSION").read_text().strip()
    lock = json.loads((ROOT / "bunker.lock.json").read_bytes())["bunker"]
    if not re.fullmatch(r"\d+\.\d+\.\d+", version):
        raise ValueError("Expected a release version")
    data = "Reincarnation_Data/"
    # Explicit distribution inputs. Everything else in a stage derives from the user's APK.
    members = {
        "GameAssembly.so": args.assembly_sha256,
        "Reincarnation.x86_64": UNITY_FILES["LinuxPlayer"],
        "UnityPlayer.so": UNITY_FILES["UnityPlayer.so"],
        data + "Resources/unity default resources": UNITY_FILES["Data/Resources/unity default resources"],
        data + "Native/libgrpc_csharp_ext.x64.so": GRPC_LINUX_SHA256,
        data + "Native/FirebaseCppApp-9_6_0.so": FIREBASE_LINUX_SHA256,
    }
    if args.server and digest(args.server) != lock["server"]["linux-x86_64"]["sha256"]:
        raise ValueError(f"Unexpected upstream Bunker server: {args.server}")
    args.out.mkdir(parents=True, exist_ok=True)
    plan = json.loads(args.game_plan.read_bytes())
    region = game_regions.identify(plan["apkSHA256"])
    if plan.get("region", "global") != region:
        raise ValueError("Game plan region does not match its APK")
    suffix = "-jp" if region == "jp" else ""
    if args.reuse:
        # The graphics plugins of the previous release, and its GameAssembly.so and Bunker window unless there are new ones.
        new, expected = args.assembly, args.assembly_sha256
        if new and digest(new) != expected:
            raise ValueError(f"Unexpected release input: {new}")
        args.stage = args.out / "previous"
        versions = reuse.unpack_linux(args.reuse.resolve(), region, args.bunker, args.stage, assembly=new, window=args.window)
        built = [name for name, given in (("GameAssembly.so", new), ("the Bunker window", args.window)) if given]
        args.window = args.window or args.stage
        members["GameAssembly.so"] = digest(args.stage / "GameAssembly.so")
        args.remill_license = args.stage / "licenses/Remill-LICENSE"
        print(f"{'Everything but ' + ' and '.join(built) if built else 'Game code'} of reincomp {versions[1]}: none of its sources changed", flush=True)
    check_assembly(args.stage / "GameAssembly.so", region)
    name = f"reincomp-linux{suffix}-x86_64-{version}.tar.gz"
    target = args.out / name
    with tempfile.TemporaryDirectory(dir=args.out) as tmp:
        work = Path(tmp)
        runtime = work / "runtime"
        for name_in_kit, expected in members.items():
            src = args.stage / name_in_kit
            if digest(src) != expected:
                raise ValueError(f"Unexpected release input: {src}")
            dest = runtime / name_in_kit
            dest.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(src, dest)
            dest.chmod(0o755 if name_in_kit == "Reincarnation.x86_64" else 0o644)
        for sdk in ("firebase", "grpc"):
            shutil.copytree(args.stage / "licenses" / sdk, runtime / "licenses" / sdk)
        for notice in ("LICENSE", "THIRD-PARTY.md"):
            shutil.copyfile(ROOT / notice, runtime / "licenses" / notice)
        for src, notice_name in ((args.bunker / "LICENSE", "Bunker-LICENSE"),
                          (args.bunker / "upstream/lunar-tear/LICENSE", "Lunar-Tear-LICENSE"),
                          (args.remill_license, "Remill-LICENSE")):
            shutil.copyfile(src, runtime / "licenses" / notice_name)
        scripts = runtime / "tools"
        scripts.mkdir()
        for src in (HERE / "web_launch.py", HERE / "bundle_worker.py",
                    *(HERE.parent / "native" / f for f in ("package_assets.py", "desktop_bundles.py", "desktop_shader.py"))):
            shutil.copyfile(src, scripts / src.name)

        # Use an unpacked python-build-standalone install_only distribution. Install the
        # converter into a clean prefix using the release wheels, never a user's environment.
        python = args.python_prefix / "bin/python3.12"
        if subprocess.check_output([python, "-IS", "-c", "import sys;print(sys.version.split()[0])"], text=True).strip() != "3.12.14":
            raise ValueError("Expected python-build-standalone CPython 3.12.14")
        prefix = runtime / "python"
        (prefix / "bin").mkdir(parents=True)
        shutil.copy2(python.resolve(), prefix / "bin/python3")
        lib = prefix / "lib/python3.12"
        shutil.copytree(args.python_prefix / "lib/python3.12", lib,
                        ignore=shutil.ignore_patterns("site-packages", "__pycache__", "*.pyc", "test", "tests"))
        shutil.copy2(args.python_prefix / "lib/libpython3.12.so.1.0", prefix / "lib")
        subprocess.run([python, "-Im", "pip", "install", "--no-index", "--only-binary=:all:",
                        "--find-links", str(args.wheels), "--no-compile", "--target", str(lib / "site-packages"),
                        "-r", str(HERE / "converter-requirements.txt")], check=True)
        # Console entry points generated by pip refer to the build host's Python.
        # The converter imports the modules directly.
        entrypoints = lib / "site-packages/bin"
        if entrypoints.is_dir():
            shutil.rmtree(entrypoints)
        # No Python of the runtime runs the system's `file` (issue 21): the import below fails if one does.
        shutil.copyfile(HERE / "sitecustomize.py", lib / "site-packages/sitecustomize.py")
        no_file = work / "no-file"
        no_file.mkdir()
        (no_file / "file").write_text("#!/bin/sh\nkill -s SYS $PPID\nexit 1\n")
        (no_file / "file").chmod(0o755)
        subprocess.run([prefix / "bin/python3", "-IB", "-c", "import UnityPy, texture2ddecoder, lz4.block"], check=True,
                       env={**os.environ, "PATH": f"{no_file}{os.pathsep}{os.environ.get('PATH', '')}"})
        subprocess.run([prefix / "bin/python3", "-IB", HERE.parent / "native/prepare-common-strings.py",
                        scripts / "unity-common-strings.json"], check=True)
        # The launcher, Pod Programs with its packages, and the Archive helper.
        add_bunker(runtime, args.bunker, work / "bunker-build", args.wheels, args.go, args.window, args.game_plan)
        build_shader_builder(scripts / "shader-builder")
        if args.reuse:
            reuse.copy_graphics(args.stage, runtime)
        elif not args.without_upscalers:
            build_upscalers(runtime, args.upscaler_work.resolve())
        check(runtime)
        packed = work / "download"
        with packed.open("wb") as dest, gzip.GzipFile(filename="", fileobj=dest, mode="wb", mtime=0, compresslevel=5) as gz, tarfile.open(fileobj=gz, mode="w|") as tar:
            for path in sorted(runtime.rglob("*")):
                if path.is_dir():
                    continue
                rel = path.relative_to(runtime).as_posix()
                info = tarfile.TarInfo(rel)
                info.size = path.stat().st_size
                info.mode = 0o755 if path.stat().st_mode & 0o111 else 0o644
                with path.open("rb") as src:
                    tar.addfile(info, src)
        pin = dict(reincompVersion=version, bunkerVersion=lock["release"].removeprefix("v"),
                   asset=name, sha256=digest(packed), size=packed.stat().st_size)
        packed.replace(target)
        (args.out / f"linux{suffix}-release.json").write_text(json.dumps(pin, indent=2) + "\n")
        print(json.dumps(pin), flush=True)


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    for key in ("python-prefix", "wheels", "bunker", "out"):
        p.add_argument("--" + key, type=Path, required=True)
    p.add_argument("--stage", type=Path)
    p.add_argument("--remill-license", type=Path)
    p.add_argument("--reuse", type=Path, help="the previous release's runtime archive: take its game code, graphics plugins and "
                                              "Bunker window if none of their sources changed (release/reuse.py)")
    p.add_argument("--assembly", type=Path, help="with --reuse: a GameAssembly.so built from this checkout, when only its own sources "
                                                 "changed (ADAPTER in release/reuse.py); give --assembly-sha256 too. With a new --window, WINDOW may change too")
    p.add_argument("--server", type=Path, help="optionally verify a previously downloaded upstream server")
    p.add_argument("--game-plan", type=Path, required=True, help="game-plan.json of the browser kit pinned in bunker.lock.json")
    p.add_argument("--window", type=Path, help="folder with bunker-window and webkit/ (default: a runtime without the Bunker window)")
    p.add_argument("--go", help="Go 1.25, to compile the server, launcher and Archive helper (default: go on PATH)")
    p.add_argument("--assembly-sha256", help="SHA-256 of the gameplay-tested GameAssembly.so")
    p.add_argument("--upscaler-work", type=Path, default=ROOT / "build-output/linux-upscalers")
    p.add_argument("--without-upscalers", action="store_true", help="omit the optional FSR and DLSS plugin")
    a = p.parse_args()
    if a.reuse and any((a.stage, a.remill_license, a.without_upscalers)):
        p.error("--reuse replaces --stage, --remill-license and the upscaler build")
    if bool(a.assembly) != bool(a.reuse and a.assembly_sha256):
        p.error("--assembly goes with --reuse and --assembly-sha256")
    if not a.reuse and not all((a.stage, a.remill_license, a.assembly_sha256)):
        p.error("give --stage, --assembly-sha256 and --remill-license, or --reuse")
    package(a)
