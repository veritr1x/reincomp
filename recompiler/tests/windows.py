"""Compile and run the native tests of the Windows player: windows.py [COMPILER] [--keep-going]"""
import argparse
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]
PLAYER = "player/native/tests/"
RUNTIME = "-DADDRESS_SIZE_BITS=64 -Ithird_party/remill-include "
FOLDER = object()  # stands for an empty folder the test may write to

# What follows "-std=c++17" for each test, then the arguments of the test itself.
CASES = (
    ("-static recompiler/tests/windows-octo-write.cpp", FOLDER),
    ("-static recompiler/tests/windows-octo-library.cpp -lbcrypt", FOLDER),
    ("-O2 -static recompiler/native/tests/trace-map.cpp",),
    ("-O2 -static " + PLAYER + "field-step.cpp",),
    ("-O2 -static " + PLAYER + "story-text-pace.cpp",),
    ("-O2 -static " + PLAYER + "follower-pace.cpp",),
    ("-O2 -static " + PLAYER + "present-sync.cpp",),
    ("-O2 -static " + PLAYER + "frame-limit.cpp",),
    ("-O2 -static " + PLAYER + "first-game-window.cpp",),
    ("-O2 -static " + PLAYER + "borderless-window.cpp -lgdi32",),
    ("-O2 -static " + PLAYER + "live-display.cpp",),
    ("-O2 -static " + PLAYER + "fsr31-live.cpp",),
    ("-O2 -static " + PLAYER + "fsr31-motion.cpp",),
    ("-O2 -static " + PLAYER + "fsr31-timing.cpp",),
    ("-O2 -static " + RUNTIME + "-Ihost " + PLAYER + "registry-file.cpp host/windows_shared_preferences.cpp"
     " host/windows_android_id.cpp -ladvapi32",),
    ("-O2 -static " + RUNTIME + PLAYER + "gc-suspension.cpp host/filesystem.cpp host/growdown_memory.cpp"
     " runtime/runtime.cpp -latomic -lbcrypt",),
    ("-O2 -static -UREINCOMP_JP " + PLAYER + "desktop-input.cpp -ldinput8 -ldxguid -lhid",),
    ("-O2 -static -DREINCOMP_JP " + PLAYER + "desktop-input.cpp -ldinput8 -ldxguid -lhid",),
    ("-O2 -static " + PLAYER + "pad-native.cpp",),
    ("-O2 -static " + PLAYER + "mouse-cursor.cpp -lgdi32",),
    ("-O2 -static -DREINCOMP_BUNKER_MODULES -DREINCOMP_VIEW_REVISION=1 " + PLAYER + "bunker-view.cpp"
     " host/bunker_view.cpp -lole32 -luuid -lshell32",),
    ("-O2 -static " + PLAYER + "scene-shadows.cpp player/native/scene-shadows.cpp",),
    ("-O2 -static " + PLAYER + "fsr4-gpu.cpp",),
    ("-O2 -static " + PLAYER + "dlss-sharpen.cpp",),
    ("-O2 -static " + PLAYER + "frame-times.cpp",),
    ("-O2 -static " + PLAYER + "script-lookup.cpp",),
    ("-O2 -static " + PLAYER + "real-time-battle.cpp",),
    ("-O2 -static " + PLAYER + "hdr-output.cpp -lopengl32 -lgdi32 -ldxgi -ld3d11 -ldcomp",),
    ("-O2 -static " + PLAYER + "hdr-vulkan.cpp -lopengl32 -lgdi32",),
    ("-O2 -static " + PLAYER + "gpu-choice.cpp -lopengl32 -lgdi32",),
    ("-O2 -static " + PLAYER + "gpu-choice.cpp -lopengl32 -lgdi32", "--cache", FOLDER),
    ("-O2 -static " + PLAYER + "battle-programs.cpp", FOLDER),
    ("-O2 -static " + PLAYER + "battle-cleanup.cpp",),
    ("-O2 -static " + PLAYER + "battle-entry.cpp",),
    ("-O2 -static " + PLAYER + "battle-results.cpp",),
    ("-O2 -static " + PLAYER + "liveness-walk.cpp",),
    ("-O2 -static -DREINCOMP_JP " + PLAYER + "battle-entry.cpp",),
    ("-O2 -static -DREINCOMP_JP " + PLAYER + "battle-results.cpp",),
    ("-O2 -static " + PLAYER + "field-load-queue.cpp",),
    ("-O2 -static " + PLAYER + "unity-semaphores.cpp -lsynchronization",),
    ("-O2 -static -municode " + PLAYER + "shared-folders.cpp -lsynchronization", FOLDER),
    ("-O2 -static " + PLAYER + "bone-chains.cpp",),
    ("-O2 -static " + PLAYER + "lookups.cpp",),
    ("-O2 -static " + RUNTIME + PLAYER + "gc-mark.cpp",),
    ("-O2 -static " + PLAYER + "live-objects.cpp",),
)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("compiler", nargs="?", default="g++")
    parser.add_argument("--keep-going", action="store_true", help="run the tests after a failed one and list the failed ones")
    args = parser.parse_args()
    # host/bunker_view.cpp includes Microsoft's header, which is not kept in this repository.
    subprocess.run([sys.executable, str(ROOT / "build/webview2_header.py")], check=True)
    failed = []
    with tempfile.TemporaryDirectory() as directory:
        for number, (build, *arguments) in enumerate(CASES):
            source = next(word for word in build.split() if word.endswith(".cpp"))
            print(source, flush=True)
            folder = Path(directory) / str(number)
            folder.mkdir()
            binary = folder / (Path(source).stem + ".exe")
            try:
                subprocess.run([args.compiler, "-std=c++17", *build.split(), "-o", str(binary)], cwd=ROOT, check=True)
                subprocess.run([str(binary), *(str(folder / "files") if value is FOLDER else value for value in arguments)],
                               cwd=ROOT, check=True)
            except subprocess.CalledProcessError as error:
                if not args.keep_going:
                    raise
                failed.append(f"{source}: exit {error.returncode}")
    if failed:
        sys.exit("Failed:\n  " + "\n  ".join(failed))


if __name__ == "__main__":
    main()
