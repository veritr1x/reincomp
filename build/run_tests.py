#!/usr/bin/env python3
"""Run reincomp's Python tests: every test_*.py in the repository, found by name.

    python build/run_tests.py                     every test that runs on a plain checkout
    python build/run_tests.py mods display        only files whose path contains one of these words
    python build/run_tests.py --compiler g++      only the tests that compile C++, with this compiler
    python build/run_tests.py --list              what would run, and what is left out and why

A new test file runs without being listed anywhere. A file that needs more than a checkout is named
in NEEDS with the reason, and is run by hand as its own first lines say. A test whose optional module
(UnityPy, Playwright, ...) is not installed counts as skipped, as its own skips do. Set BUNKER_CHECKOUT
to a checkout of the pinned Bunker for the tests that read it; they skip without it.
"""
import argparse
import os
from pathlib import Path
import re
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
LEFT_OUT = {".git", "work", "out", "switch", "node_modules", "__pycache__"}

# Files that cannot run from a plain checkout, and why.
NEEDS = {
    "player/linux/bunker_window/tests/test_window.py": "arguments and an X display (tests/run.sh runs it in Docker)",
    "player/linux/tests/test_controller_pacing.py": "arguments: the pinned controller and Bunker's mock scene",
    "recompiler/native/tests/test_tune.py": "arguments: the native tools, LLVM and the semantics folder",
    "recompiler/native/tests/test_aarch64_ir.py": "arguments: the native tools, LLVM and the semantics folder",
    "player/native/tests/test_bunker_performance.py": "a prepared Bunker checkout",
    "player/native/tests/test_archive_viewer.py": "a prepared Bunker checkout with its test tools",
    "player/native/tests/test_archive_equipment.py": "a prepared Bunker checkout and a browser",
}
# Linux only: it makes symbolic links, which Windows allows administrators alone.
LINUX = ("player/linux/tests/test_local_compiler.py",)
# Tests that take --compiler. The last one does nothing without it.
COMPILED = (
    "player/native/tests/test_workshop.py",
    "player/native/tests/test_picturebook.py",
    "player/native/tests/test_shader_build.py",
)
ONLY_COMPILED = COMPILED[2:]
# Windows only: it compiles against the Windows OpenGL headers.
WINDOWS = ("player/native/tests/test_shader_build.py",)
# Modules a test may need that a plain Python does not have.
OPTIONAL = ("UnityPy", "playwright", "fastapi", "jinja2", "httpx", "multipart", "msgpack", "pydantic", "lz4", "PIL", "numpy")
# Only as the last line: the file itself could not be loaded. A failing test that mentions it still fails.
MISSING = re.compile(r"ModuleNotFoundError: No module named '(%s)[.']" % "|".join(OPTIONAL))


def found():
    files = []
    for folder, folders, names in os.walk(ROOT):
        folders[:] = sorted(name for name in folders if name not in LEFT_OUT and not name.startswith("."))
        files += [(Path(folder)/name).relative_to(ROOT).as_posix() for name in sorted(names)
                  if name.startswith("test_") and name.endswith(".py")]
    return files


def plan(words, compiler):
    """(path, extra arguments) for each file to run, and {path: reason} for those left out."""
    runs, left = [], {}
    for path in found():
        if words and not any(word in path for word in words):
            continue
        if path in NEEDS:
            left[path] = NEEDS[path]
        elif path in LINUX and sys.platform != "linux":
            left[path] = "Linux"
        elif path in WINDOWS and sys.platform != "win32":
            left[path] = "Windows"
        elif compiler:
            if path in COMPILED:
                runs.append((path, ["--compiler", compiler]))
        elif path in ONLY_COMPILED:
            left[path] = "--compiler"
        else:
            runs.append((path, []))
    return runs, left


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n", 1)[0])
    parser.add_argument("words", nargs="*", help="run only the files whose path contains one of these")
    parser.add_argument("--compiler", help="run the tests that compile C++, with this compiler")
    parser.add_argument("--list", action="store_true", help="print what would run and what is left out, and stop")
    options = parser.parse_args()
    runs, left = plan(options.words, options.compiler)
    for path, reason in left.items():
        print(f"left out  {path}: needs {reason}")
    if options.list:
        for path, extra in runs:
            print("would run", path, *extra)
        return 0
    if not runs:
        print("run_tests: no test file matched", file=sys.stderr)
        return 1
    failed, skipped = [], 0
    for path, extra in runs:
        done = subprocess.run([sys.executable, str(ROOT/path), *extra], cwd=ROOT, capture_output=True,
                              text=True, encoding="utf-8", errors="replace")
        last_line = (done.stderr.strip().splitlines() or [""])[-1]
        missing = MISSING.match(last_line) if done.returncode else None
        if missing:
            skipped += 1
            print(f"skipped   {path}: no {missing.group(1)}")
        elif done.returncode:
            failed.append(path)
            print(f"FAILED    {path}\n{done.stdout}{done.stderr}")
        else:
            print(f"ok        {path}: {last_line or 'OK'}")
    print(f"{len(runs) - len(failed) - skipped} passed, {skipped} skipped, {len(failed)} failed, {len(left)} left out")
    for path in failed:
        print("FAILED", path, file=sys.stderr)
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
