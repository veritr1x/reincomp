#!/bin/sh
# Build the loader in the devkitPro container, stage it on the test emulator's SD card and run
# it there for a fixed time. usage: run.sh <seconds> <tag> [make args]
# Game files, the emulator and logs live outside the repository, in $NIER_NX_WORK.
HERE=$(cd "$(dirname "$0")" && pwd -W)
WORK=${NIER_NX_WORK:?set NIER_NX_WORK to the folder with the game files and the emulator}
SD=$WORK/ryujinx-data/sdcard/switch/nier_nx
T=$1; TAG=$2; shift 2
[ -n "$DOCKER_CONFIG" ] || true
# The whole repository is mounted: the loader also builds ../player/native's controller code.
ROOT=$(cd "$HERE/.." && pwd -W)
# BUNKER_CHECKOUT: the pinned Bunker checkout (bunker.lock.json), for the controller's direct buttons.
BUNKER_MOUNT=; BUNKER_ARG=
[ -n "$BUNKER_CHECKOUT" ] && { BUNKER_MOUNT="-v $(cygpath -m "$BUNKER_CHECKOUT"):/bunker:ro"; BUNKER_ARG=BUNKER=/bunker; }
MSYS_NO_PATHCONV=1 docker run --rm -v "$ROOT:/repo" $BUNKER_MOUNT -w /repo/switch devkitpro/devkita64:latest make -j12 EMU=1 $BUNKER_ARG "$@" > "$WORK/build.log" 2>&1 || { echo BUILD FAILED; grep -n "error" "$WORK/build.log" | head -10 | cut -c1-240; exit 1; }
cp "$HERE/nier_nx.nro" "$SD/"; : > "$SD/debug.log"
WWORK=$(cygpath -w "$WORK")
(cd "$WORK/ryujinx-1.4.0/publish" && timeout $T ./Ryujinx.exe -r "$WWORK\\ryujinx-data" "$WWORK\\ryujinx-data\\sdcard\\switch\\nier_nx\\nier_nx.nro" > "$WORK/ryujinx-$TAG.log" 2>&1)
echo exit $?; cp "$SD/debug.log" "$WORK/debug-$TAG.log"
