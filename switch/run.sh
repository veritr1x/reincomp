#!/bin/sh
# Build the loader in the devkitPro container, stage it on the test emulator's SD card and run
# it there for a fixed time. usage: run.sh <seconds> <tag> [make args]
# Game files, the emulator and logs live outside the repository, in $NIER_NX_WORK.
HERE=$(cd "$(dirname "$0")" && pwd -W)
WORK=${NIER_NX_WORK:-E:/reincomp-work/nier-nx}
SD=$WORK/ryujinx-data/sdcard/switch/nier_nx
T=$1; TAG=$2; shift 2
[ -n "$DOCKER_CONFIG" ] || true
# The whole repository is mounted: the loader also builds ../build/native_player's controller code.
ROOT=$(cd "$HERE/.." && pwd -W)
MSYS_NO_PATHCONV=1 docker run --rm -v "$ROOT:/repo" -w /repo/switch devkitpro/devkita64:latest make -j12 EMU=1 "$@" > "$WORK/build.log" 2>&1 || { echo BUILD FAILED; grep -n "error" "$WORK/build.log" | head -10 | cut -c1-240; exit 1; }
cp "$HERE/nier_nx.nro" "$SD/"; : > "$SD/debug.log"
WWORK=$(cygpath -w "$WORK")
(cd "$WORK/ryujinx-1.4.0/publish" && timeout $T ./Ryujinx.exe -r "$WWORK\\ryujinx-data" "$WWORK\\ryujinx-data\\sdcard\\switch\\nier_nx\\nier_nx.nro" > "$WORK/ryujinx-$TAG.log" 2>&1)
echo exit $?; cp "$SD/debug.log" "$WORK/debug-$TAG.log"
