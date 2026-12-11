#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Host test for the SDK libm against glibc (WSL/Linux, gcc + binutils).
# The libm sources are built with the SDK's own math.h, their symbols get a
# pin_ prefix, and test_libm.c compares them with the host's libm.
#   bash tests/host/run_libm_test.sh
set -euo pipefail
SDK="${SDK:-$(cd "$(dirname "$0")/../.." && pwd)}"
W="${W:-/tmp/pin_libm_test}"
rm -rf "$W"; mkdir -p "$W/inc"
cp "$SDK"/runtime/libm/*.c "$W/"
cp "$SDK"/runtime/libc/include/math.h "$W/inc/"
cp "$SDK"/tests/host/test_libm.c "$W/"
for f in "$W"/*.c "$W"/inc/*.h; do sed -i 's/\r$//' "$f"; done
cd "$W"
for f in math.c math2.c; do
    gcc -O2 -msse4.1 -fno-builtin -ffreestanding -Wall -Wextra -Wno-unused-parameter -I inc -c "$f" -o "${f%.c}.o"
    objcopy --prefix-symbols=pin_ "${f%.c}.o"
done
gcc -O1 -g -Wall -o t test_libm.c math.o math2.o -lm
./t
