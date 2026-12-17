#!/usr/bin/env bash
set -eu
cd "$(dirname "$0")/.."
K=${PIN_KERNEL:-../../../kernel}/src/kernel
tmp=$(mktemp)
trap 'rm -f "$tmp"' EXIT
cc -std=gnu11 -DPINSTANT -DDUO_HOST -Ihost/inc -I../../include -Isrc/pin -Isrc -Isrc/doom -I"$K" host/duo_test.c "$K/duo.c" -o "$tmp"
"$tmp"
