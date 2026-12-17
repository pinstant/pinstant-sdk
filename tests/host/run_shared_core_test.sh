#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Host test for pin_threads_shared_core() in <pinstant/pin_threads.h>:
# an older kernel, one that grants the shared core, one that does not.
#   bash tests/host/run_shared_core_test.sh
set -euo pipefail
SDK="${SDK:-$(cd "$(dirname "$0")/../.." && pwd)}"
W="${W:-/tmp/pin_shared_core_test}"
rm -rf "$W"; mkdir -p "$W"
${CC:-cc} -O1 -g -Wall -Wextra -Werror -I "$SDK/include" -o "$W/t" "$SDK/tests/host/test_shared_core.c"
"$W/t"
