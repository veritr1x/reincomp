#!/bin/bash
# Only the local MP4 clips and their H.264/AAC tracks are decoded on Switch.
# Inputs from https://ffmpeg.org/releases/ffmpeg-7.1.6.tar.xz and
# https://raw.githubusercontent.com/devkitPro/pacman-packages/master/switch/ffmpeg/ffmpeg-7.1.patch
set -e
src=${1:?FFmpeg source archive and devkitPro patches}
out=${2:?Installation directory}
jobs=${JOBS:-4}
(
  cd "$src"
  sha256sum -c - <<'SHA'
d1406dea139dba8b99409d78222272fe25fe30cc5dad7e11c70874f45e4ed17f  ffmpeg-7.1.6.tar.xz
1792380b992e3554a4abcddf0d7b395bfd8c118ac7c6e38c8f2fb0d39753a390  ffmpeg-7.1.patch
SHA
)
src=$(realpath "$src")
mkdir -p "$out"
out=$(realpath "$out")
# Run in a new temporary directory inside the devkitA64 build container.
build=$(mktemp -d)
tar xf "$src/ffmpeg-7.1.6.tar.xz" -C "$build"
cd "$build/ffmpeg-7.1.6"
# Only Horizon's two configure changes are needed by the software decoder.
# Do not apply the hardware decoder patches or network support.
sed -n '1,4p; /^@@ -5970,6 /,/^diff --git a\/libavcodec\/Makefile/{ /^diff --git/!p; }' \
    "$src/ffmpeg-7.1.patch" > horizon.patch
patch --batch -Np1 < horizon.patch
source /opt/devkitpro/switchvars.sh
./configure --prefix="$out" --disable-gpl --disable-shared --enable-static \
  --cross-prefix=aarch64-none-elf- --enable-cross-compile --target-os=horizon \
  --arch=aarch64 --cpu=cortex-a57 --enable-pic --enable-asm --enable-neon \
  --extra-cflags="$CPPFLAGS $CFLAGS -D_GNU_SOURCE" --extra-ldflags="$LDFLAGS" \
  --disable-runtime-cpudetect --disable-programs --disable-debug --disable-doc \
  --disable-autodetect --disable-everything --disable-network --disable-avdevice \
  --disable-avfilter --enable-swscale --enable-swresample \
  --enable-demuxer=mov --enable-decoder=h264,aac --enable-parser=h264,aac \
  --enable-protocol=file --enable-zlib
make -j"$jobs"
make install
cp COPYING.LGPLv2.1 LICENSE.md "$out"
du -hs "$out/lib"
