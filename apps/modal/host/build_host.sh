#!/bin/sh
# Build a modal app / microapp for the PC harness (MIT):
#   sh apps/modal/host/build_host.sh <app dir> <out exe>
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
SDK=$(cd "$HERE/../../.." && pwd)
DIR=$1; OUT=$2; shift 2
clang -O2 -g -Wall -Wno-unused-function -D_CRT_SECURE_NO_WARNINGS -Wno-deprecated-declarations -DPUI_HOST -D_USE_MATH_DEFINES \
  -I"$SDK/include" -I"$SDK/runtime/libpinui" -I"$DIR/src" \
  "$HERE/host.c" "$SDK/runtime/libpinui/pui_draw.c" "$SDK/runtime/libpinui/pui_input.c" "$SDK/runtime/libpinui/pui_widgets.c" \
  "$SDK/runtime/libpinui/pui_theme.c" "$SDK/runtime/libpinui/pui_window.c" "$SDK/runtime/libpinui/pui_font_data.c" \
  "$SDK/runtime/libpinui/pui_hints.c" "$SDK/runtime/libpinui/pui_textfield.c" "$SDK/runtime/libpin/pin_hints.c" "$SDK/runtime/libpin/hints_query.c" \
  "$DIR"/src/*.c "$@" -o "$OUT"
echo "built $OUT"
