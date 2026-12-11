#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Host test for the SDK libc additions against glibc (WSL/Linux, gcc +
# binutils). The libc sources are built with the SDK's own headers, their
# symbols get a pin_ prefix, and test_libc.c links them with a host
# implementation of the kernel's file API.
#   bash tests/host/run_libc_test.sh
set -euo pipefail
SDK="${SDK:-$(cd "$(dirname "$0")/../.." && pwd)}"
W="${W:-/tmp/pin_libc_test}"
rm -rf "$W"; mkdir -p "$W/inc" "$W/pinc/pinstant" "$W/next"
touch "$W/next/limits.h"                      # end of gcc's limits.h include_next chain
cp -r "$SDK"/runtime/libc/include/. "$W/inc/"
cp "$SDK"/include/pinstant/pin_abi.h "$W/pinc/pinstant/"
cp "$SDK"/runtime/libc/{file.c,libc2.c,string.c,stdio.c,stdlib.c} "$W/"
cp "$SDK"/tests/host/test_libc.c "$W/"
find "$W" -type f \( -name '*.c' -o -name '*.h' \) -exec sed -i 's/\r$//' {} +
cd "$W"
GCCINC=$(gcc -print-file-name=include)
for f in file.c libc2.c string.c stdio.c stdlib.c; do
    gcc -O2 -fno-builtin -ffreestanding -nostdinc -isystem "$GCCINC" -idirafter next -I inc -I pinc -Wall -Wno-unused-function \
        -fno-stack-protector -c "$f" -o "${f%.c}.o"
    objcopy --prefix-symbols=pin_ "${f%.c}.o"
done
gcc -O1 -g -Wall -I pinc -o t test_libc.c file.o libc2.o string.o stdio.o stdlib.o
TZ=UTC ./t                                     # glibc %s uses the local zone
