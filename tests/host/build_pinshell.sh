#!/bin/sh
# build the libpinshell host test binary (Windows, host clang)
# SPDX-License-Identifier: MIT
S=$(cd "$(dirname "$0")/../.." && pwd)
OUT=${1:-pinshell_test.exe}
# The shell runs store bridges: the Lua runtime is compiled first, with its own flags.
L="$S/runtime/libpinlua"
LO=$(mktemp -d)
for f in "$L"/lua/*.c "$L"/*.c; do
  case "$(basename "$f")" in liolib.c|loslib.c|ldblib.c|loadlib.c|linit.c) continue;; esac
  clang -O1 -g -w -D_CRT_SECURE_NO_WARNINGS -I "$S/tests/host/compat" -I "$S/include" -I "$L" -I "$L/lua" \
    -include "$L/pinlua_conf.h" -c "$f" -o "$LO/$(basename "$f").o" || exit 1
done
clang -O1 -g -w $EXTRA_CFLAGS -D_CRT_SECURE_NO_WARNINGS -DPIN_SHELL_PROPOSE_05 -DPIN_SHELL_PROPOSE_06 -DPIN_SHELL_PROPOSE_08 -DZSTD_DISABLE_ASM -DZSTD_MULTITHREAD=0 \
  -I "$S/tests/host/compat" -I "$S/include" -I "$S/runtime/libpinsys" -I "$S/runtime/libpinshell" \
  "$S/tests/host/host_abi.c" "$S/tests/host/host_shell_abi.c" "${TEST_SRC:-$S/tests/host/test_pinshell.c}" "$S/tests/host/bridge/host_time.c" \
  -I "$S/runtime/libpinbridge" -I "$L" -I "$L/lua" \
  "$S"/runtime/libpinsys/*.c "$S"/runtime/libpinshell/*.c "$S"/runtime/libpinbridge/*.c "$LO"/*.o -lws2_32 -o "$OUT"
rm -rf "$LO"
