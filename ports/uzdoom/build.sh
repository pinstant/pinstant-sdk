#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copy this directory to an empty Linux build tree before running.
set -euo pipefail
cd "$(dirname "$0")"
sdk=$(realpath "${1:?SDK path}")
out=$(realpath -m "${2:?output path}")
test -e "$sdk/lib/aarch64/libpgl-gles.a"
getsource(){
    if test -d "$1"; then return; fi
    git init -q "$1"
    git -C "$1" fetch --depth=1 "$2" "$3"
    git -C "$1" checkout --detach FETCH_HEAD
    test "$(git -C "$1" rev-parse HEAD)" = "$3"
}
getsource src https://github.com/UZDoom/UZDoom.git e80264406d2f6d6f4995a387dd2e39aabaa350d2
getsource SDL https://github.com/libsdl-org/SDL.git 0000a4b07a9cf42ec8327bc2a5e466253a432b49
# Also accepts the two corresponding-source directories from the public download.
if ! (cd src && git apply --reverse --check ../pinstant.patch) 2>/dev/null; then
    (cd src && git apply ../pinstant.patch)
fi
mkdir -p inc libpin "$out"
ln -sfn ../SDL/include config/SDL2
ln -sfn ../src/libraries/miniz/miniz.h config/miniz.h
ln -sfn ../src/libraries/ZMusic/source/loader/i_module.h config/i_module.h
ln -sfn ../src/bin/windows/vpx/include/vpx config/vpx
cp -r "$sdk/include/." inc/
cp store/pinsound.h inc/
cp "$sdk"/lib/aarch64/{libpin,libc,libm,libpinstdcxx,libpgl-gles}.a libpin/
bash configure native
ninja -C native -j8 lemon re2c uzdoom.pk3 game_support.pk3
bash configure arm -DCMAKE_TOOLCHAIN_FILE="$PWD/arm.cmake" -DIMPORT_EXECUTABLES="$PWD/native/ImportExecutables.cmake" -DCMAKE_DISABLE_PRECOMPILE_HEADERS=ON -DNO_ASM=ON
python3 - <<'PY'
from pathlib import Path
n=Path("arm/build.ninja")
inc=" -I"+str(Path("inc").resolve())
s=n.read_text().replace("-O3 ","-O1 ").replace("-O2 ","-O1 ")
n.write_text("\n".join(l+inc if l.startswith("  INCLUDES = ") and inc not in l else l for l in s.split("\n")))
PY
ninja -C arm -j"${JOBS:-16}" $(grep -Ev '/(i_sound|i_music|music|files)\.cpp\.o$' objs) $(grep -vE 'cppdap|zwidget' libs) $(grep -Ev 'gles_(system|framebuffer)\.cpp' glesobjs)
aarch64-linux-gnu-gcc -fPIE -mcpu=cortex-a72 -mno-outline-atomics -DPIN_STACK_SIZE=4194304 -Iinc -c "$sdk/runtime/libpin/pin_note.c" -o pinnote.o
aarch64-linux-gnu-gcc -fPIE -ffunction-sections -O2 -mcpu=cortex-a72 -mno-outline-atomics -c src/libraries/miniz/miniz.c -o miniz.o
cp src/src/common/rendering/gles/gles_system.cpp gloader.cpp
python3 ccgles.py gloader.cpp
bash stubgen
(cd store && bash opl.sh "$sdk")
bash store/compile
python3 store/package.py "$sdk" "$out"
