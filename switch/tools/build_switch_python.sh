#!/usr/bin/env bash
# devkitPro/devkita64 (Debian, x86-64, Python 3.11). Mount a dedicated
# build volume at /py. The only target sources needed here are upstream.
set -eo pipefail
cd /py
test "$(python3 -c 'import sys;print(sys.version_info[:2])')" = '(3, 11)'
fetch() {
    local sha=$1 url=$2 archive=${2##*/}
    if test -f "/input/$archive"; then
        cp "/input/$archive" .
    elif ! test -f "$archive"; then
        curl -fLSs --retry 3 "$url" -o "$archive.tmp"
        mv "$archive.tmp" "$archive"
    fi
    echo "$sha  $archive" | sha256sum --check -
}
fetch 9120e0a653868f6e3698d36cdd99e5a58903ec9469e448f21d98f7b16d8fa290 https://www.python.org/ftp/python/3.11.18/Python-3.11.18.tar.xz
fetch 1d3049dd0f830a025a53105fc79fd2ab9431aea99e137809d064d8ee8356b032 https://www.sqlite.org/2025/sqlite-amalgamation-3500400.zip
fetch 809c73022dfbda5dc7c6c6908cb838d59cbbace61c02f4e6b5cbf0b3c456ca03 https://github.com/openssl/openssl/releases/download/openssl-3.5.10/openssl-3.5.10.tar.gz
fetch e1431d84a9cfb23e6773e72078ce8e65cad6745816d4cbf9ae67da5ea419acda https://files.pythonhosted.org/packages/9f/54/32b2d68d25b80ae4037cd1c68b8a6a28c6753cba3632cbf6d64bebd2b200/lz4-4.3.2.tar.gz
fetch 77b79ce34a2bdab2594f490c8e80dd62a02d650b91a75159a63ec413b8d104cd https://files.pythonhosted.org/packages/45/b1/ea4f68038a18c77c9467400d166d74c4ffa536f34761f7983a104357e614/msgpack-1.1.1.tar.gz

# Isolate the libnx port from a native Python installation.
tar xf Python-3.11.18.tar.xz
unzip -oq sqlite-amalgamation-3500400.zip
tar xf lz4-4.3.2.tar.gz
export PATH=$DEVKITPRO/devkitA64/bin:$PATH
(
mkdir -p /py/build;cd /py/build
export CC=aarch64-none-elf-gcc AR=aarch64-none-elf-ar RANLIB=aarch64-none-elf-ranlib CXX=aarch64-none-elf-g++ READELF=aarch64-none-elf-readelf
export CFLAGS="-O2 -fPIE -ffunction-sections -fdata-sections -ftls-model=local-exec -march=armv8-a+crc+crypto -mtune=cortex-a57 -D__SWITCH__ -Wno-error=incompatible-pointer-types -Wno-error=implicit-function-declaration"
export CPPFLAGS="-I/py/sqlite-amalgamation-3500400 -I$DEVKITPRO/libnx/include -I$DEVKITPRO/portlibs/switch/include"
export LDFLAGS="-L$DEVKITPRO/libnx/lib -L$DEVKITPRO/portlibs/switch/lib -specs=$DEVKITPRO/libnx/switch.specs -lnx"
export LIBS="-lnx"
export PKG_CONFIG=/bin/false
export ac_cv_file__dev_ptmx=no ac_cv_file__dev_ptc=no ac_cv_buggy_getaddrinfo=no ac_cv_func_getrandom=no ac_cv_func_getentropy=no ac_cv_func_fork=no ac_cv_func_vfork=no ac_cv_func_mmap=no ac_cv_func_sem_open=no ac_cv_func_sem_unlink=no
../Python-3.11.18/configure --build=x86_64-linux-gnu --host=aarch64-linux-gnu --without-ensurepip --disable-ipv6 --disable-shared --with-build-python=/usr/bin/python3 --with-pymalloc --without-c-locale-coercion --disable-test-modules --with-system-expat --cache-file=/py/nx.cache > /py/config.out 2>&1 || { tail -13 /py/config.out;exit 1; }
tail -7 /py/config.out
cd /py/build
mkdir -p Modules/{_sqlite,_blake2,_sha3,cjkcodecs}
echo '*static*' > Modules/Setup.local
grep -E '^[a-zA-Z_]' Modules/Setup.stdlib |grep -Ev '^(_lsprof|_xxsubinterpreters|audioop|_decimal|_lzma|_gdbm|_crypt|_posixsubprocess|resource|_codecs_(cn|hk|kr|tw|iso2022)|_statistics|_blake2|_sha3|_bz2) ' >> Modules/Setup.local
sed -n 's/^@MODULE__SQLITE3_TRUE@//p' ../Python-3.11.18/Modules/Setup.stdlib.in >> Modules/Setup.local
sed -i 's/^#define HAVE_PTHREAD_CONDATTR_SETCLOCK 1/#undef HAVE_PTHREAD_CONDATTR_SETCLOCK/;s/^#define HAVE_PTHREAD_GETCPUCLOCKID 1/#undef HAVE_PTHREAD_GETCPUCLOCKID/' pyconfig.h
echo '#define _POSIX_THREAD_SAFE_FUNCTIONS 1' >> pyconfig.h
echo '#define HAVE_BROKEN_POSIX_SEMAPHORES 1' >> pyconfig.h

cd /py/build
cat >>pyconfig.h <<'EOF'
#ifndef SSIZE_MAX
#define SSIZE_MAX __LONG_MAX__
#endif
#undef HAVE_SYS_RESOURCE_H
#undef HAVE_STATVFS
#undef HAVE_FSTATVFS
#undef HAVE_SYS_STATVFS_H
EOF
sed -i -e 's/define _Py_timezone timezone/define _Py_timezone _timezone/' -e 's/define _Py_daylight daylight/define _Py_daylight _daylight/' ../Python-3.11.18/Modules/timemodule.c

)
cd /py
tar xf openssl-3.5.10.tar.gz; cd openssl-3.5.10
./Configure linux-aarch64 --cross-compile-prefix=aarch64-none-elf- no-asm no-dso no-shared no-tests no-apps no-docs no-engine no-async no-ui-console no-filenames no-module no-afalgeng no-comp no-legacy no-quic --with-rand-seed=getrandom -DOPENSSL_NO_UNIX_SOCK -DNO_SYS_UN_H -DNO_SYSLOG -Dgetentropy=nxpy_getentropy -D__SWITCH__ -DOPENSSL_NO_SECURE_MEMORY -fPIE -ffunction-sections -fdata-sections -O2 -I$DEVKITPRO/libnx/include >/py/ssl.log 2>&1 || { tail -10 /py/ssl.log;exit 1; }
make -j7 build_libs >>/py/ssl.log 2>&1 || { grep -E 'error:|^make.*Error| No such|No rule' /py/ssl.log|cut -c1-180|head -13;exit 1; }
ls -lh libcrypto.a libssl.a
cd /py/build
grep -E '^(_sha3|_blake2|_bz2|_lzma) ' Modules/Setup.stdlib >>Modules/Setup.local
echo '_ssl _ssl.c -I/py/openssl-3.5.10/include' >> Modules/Setup.local
echo '_hashlib _hashopenssl.c -I/py/openssl-3.5.10/include' >> Modules/Setup.local
cd /py

sed -i '1i#define HAVE_GETENTROPY 1\n#define getentropy nxpy_getentropy\n#include <stddef.h>\nextern int nxpy_getentropy(void *, size_t);' /py/Python-3.11.18/Python/bootstrap_hash.c

sed -i '/^set_inheritable(int fd, int inheritable, int raise, int \*atomic_flag_works)$/{n;a\    if (!inheritable) return 0; /* libnx has no child processes or descriptor inheritance. */
}' Python-3.11.18/Python/fileutils.c

