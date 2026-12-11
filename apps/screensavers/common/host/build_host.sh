#!/bin/sh
# Build one screensaver for the PC harness:  sh common/host/build_host.sh <saver dir> <out exe> [extra sources/flags]
# (needs clang; on Windows links ws2_32). MIT.
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
SDK=$(cd "$HERE/../../../.." && pwd)
DIR=$1; OUT=$2; shift 2
LIBS=-lm; case "$(uname -s)" in MINGW*|MSYS*|CYGWIN*) LIBS=-lws2_32;; esac
${CC:-clang} -O2 -g -Wall -Wno-unused-function -D_CRT_SECURE_NO_WARNINGS -Wno-deprecated-declarations -DSS_HOST -D_USE_MATH_DEFINES \
  -I"$HERE/inc" -I"$SDK/include" -I"$SDK/runtime/pgl" -I"$HERE/.." -I"$DIR/src" \
  "$HERE/host.c" "$HERE/pglb_host.c" "$HERE/../ss.c" "$SDK/runtime/pgl/pgl.c" "$DIR"/src/*.c "$@" -o "$OUT" $LIBS
echo "built $OUT"
