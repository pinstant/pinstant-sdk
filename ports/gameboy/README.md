# Game Boy engine (`org.pinstant.engine.gameboy`)

A Pinstant engine for two formats, both kind `system` (PLATFORM_PLAN.md
6d/6e):

- `gb`: Game Boy cartridges (`.gb`).
- `gbc`: Game Boy Color cartridges (`.gbc`, `.cgb`).

The engine runs engine-run game packages that declare
`"requires": {"format": "gb"}` or `{"format": "gbc"}`. The games that ship for
it are in `games/gameboy/`.

## Emulation core: SameBoy

The core is **SameBoy 1.0.5** by Lior Halphon (<https://sameboy.github.io/>,
<https://github.com/LIJI32/SameBoy>), under the Expat (MIT) licence in
`sameboy/LICENSE-SameBoy.txt`.

- `sameboy/Core/` holds its emulation files, unmodified. `sameboy/UPSTREAM`
  gives the tarball checksum.
- It's the most accurate open Game Boy core and is written in plain C. It
  emulates the DMG and the Game Boy Color (double speed, colour palettes,
  HDMA), the APU, and the cartridge types MBC1/2/3/5/7, MBC3 with its
  real-time clock, HuC1, HuC3, MMM01, TPP1 and the Pocket Camera.
- Left out: the debugger, cheats, cheat search, rewind, symbol tables and
  the disassembler, turned off with `GB_DISABLE_DEBUGGER`, `GB_DISABLE_CHEATS`
  and `GB_DISABLE_REWIND`. `GB_DISABLE_TIMEKEEPING` is also set, because the
  engine paces itself on vblank.
- Peanut-GB and Gambatte were the fallbacks if SameBoy didn't build
  freestanding. It does, with three small shims:
  - `src/compat/sys/select.h` and `src/compat/sys/time.h` (empty).
  - `src/compat/sb_compat.h`, force-included. It adds `struct tm`,
    `localtime` and `mktime` for the Workboy accessory.
  - `src/sb_libc.c`, which adds `strerror`, `vasprintf` and `exp2`, missing
    from the SDK libc. 🟧E has been asked for these.

**Boot ROMs:** Nintendo's boot ROMs are not shipped.
- The engine uses SameBoy's own open-source boot ROMs (`BootROMs/dmg_boot.asm`
  and `cgb_boot.asm`, Expat). They show the SameBoy logo and, on the Game Boy
  Color, pick colours for monochrome games the way the real CGB does.
- They are assembled with RGBDS 1.0.4 (`tools/build_bootroms.sh`) and
  embedded as C arrays in `src/bootroms.h` (`tools/bin2h.py`, which records
  their checksums).
- On Windows, SameBoy's `pb12.c` needs a `unistd.h` shim that maps
  `read`/`write` to `_read`/`_write` and sets stdin/stdout to binary.

## Front end (`src/gb_main.c`)

- **Model:** chosen per cartridge from header byte 0x143.
  - Colour-only cartridges (0xC0) and colour-enhanced ones (0x80) run on the
    Game Boy Color (CGB-E).
  - Everything else runs on the Game Boy (DMG-B).
  - The home menu can force either model ("Hardware", applied with a reset);
    colour-only cartridges always stay on the GBC.
- **Video:** 160x144 square pixels, scaled to the largest whole multiple that
  fits: 7x, 1120x1008, centred on 1080p. Nearest-neighbour.
  - `GB_SCALE_HVS=0` (the default) expands the picture on the CPU into a
    screen-sized buffer, redrawing only the lines that changed. This is
    needed because the v1 kernel stretches the first plane to full screen.
  - `GB_SCALE_HVS=1` instead gives the 160x144 frame to the HVS with a
    destination rectangle and `PIN_FILTER_NEAREST`.
  - DMG screen colours: Green, Grey, Pocket or Light (home menu). Game Boy
    Color colour correction: SameBoy's "modern balanced".
- **Timing:** one Game Boy frame (59.73 Hz) per 60 Hz vblank. That's 0.46%
  fast and runs without judder.
- **Audio:** SameBoy's APU, stereo S16.
  - The core's sample rate is set so its output matches the kernel's rate in
    real time, adjusted ±0.5% to keep the queue near 50 ms.
  - High-pass filter: "accurate".
  - When there's no `audio_open`, or it returns an error, the engine runs
    silent.
- **Input (keyboard):**
  - Arrows: d-pad. X, Space or L: A. Z, Left Ctrl or K: B.
  - Enter: Start. Tab, Backspace or Right Shift: Select.
  - F1: reset. F6 / F7: save / load state slot 1.
- **Gamepads:** the code handles `PIN_EV_PAD_*` (d-pad or stick, A/B, Start,
  Back) and uses the `PIN_PAD_*` codes once `pin_abi.h` defines them.
- **Battery saves:** cartridge RAM plus the MBC3/HuC3/TPP1 clock are saved to
  `battery.sav` in the game's save folder.
  - Written when the game changes it (checked every 2 s), and on
    suspend/quit.
  - The clock follows real time (`GB_RTC_MODE_SYNC_TO_HOST`, from `time()`).
- **Save states:** 4 slots in the home menu, using SameBoy's own state format
  (BESS-compatible), with 200x180 thumbnails.
- **Settings:** stored per game in `gb.cfg` (hardware, screen colours).

## Building and testing

- `pin build ports/gameboy` builds the console engine.
- `sh host/build_host.sh` (from `ports/gameboy`) builds `build/gbhost.exe`.
  It's the same engine on a PC with a fake libpin: it runs a key script and
  writes frames (PPM), `audio.wav`, battery saves and state files. The
  script format is in `host/gb_host.c`. `games/gameboy/build_games.py` uses
  it to make the game art.
- Tested on the PC with all 8 published games, covering DMG, CGB-enhanced
  and CGB-only cartridges, MBC1 and MBC5 with battery RAM, and save-state
  save and load. Battery writes and the MBC3 clock haven't been exercised
  by a test game yet. Not
  yet tested on the Pi 400: that needs 🟦A's engine launch path.

## Art

- `art/make_art.py` makes the default (`--art original`) art. It's original:
  an LCD dot-matrix pattern, the system names in Russo One (OFL, in
  `art/fonts/`), and no Nintendo logos.
- `art/make_official_art.py` makes `--art official` (the published engine)
  from the artwork the user supplied in `art/official/`. That folder is not
  committed. The store note reads: "Game Boy name, logos and artwork ©
  Nintendo; used without endorsement."
- System icons (both variants) are `art/system-icon-gb.*` and
  `art/system-icon-gbc.*`. These are our own drawings in the shared pinstant
  system-icon style (`Pi400ConsoleProject/design/pinstant-ds/system-icons.md`,
  generated by `system-icons/gen_system_icons.py`).

## Licence

- The SameBoy core and boot ROMs: Expat, Lior Halphon.
- The Pinstant front end, harness, tools and art scripts: Expat (MIT), the
  Pinstant authors.

Both are in `LICENSE`.
