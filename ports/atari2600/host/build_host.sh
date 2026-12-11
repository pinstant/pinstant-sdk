#!/bin/sh
# Build the PC test harness: sh host/build_host.sh [out.exe]   (from ports/atari2600)
# Test only: the console build is `pin build ports/atari2600`.
set -e
out=${1:-build/a26host.exe}
mkdir -p "$(dirname "$out")"
clang -O2 -g -w -D_CRT_SECURE_NO_WARNINGS -D_CRT_NONSTDC_NO_WARNINGS -fno-strict-aliasing -fwrapv \
  -I../../include -Isrc src/z26_core.c src/a26_main.c host/a26_host.c ../../runtime/libpin/audio.c -o "$out"
