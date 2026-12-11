#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Host test for <pinstant/pin_live_view.h> (WSL/Linux, gcc or clang):
# struct layout, numbers and call shapes of the PLV1 side table.
#   bash tests/host/run_live_view_test.sh
set -euo pipefail
SDK="${SDK:-$(cd "$(dirname "$0")/../.." && pwd)}"
W="${W:-/tmp/pin_live_view_test}"
rm -rf "$W"; mkdir -p "$W"
${CC:-cc} -O1 -g -Wall -Wextra -I "$SDK/include" -o "$W/t" "$SDK/tests/host/test_live_view.c"
"$W/t"
# C++ and a 32-bit-pointer-free check that the header stands alone
printf '#include <pinstant/pin_live_view.h>\nint main(void){return sizeof(struct pin_live_view_api)==0;}\n' > "$W/alone.c"
${CC:-cc} -Wall -Wextra -Werror -I "$SDK/include" -o "$W/alone" "$W/alone.c" && "$W/alone"
echo "live view: header stands alone"
