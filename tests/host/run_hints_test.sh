#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Host test for <pinstant/pin_hints.h> (WSL/Linux, gcc or clang): glyph choice
# per controller family and layout, bar layout, and contact sheets of every
# family (hints_dark.ppm, hints_light.ppm) drawn with the pinui backend.
#   bash tests/host/run_hints_test.sh [out dir]
set -euo pipefail
SDK="${SDK:-$(cd "$(dirname "$0")/../.." && pwd)}"
W="${W:-/tmp/pin_hints_test}"
OUT="${1:-$W}"
rm -rf "$W"; mkdir -p "$W" "$OUT"
${CC:-cc} -O1 -g -Wall -Wextra -Wno-unused-parameter -I "$SDK/include" -I "$SDK/runtime/libpinui" -o "$W/t" \
  "$SDK/tests/host/test_hints.c" "$SDK/runtime/libpin/pin_hints.c" "$SDK/runtime/libpinui/pui_hints.c" \
  "$SDK/runtime/libpinui/pui_draw.c" "$SDK/runtime/libpinui/pui_font_data.c" "$SDK/runtime/libpinui/pui_theme.c" \
  "$SDK/runtime/libpinui/pui_widgets.c" "$SDK/runtime/libpinui/pui_input.c" -lm
"$W/t" "$OUT"
printf '#include <pinstant/pin_hints.h>\nint main(void){return sizeof(struct pin_input_hint)!=32;}\n' > "$W/alone.c"
${CC:-cc} -Wall -Wextra -Werror -I "$SDK/include" -o "$W/alone" "$W/alone.c" && "$W/alone"
echo "control hints: header stands alone, state is 32 bytes"
