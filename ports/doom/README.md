# Doom engine for Pinstant

A Doom source port packaged as a Pinstant **engine** (PLATFORM_PLAN.md 6d):
package id `org.pinstant.engine.doom`, `"type": "engine"`, providing the
format **`doom-wad`** (kind `runtime`, extension `.wad`, `format_api` 1).
Doom games are separate, code-free packages that say
`"requires": {"format": "doom-wad"}` and list their IWAD in `content`.

Based on [doomgeneric](https://github.com/ozkl/doomgeneric) (commit in
`src/UPSTREAM`), which is Chocolate Doom / id Software's Doom source with a
tiny platform interface. Software renderer, CPU only.

| | |
|---|---|
| Picture | Doom's 320x200 paletted screen, shown **4:3**, pillarboxed, **nearest-neighbour** (sharp pixels, no smoothing) |
| Timing | 35 Hz game tics; a new frame is presented at the next vblank (60 Hz display) |
| Keyboard | arrows or **WASD** move (A/D strafe), **Ctrl** fire, **Space** or **E** use, **Shift** run, **Alt** strafe, **1-7** weapons, **Tab** map, **Enter/Esc** menus, F1-F12 as in Doom. Cheats and savegame names use the typed letters. Home is the system overlay. |
| Sound | DMX PCM effects as native OS voices; MUS/Standard MIDI music through the WAD's GENMIDI instruments and OPL3 emulation, on a separate OS music stream. SFX/music menu volume, linked-effect pitch and spatial pan work. |
| Gamepads | not yet; keyboard controls are unchanged |
| Saves | savegames (`doomsav*.dsg`) and `default.cfg` / `chocolate-doom.cfg` go to the **game's** save folder (libc overlay), so cloud sync works per game |
| WAD | the launched game's `content[0]` (`pin_engine_content(0)`), read from the game folder (read-only) as `/game/<path>`; fallback: `manifest.json` `content`, then well-known IWAD names |
| Lifecycle | `QUIT_REQUEST`/`CARD_REMOVED`: save the config and exit; `SUSPENDING`: save the config; `PAUSED`: release held keys (present blocks); `RESUMED`: the game clock skips the paused time |
| Opened alone | shows "Start one from the dashboard" and exits on Esc/Enter |

## Licence

**The engine is GPL-2.0** (id Software's Doom source, Chocolate Doom and
doomgeneric are GPL-2.0-or-later; see [LICENSE](LICENSE)). It links the
MIT-licensed Pinstant SDK, which is compatible; the resulting `game.elf` is
distributed under GPL-2.0, so its full source (this folder plus the SDK
version used) must be available to anyone who receives it. The manifest
has `"license": "GPL-2.0-only"` and a `source` link.

