#!/bin/sh
# Build the PC test harness: snakehost (plays like the console build) and
# snakehost_auto (the demo autopilot steers the player too, for screenshots).
#   sh host/build_host.sh <outdir>      (needs clang; on Windows links user32-free)
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
OUT=${1:-.}
SRC="$HERE/../src"
FILES="$HERE/host.c $SRC/main.c $SRC/gfx.c $SRC/snd.c"
CF="-O2 -I$HERE/inc -I$SRC -D_CRT_SECURE_NO_WARNINGS -Wno-deprecated-declarations"
EXE=; case "$(uname -s)" in MINGW*|MSYS*|CYGWIN*) EXE=.exe;; esac
clang $CF $FILES -o "$OUT/snakehost$EXE"
clang $CF -DSNAKE_AUTOPILOT $FILES -o "$OUT/snakehost_auto$EXE"
echo "built $OUT/snakehost$EXE $OUT/snakehost_auto$EXE"
