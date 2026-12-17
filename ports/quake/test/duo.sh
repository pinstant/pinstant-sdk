#!/usr/bin/env bash
# Run with the quake-duo kernel beside the SDK, or set PIN_KERNEL.
set -eu
cd "$(dirname "$0")/.."
K=${PIN_KERNEL:-../../../kernel}/src/kernel
cmp "$K/pin_duo_link.h" ../../include/pinstant/pin_duo_link.h
tmp=$(mktemp -d)
trap 'rm -f "$tmp/test" "$tmp/layout"; rmdir "$tmp"' EXIT
cc -O1 -g -fcommon -ffunction-sections -fdata-sections -Wl,--gc-sections \
  -DDUO_HOST -Isrc -I../../include -I"$K" test/duo.c "$K/duo.c" \
  src/net_none.c src/net_loop.c src/common.c -o "$tmp/test"
"$tmp/test"
cc -O1 -g -fcommon -ffunction-sections -fdata-sections -Wl,--gc-sections \
  -DGLQUAKE -Isrc -I../../include test/layout.c src/gl_vidpi.c -lm -o "$tmp/layout"
"$tmp/layout"
