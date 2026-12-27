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
tools=$(dirname "$(realpath "$0")")
identity=$({ cat "$0" "$tools"/mesa/nx_maxwell{.h,_cache.inc,_emit.inc}; "$gcc" -dumpfullversion; meson --version; } | sha256sum | cut -d' ' -f1)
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
# Store the final Maxwell shader separately from Unity's TGSI program.
# The NRO keeps the records local and segregates incompatible driver builds.
nv=src/gallium/drivers/nouveau
cp "$tools/mesa/nx_maxwell.h" "$nv/codegen/"
cp "$tools/mesa/nx_maxwell.h" "$nv/nvc0/"
cp "$tools/mesa/nx_maxwell_emit.inc" "$nv/codegen/"
cp "$tools/mesa/nx_maxwell_cache.inc" "$nv/nvc0/"
printf '\n#include "nx_maxwell_emit.inc"\n' >> "$nv/codegen/nv50_ir_emit_gm107.cpp"
python3 - "$nv/nvc0/nvc0_program.c" <<'PY'
from pathlib import Path
import sys

target = Path(sys.argv[1])
source = target.read_text()
for before, after in [
    ("bool\nnvc0_program_translate(",
     '#include "nx_maxwell_cache.inc"\n\nbool\nnvc0_program_translate('),
    ("   info = CALLOC_STRUCT(nv50_ir_prog_info);",
     "   uint8_t key[20];\n"
     "   bool cache = nx_maxwell_key(prog, chipset, key);\n"
     "   if (cache && nx_maxwell_load(prog, key))\n"
     "      return true;\n\n"
     "   info = CALLOC_STRUCT(nv50_ir_prog_info);"),
    ("out:\n",
     "out:\n   if (!ret && cache) nx_maxwell_store(prog, key);\n"),
]:
    if source.count(before) != 1:
        raise SystemExit(f"unexpected nouveau source at {before!r}")
    source = source.replace(before, after)
target.write_text(source)
PY
/opt/devkitpro/meson-cross.sh switch "$build/crossfile.txt" build -Db_ndebug=true
ninja -j"$jobs" -C build
DESTDIR="$build/install" ninja -C build install
cp -r "$build/install/opt/devkitpro/portlibs/switch/"{include,lib} "$out/"
printf '%s\n' "$identity" > "$out/program-binary-id"
printf '%s\n' "$identity" > "$out/maxwell-cache-id"