cd /py/build; make -j7 -k libpython3.11.a > /py/pymake.log 2>&1 || { grep -E 'error:|No rule' /py/pymake.log | sed 's/[^:]*:[0-9]*:[0-9]*: error: //'|sort -u|head -28;exit 1; };ls -l libpython3.11.a
cd /py
P=/py/Python-3.11.18;N=$DEVKITPRO/libnx;LIB=$DEVKITPRO/portlibs/switch; C="aarch64-none-elf-gcc -I/py/build -I$P/Include -I/py/sqlite-amalgamation-3500400 -I$N/include -I$LIB/include -D__SWITCH__ -fPIE -O2 -ffunction-sections -fdata-sections -march=armv8-a+crc+crypto -mtune=cortex-a57 -ftls-model=local-exec"
$C -c /py/sqlite-amalgamation-3500400/sqlite3.c -DSQLITE_THREADSAFE=1 -DSQLITE_OS_UNIX=1 -DSQLITE_OMIT_LOAD_EXTENSION -DSQLITE_OMIT_WAL -DSQLITE_MAX_MMAP_SIZE=0 -DSQLITE_TEMP_STORE=3 -DSQLITE_DISABLE_DIRSYNC -DSQLITE_ENABLE_FTS5 -DSQLITE_OMIT_POPEN -DSQLITE_DQS=3 -o sqlite3.o >/py/ccsql.log 2>&1 || { grep 'error:' ccsql.log |head -18; exit 1; }

