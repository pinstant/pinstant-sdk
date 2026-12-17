#!/bin/bash
set -eu
sdk=$1
d=$sdk/ports/doom/src
mkdir -p opl
for f in opl/opl3 opl/pin_midifile opl/pin_opl opl/i_oplmusic memio mus2mid music; do
  file="$d/$f.c"; if [ "$f" = music ]; then file=music.c; fi
  aarch64-linux-gnu-gcc -O2 -fno-stack-protector -U_FORTIFY_SOURCE -fPIE -fcommon -fno-strict-aliasing -fwrapv -ffunction-sections -fdata-sections -fno-builtin -mno-outline-atomics -mcpu=cortex-a72 -DPI400 -DDISABLE_SDL2MIXER -I"$sdk/include" -I"$d/compat" -I"$d" -I"$d/doom" -I"$d/opl" -I"$d/pin" -c "$file" -o "opl/$(basename "$f").o"
done
