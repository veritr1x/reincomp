#!/bin/bash
# Build the pinned devkitPro Mesa for Switch with application-managed GLES
# program binaries. This uses Unity's own cache. Mesa's disk cache stays off.
# Inputs: https://archive.mesa3d.org/older-versions/20.x/mesa-20.1.0-rc3.tar.xz
# and https://github.com/devkitPro/pacman-packages/tree/master/switch/mesa
set -eu
src=$(realpath "${1:?Directory containing the source archive and three patches}")
mkdir -p "${2:?Output directory}"
out=$(realpath "$2")
jobs=${JOBS:-4}
(
  cd "$src"
  sha256sum -c - <<'SHA'
c90b75ea34302ebde9b81b87c5642fa864c40fe9c4ad34ce0793170c1413168d  mesa-20.1.0-rc3.tar.xz
950f93d3e5b6ae9c5a42c2918623fe9a80d7ee398d92d2e73abec86b62d75916  switch-mesa-20.1.0-5.patch
a9bc326195b3fe29709e079466a8b2162a2ac9409f694eaad5494490155e2dd4  gl_XML.py.patch
1475defcdf8600690eaddeee28d8f01310635c1273fb541f668e8789714d36ca  glX_XML.py.patch
SHA
)
# Changing the pinned sources, local changes, compiler, or build system
# creates a different program binary ID. The build directory is immaterial.
gcc=/opt/devkitpro/devkitA64/bin/aarch64-none-elf-gcc
identity=$({ cat "$0"; "$gcc" -dumpfullversion; meson --version; } | sha256sum | cut -d' ' -f1)
build=$(mktemp -d)
tar xf "$src/mesa-20.1.0-rc3.tar.xz" -C "$build"
cd "$build/mesa-20.1.0-rc3"
for item in switch-mesa-20.1.0-5.patch gl_XML.py.patch glX_XML.py.patch; do
  patch --batch -Np1 -i "$src/$item"
done
# Modern newlib declares timespec_get even when the cross-link probe fails.
sed -i '/^#ifndef HAVE_TIMESPEC_GET$/a #define timespec_get mesa_local_timespec_get' include/c11/threads.h

# This version's state tracker already has TGSI serialization, but it
# queries the optional Mesa disk cache to identify the driver. Supply
# the application binary identity independently of that cache.
python3 - "$identity" <<'PY'
from pathlib import Path
import sys

def replace(name, old, new):
    path = Path("src/mesa/state_tracker") / name
    source = path.read_text(encoding="utf-8")
    if source.count(old) != 1:
        raise SystemExit(f"{name}: unexpected Mesa source")
    path.write_text(source.replace(old, new), encoding="utf-8")

replace("st_extensions.c",
        "   if (screen->get_disk_shader_cache && screen->get_disk_shader_cache(screen))\n"
        "      c->NumProgramBinaryFormats = 1;",
        "   c->NumProgramBinaryFormats = 1;")
replace("st_shader_cache.c",
        '#include "util/u_memory.h"',
        '#include "util/u_memory.h"\n#include "util/mesa-sha1.h"')
replace("st_shader_cache.c",
        "   disk_cache_compute_key(ctx->Cache, NULL, 0, sha1);",
        '   static const char driver_id[] = "switch-nouveau-tgsi-' + sys.argv[1] + '";\n'
        '   _mesa_sha1_compute(driver_id, sizeof(driver_id) - 1, sha1);')
PY
/opt/devkitpro/meson-cross.sh switch "$build/crossfile.txt" build -Db_ndebug=true
ninja -j"$jobs" -C build
DESTDIR="$build/install" ninja -C build install
cp -r "$build/install/opt/devkitpro/portlibs/switch/"{include,lib} "$out/"
printf '%s\n' "$identity" > "$out/program-binary-id"
