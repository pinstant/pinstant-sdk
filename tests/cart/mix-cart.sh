#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
set -euo pipefail
sdk=$(cd "$(dirname "$0")/../.." && pwd)
work=$(mktemp -d)
trap 'rm -f "$work"/{game.pcart,check-x64,check-arm,check-a64,pc.hash,arm.hash,a64.hash} "$work"/game-obj/{1,2,3}.{o,elf}; rmdir "$work/game-obj" "$work"' EXIT
cd "$work"
PYTHONPATH="$sdk/tools:$sdk/samples" python3 -B - "$sdk" <<'PY'
from pathlib import Path
import sys
from cart_art import sheet
from pcart import package
package(Path(sys.argv[1])/'samples/tidepool/game.c',sheet(True)[:448],
        Path('game.pcart'),level=5,universal=True)
PY
pad=$(python3 -c 'b=open("game.pcart","rb").read(); print((int.from_bytes(b[-4:],"little")+16-48-len(b))%4096)')
flags=(-O2 -fno-strict-aliasing "-DCART_PAD=\"$pad\"" -I"$sdk/runtime/cart" "$sdk/tests/cart/mix-cart.c")
clang "${flags[@]}" -o check-x64
flags+=(-ffreestanding -nostdlib -fuse-ld=lld)
clang --target=armv7a-none-eabi -marm -mfpu=neon-vfpv4 -mfloat-abi=hard "${flags[@]}" -o check-arm
clang --target=aarch64-none-elf "${flags[@]}" -o check-a64
./check-x64 >pc.hash
qemu-arm -cpu cortex-a7 ./check-arm >arm.hash
qemu-aarch64 ./check-a64 >a64.hash
test "$(wc -c <pc.hash)" = 4
cmp arm.hash pc.hash
cmp a64.hash pc.hash
echo "PASS Tidepool PCM digest on x86-64, ARM32 and AArch64"
od -An -tx4 pc.hash
