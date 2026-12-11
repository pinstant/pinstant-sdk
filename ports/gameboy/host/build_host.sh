#!/bin/sh
# Build the PC test harness: sh host/build_host.sh [out.exe]   (from ports/gameboy)
# Test only: the console build is `pin build ports/gameboy`.
set -e
out=${1:-build/gbhost.exe}
mkdir -p "$(dirname "$out")"
clang -O2 -g -w -std=gnu11 -D_CRT_SECURE_NO_WARNINGS -D_CRT_NONSTDC_NO_WARNINGS -D_USE_MATH_DEFINES -include stdio.h -include stdlib.h -include string.h -include math.h -include time.h -include windows.h -fno-strict-aliasing \
  -DGB_INTERNAL -DGB_DISABLE_DEBUGGER -DGB_DISABLE_CHEATS -DGB_DISABLE_REWIND -DGB_DISABLE_TIMEKEEPING \
  -DGB_VERSION='"1.0.5"' -DGB_COPYRIGHT_YEAR='"2026"' -Drandom=rand -Dssize_t=intptr_t \
  -I../../include -Isrc -Isameboy/Core src/gb_main.c sameboy/Core/*.c host/gb_host.c ../../runtime/libpin/audio.c -o "$out"
