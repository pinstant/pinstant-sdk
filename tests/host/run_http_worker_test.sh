#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Host test for libpinsys http.c over worker requests (http_worker.c,
# <pinstant/pin_req.h>), with a faked request table. WSL/Linux, gcc or clang.
#   bash tests/host/run_http_worker_test.sh
set -euo pipefail
SDK="${SDK:-$(cd "$(dirname "$0")/../.." && pwd)}"
W="$(mktemp -d)"
trap 'rm -rf "$W"' EXIT
${CC:-cc} ${CFLAGS:--O1 -g} -std=gnu11 -Wall -Wextra -Werror -Wno-format-truncation -I "$SDK/include" -I "$SDK/runtime/libpinsys" -o "$W/t" \
  "$SDK/tests/host/test_http_worker.c" "$SDK/runtime/libpinsys/http_worker.c" \
  "$SDK/runtime/libpinsys/http.c" "$SDK/runtime/libpinsys/clock.c"
"$W/t"
printf '#include <pinstant/pin_req.h>\nint main(void){return sizeof(struct pin_req)!=72;}\n' > "$W/alone.c"
${CC:-cc} -Wall -Wextra -Werror -I "$SDK/include" -o "$W/alone" "$W/alone.c" && "$W/alone"
echo "pin_req.h: header stands alone, struct pin_req is 72 bytes"
