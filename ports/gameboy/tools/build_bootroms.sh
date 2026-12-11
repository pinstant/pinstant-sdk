#!/bin/sh
# Rebuild src/bootroms.h from SameBoy's open-source boot ROMs.
#   sh tools/build_bootroms.sh <SameBoy source dir> [work dir]
# Needs RGBDS (rgbasm, rgblink, rgbgfx; 1.0.x tested; RGBDS=<dir>/ if not on
# PATH) and a host C compiler (CC, default clang) for SameBoy's pb12 packer.
# On Windows pb12.c needs a unistd.h shim (read/write -> _read/_write, binary
# stdin/stdout); see the README.
set -e
SB=$1; W=${2:-build/bootroms}; R=${RGBDS:-}
mkdir -p "$W"
"${R}rgbgfx" -Z -u -c embedded -o "$W/SameBoyLogo.2bpp" "$SB/BootROMs/SameBoyLogo.png"
${CC:-clang} -std=c99 -w $PB12_CFLAGS "$SB/BootROMs/pb12.c" -o "$W/pb12"
"$W/pb12" < "$W/SameBoyLogo.2bpp" > "$W/SameBoyLogo.pb12"
for b in dmg_boot cgb_boot; do
  "${R}rgbasm" --include "$W/" --include "$SB/BootROMs/" -o "$W/$b.o" "$SB/BootROMs/$b.asm"
  "${R}rgblink" -x -o "$W/$b.bin" "$W/$b.o"
done
python3 "$(dirname "$0")/bin2h.py" src/bootroms.h dmg_boot="$W/dmg_boot.bin" cgb_boot="$W/cgb_boot.bin"
