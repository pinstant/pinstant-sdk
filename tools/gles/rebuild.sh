#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Run from a Linux machine with the SDK libs built. See docs/gles.md.
set -eu -o pipefail
tools=$(cd "$(dirname "$0")" && pwd)
sdk=$(cd "$tools/../.." && pwd)
pin=6be233ccd4e4d24ffa8db6530c67729d2027a21c
src=$(realpath "$1")
work=$(mktemp -d "$2/pgl-gles.XXXXXXXX")
echo "Building in $work"
cd "$work"
mkdir mesa lib port
if [[ -e $src/.git ]]; then
    git -C "$src" archive "$pin" | tar xf - -C mesa
else
    # Accept the already unpacked source cache from the Pinstant V3DV build.
    [[ $src == */6be233ccd4e4/source ]] || { echo "Expected a Mesa checkout or pinned V3DV cache"; exit 1; }
    cp -a "$src/." mesa/
fi
cp "$sdk"/lib/aarch64/{libpinstdcxx,libpin,libc,libm}.a lib/
cp "$sdk/ldscripts/pinstant.ld" .
cp "$sdk/runtime/libpin/pin_note.c" note.c
cp "$sdk/runtime/pgl-gles/"{*.c,*.S,*.h} port/
cp -r "$sdk/include" sdkinc
cp "$tools"/{*.py,cross.ini} .
# A single current context runs on the game main thread. No host TLS.
python3 patch.py
meson setup --cross-file cross.ini build mesa --buildtype=release -Db_ndebug=true -Dplatforms= -Dgallium-drivers=v3d -Dvulkan-drivers= -Dglx=disabled -Degl=disabled -Dgbm=disabled -Dopengl=false -Dgles1=disabled -Dgles2=enabled -Dllvm=disabled -Dxmlconfig=disabled -Dbuild-tests=false -Dtools= -Dlibunwind=disabled -Dshader-cache=disabled -Dzlib=disabled -Dzstd=disabled -Dexpat=disabled -Dglvnd=disabled -Dgallium-mediafoundation=disabled -Dgallium-va=disabled --force-fallback-for=libdrm -Dallow-fallback-for=libdrm >setup.log 2>&1 || { tail -14 setup.log;exit 1; }
ninja -C build -t targets all|grep '^src/.*\.a: STATIC_LINKER'|cut -d: -f1|grep -vE '(gtest|glsl_util|libloader|standalone|galliumvl\.|winsys/|pipe-loader/|libisaspec)' > libs
ninja -C build -j"${JOBS:-8}" -k24 $(cat libs) >make.log 2>&1 || { grep 'error:' make.log|cut -c1-137|sort -u|head -14;tail -4 make.log|cut -c1-95;exit 1; }
python3 mesa/src/mesa/glapi/new/gen_gldispatch_mapi.py glesv2 \
    mesa/src/mesa/glapi/glapi/registry/gl.xml >build/src/mesa/glapi/es2_glapi_mapi_tmp.h
aarch64-linux-gnu-gcc -mno-outline-atomics -mcpu=cortex-a72 -O2 -ffunction-sections -fdata-sections -fPIE -fno-stack-protector -U_FORTIFY_SOURCE -fno-builtin -Isdkinc -Wall -c port/compat.c -o port/compat.c.o
aarch64-linux-gnu-gcc -c port/aliases.S -o port/aliases.S.o
python3 cc.py mesa/src/mesa/glapi/es2api/libgles2_public.c port/context.c port/transport.c >cc.log 2>&1 || { head -12 cc.log|cut -c1-135;exit 1; }
# Keep every API entry point live in the trace link, independently of any game.
echo 'int pin_main(int argc, char **argv) { return 0; }' >main.c
aarch64-linux-gnu-gcc -I sdkinc -mno-outline-atomics -fPIE -fno-stack-protector -O2 -DPIN_STACK_SIZE=2097152 -c main.c note.c
python3 bundle.py
ld.lld -pie --no-dynamic-linker -z max-page-size=4096 -z norelro --pack-dyn-relocs=none --gc-sections --hash-style=sysv -nostdlib -T pinstant.ld -e _pin_start --error-limit=0 --no-demangle -o game.elf main.o note.o --start-group driver.a lib/{libpin,libc,libm}.a --end-group >link.log 2>&1 || { grep '^ld.lld:' link.log|head -12;exit 1; }
echo "To update the SDK run (cd $work && python3 pack.py \"$sdk\")"
