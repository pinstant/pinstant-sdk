#!/bin/sh
# SPDX-License-Identifier: MIT
# build the host test binary (Windows, host clang)
S=$(cd "$(dirname "$0")/../.." && pwd)
OUT=${1:-pinsys_test.exe}
clang -O1 -g -w -D_CRT_SECURE_NO_WARNINGS -DZSTD_DISABLE_ASM -DZSTD_MULTITHREAD=0 \
  -I "$S/tests/host/compat" -I "$S/include" -I "$S/runtime/libpinsys" \
  "$S/tests/host/host_abi.c" "$S/tests/host/bridge/host_time.c" "$S/tests/host/test_pinsys.c" \
  "$S"/runtime/libpinsys/*.c -lws2_32 -o "$OUT"