| Part | Licence |
|---|---|
| `src/` (Doom/doomgeneric source and the port's `i_pin.c`, `compat/`) | GPL-2.0 ([LICENSE](LICENSE)) |
| `src/opl/i_oplmusic.c`, `midifile.h`, `opl.h` | Chocolate Doom GPL-2.0-or-later; pinned source in `chocolate-doom.UPSTREAM` |
| `src/opl/opl3.c`, `opl3.h` | Nuked OPL3, LGPL-2.1-or-later; full license `Nuked-OPL3-LGPL-2.1.txt`, revision in `nukeykt.UPSTREAM` |
| New native sound, bounded MIDI reader, OPL output and host tests | GPL-2.0-or-later |
| `host/` (PC test harness) | GPL-2.0 |
| `art/make_wad_art.py` | MIT (the script only) |
| `media/`, `store/screenshots/` (engine art) | made from Freedoom 0.13.0 graphics and frames: BSD-3-Clause, (c) Contributors to the Freedoom project |
| `games/freedoom*/` (WADs, art made from them) | BSD-3-Clause, Freedoom project (`COPYING.txt`, `CREDITS.txt`) |
| `games/doom1/` (DOOM shareware) | id Software's shareware terms; not in git |

Port changes in the Doom source are marked `#ifdef PINSTANT`:
`i_video.c` (frame + palette to `i_pin.c`), `i_input.c` (events from
`i_pin.c`, typed characters for savegame names), `m_config.c` (config dir =
save folder root; config load/save enabled; an `fgets` parser because the
SDK `scanf` has no `%[...]`).

The music backend uses the instruments already in each IWAD. No soundfont,
external sample bank, commercial music or newly licensed assets are included.
Freedoom's BSD license/credits for the existing engine art are staged alongside
the engine's GPL and Nuked's LGPL license, under distinct filenames. A complete
SDK/source archive accompanies the staged rebuild artifacts; distribute that
source with the binary or make the exact corresponding source available. The
manifest source link points to the modified port, rather than only upstream.

## Build and package

From the SDK root:

```sh
python tools/pin.py build ports/doom          # build/game.elf + build/pkg/
python tools/pin.py package ports/doom        # dist/org.pinstant.engine.doom-<version>.tar.zst
python tools/pin.py package ports/doom/games/freedoom1
python tools/pin.py package ports/doom/games/freedoom2
```

`pin.json` uses the upstream source list (`src/DOOM_SOURCES`) plus
`src/i_pin.c`, defines `PI400`, `DOOMGENERIC_RESX=320`,
`DOOMGENERIC_RESY=200`, flags `-fcommon -fno-strict-aliasing -fwrapv -w`,
and `src/compat` (stand-ins for `inttypes.h` and `sys/types.h`, which the
SDK libc lacks). Define `DOOM_SCALE_HVS=1` to let the display scale a
320x200 plane instead of the CPU, once the kernel honours the plane's
destination rectangle and `PIN_FILTER_NEAREST` (the v1 kernel stretches the
first plane to the full screen, smoothed).

Version 2 is built with SDK 1.0.0-rc14 and its full 150-entry table. This SDK still
uses draft ABI 1.0: rc14 is the SDK/table generation, **not ABI minor 14**. The
minimum SDK is recorded in the staged manifest and the required table size in
the ELF note. Older tables are refused at load; audio-output absence is logged
and handled without crashing.

## Audio implementation and validation

`i_pin_sound.c` validates DMX format 3, rate/length and padding before copying
unsigned 8-bit PCM into an OS sound. Each channel owns a voice; completed/replaced
voices are destroyed and all sounds/voices are freed at shutdown. Individual
effects are limited to 16 MiB and 256 cached sounds. Invalid effects are skipped
with a diagnostic. There is no app-side SFX mixer.

Chocolate Doom's GPL OPL sequencer drives pinned Nuked OPL3 through a sample-clocked
callback queue. `pin_midifile.c` parses bounded in-memory SMF 0/1 PPQ files; the
existing GPL MUS converter is used with validated score bounds. No temporary
MIDI file is written. SMPTE timing, more than 32 tracks, more than 65536 events or
music inputs above 1 MiB are explicitly rejected. Truncated chunks, malformed VLQs,
zero tempo, invalid GENMIDI tables and excessive zero-time event bursts fail
safely. Invalid music is diagnosed, never replaced by dummy synthesized music.

Music uses a 44100 Hz stereo rc11 stream, 200 ms target queue and 500 ms ring, with
the OS music group; SFX use the SFX group. Partial writes retain every generated
byte. MUS tempo and MIDI tempo changes run on the generated sample timeline.
Pause freezes the voice, queue and synth; resume preserves them, including a
pause during the final release tail. Stop/unregister flush pending music and
callbacks. Overlay/suspend keep the OS-owned handles and buffers intact; the
kernel owns their mute/freeze/snapshot behavior. Quit/card removal explicitly
shuts audio down before exit.

Run host validation with the official Freedoom 0.13.0 fixture (hash below):

```sh
python ports/doom/host/test_audio.py --fixture /path/to/freedoom1.wad
CC=gcc python3 ports/doom/host/test_audio.py --sanitize --out /tmp/doom-audio
```

The tests use the real DMX/GENMIDI/MUS/MIDI/OPL code and actual libpin sound/ring
ownership against a deterministic OS voice/stream test double. They emit WAVs,
render E1M1, fire the weapon, exercise overlay and suspend-notice events, pause
and resume, quit with zero live audio resources, and reject malformed WAD files.
Windows clang and Ubuntu GCC ASan/UBSan passed. A synthetic one-second C4 MUS
note plays 52920 frames including its 200 ms release tail; its spectral peak is
262 Hz. A two-track tempo change shortens the note to 0.75 seconds (41895 frames
with its release tail), and a looping MUS restarts beyond two seconds. Forced
short writes/AGAIN produce bit-identical PCM. Tests also cover
DMX copy lifetime, linked pitch, pan, strict song prefixes, 2000 MIDI mutations,
GENMIDI truncation and old-table output absence. These are host proofs; HDMI
output and kernel snapshot restoration still need a Pi test slot.

The sanitizer run found an existing renderer issue: visplane sentinels indexed
outside 320-byte arrays into neighboring pad fields. Their storage now contains
real extra elements, and R_CheckPlane also checks the visplane capacity. The
full gameplay harness passes address/undefined-behavior sanitizers after this fix.

## Games

| Folder | Package | Content | Notes |
|---|---|---|---|
| `games/freedoom1` | `org.freedoom.phase1` | `content/freedoom1.wad` | Freedoom 0.13.0, PEGI 16 |
| `games/freedoom2` | `org.freedoom.phase2` | `content/freedoom2.wad` | Freedoom 0.13.0, PEGI 16 |
| `games/doom1` | `com.idsoftware.doom` | `content/doom1.wad` | DOOM shareware 1.9, PEGI 16 |

WADs are not in git (`*.wad`). Freedoom comes from the official release,
`https://github.com/freedoom/freedoom/releases/download/v0.13.0/freedoom-0.13.0.zip`
(sha256 `3f9b264f3e3ce503b4fb7f6bdcb1f419d93c7b546f4df3e874dd878db9688f59`,
from the release's `freedoom-0.13.0-CHECKSUM`):

| File | Size | sha256 |
|---|---|---|
| `freedoom1.wad` | 28,795,076 | `7323bcc168c5a45ff10749b339960e98314740a734c30d4b9f3337001f9e703d` |
| `freedoom2.wad` | 28,787,748 | `a8772e088847032510d97ba2312406a6998f21cbab44d4ff10696faa9c0ecd4b` |

The DOOM shareware `doom1.wad` v1.9 is 4,196,020 bytes, md5
`f0cefca49926d00903cf57551d901abe`.

### Art

Each game's `media/` and `store/screenshots/` are generated from its own
WAD and are not committed. `art/make_wad_art.py` builds the 4a set:
logo = the WAD's `M_DOOM`, card = `TITLEPIC` 4:3 on the WAD's `FLOOR4_8`
flat, cover = `TITLEPIC` in 2:3 under the logo, icon = a crop of
`TITLEPIC`, hero = an in-game frame rendered by this engine (no status
bar). Upscaling is Scale2x then nearest neighbour, at Doom's 1.2 pixel
aspect; never smoothed.

In-game frames and store screenshots come from the PC harness: it runs the
engine for real (same sources, `i_pin.c` over a fake libpin) on a virtual
60 Hz clock and writes chosen presented frames:

```sh
sh host/build_host.sh /tmp/doomhost.exe          # clang (Windows or Linux)
mkdir run && cd run && printf 'screenblocks 11\nshow_messages 0\n' > default.cfg
/tmp/doomhost.exe <dir with the wad> freedoom1.wad <out dir> script.txt
#   script.txt:  shot 92000 d92000      (frame name at a time in ms)
#                key 5000 29 1          (HID usage, down/up)
#                end 121000
python art/make_wad_art.py --wad freedoom1.wad --out games/freedoom1/media \
    --hero <out dir>/d92000_raw.png --hero-fy 0.45 --icon-crop 95,62,130,128
```

(`*_raw.png` = the 320x200 frame sampled back from the 1920x1080 output.)
Used for the published art: Freedoom 1 hero `d92000`, Freedoom 2 hero
`d66000` (demo loop, `screenblocks 11`); screenshots from the same runs
with the status bar. Engine art: `--logo-text "DOOM ENGINE"` (the WAD's
STCFN font), `--card-frame`, `--icon-patch STFST01`, `--no-cover`, from
Freedoom 0.13.0.

## Status

- PC harness: title, menus, new game, E1M1, automap and the demo loops of
  Freedoom 1 and 2 render correctly (frames above).
- Version 2's sound/music and lifecycle are validated on the host, including
  ASan/UBSan. Its physical HDMI/audio and kernel snapshot restoration still
  need a parent-coordinated Pi test slot. No hardware run is claimed here.