# The high-compression state exceeds the stack of libnx Python workers.
# The compiler reserves the larger branch even on ordinary block compression.
# Keep dictionary support and use liblz4's matching create/free functions.
python3 - <<'PY'
from pathlib import Path

source = Path("lz4-4.3.2/lz4/block/_block.c").read_text()
for kind, suffix in (("HC", "_HC"), ("", "_fast")):
    start = source.index(f"LZ4_stream{kind}_t lz4_state;")
    end = source.index(";", source.index(f"return LZ4_compress{suffix}_continue", start)) + 1
    body = source[start:end].replace("&lz4_state", "lz4_state")
    body = body.replace(" lz4_state;", f" *lz4_state = LZ4_createStream{kind}();\n      if (!lz4_state) return 0;")
    body = body.replace("return LZ4_compress", "int written = LZ4_compress")
    body += f"\n      LZ4_freeStream{kind}(lz4_state);\n      return written;"
    source = source[:start] + body + source[end:]
Path("block-nx.c").write_text(source)
PY
$C -Werror=frame-larger-than=16384 -c /py/block-nx.c -o block.o
mkdir -p rom;python3 - <<'PY'
import zipfile,pathlib,marshal,importlib.util
dir=pathlib.Path('/py/Python-3.11.18/Lib')
with zipfile.ZipFile('rom/stdlib.zip','w',compression=zipfile.ZIP_DEFLATED) as z:
 for f in sorted(dir.rglob('*.py')):
  n=f.relative_to(dir)
  if any(x in n.parts for x in ['test','tests','idlelib','ensurepip','turtledemo','tkinter','venv','lib2to3','distutils','pydoc_data']):continue
  src=f.read_bytes()
  if n.name=='subprocess.py': src=src.replace(b'_can_fork_exec = sys.platform not in {"emscripten", "wasi"}',b'_can_fork_exec = False')
  z.writestr(str(n)+'c',importlib.util.MAGIC_NUMBER+b'\x01'+b'\0'*11+marshal.dumps(compile(src,str(n),'exec')))
PY

mkdir -p include lib
cp -r "$P/Include/." include/
cp build/pyconfig.h sqlite-amalgamation-3500400/sqlite3.h include/
cp -r openssl-3.5.10/include/openssl include/
cp build/libpython3.11.a openssl-3.5.10/lib{ssl,crypto}.a lib/
aarch64-none-elf-ar rcs lib/libpodsnative.a block.o sqlite3.o
# These notices are part of the distributed RomFS.
mkdir -p rom/licenses
cp "$P/LICENSE" rom/licenses/Python.txt
cp openssl-3.5.10/LICENSE.txt rom/licenses/OpenSSL.txt
cp lz4-4.3.2/LICENSE rom/licenses/python-lz4.txt
tar xf msgpack-1.1.1.tar.gz
aarch64-none-elf-gcc -std=gnu11 -I/py/include -I/py/msgpack-1.1.1 -I/py/msgpack-1.1.1/msgpack -I$DEVKITPRO/libnx/include -D__SWITCH__ -fPIE -O2 -ffunction-sections -fdata-sections -march=armv8-a+crc+crypto -mtune=cortex-a57 -ftls-model=local-exec -c msgpack-1.1.1/msgpack/_cmsgpack.c -o msgpack.o >mp.log 2>&1 || { head -15 mp.log;exit 1; }
aarch64-none-elf-ar rcs lib/libpodsnative.a msgpack.o
cp msgpack-1.1.1/COPYING rom/licenses/msgpack.txt
