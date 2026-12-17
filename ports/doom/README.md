# Crispy Doom engine for Pinstant

The separate [doomgeneric port](../doomgeneric/README.md) uses the same
Doom carts. The two engines have independent package IDs. Run
`node ports/common/doom-art.cjs` from the SDK root to regenerate their
wordmarks and the doomgeneric media set.

A Doom source port packaged as a Pinstant **engine** (PLATFORM_PLAN.md 6d):
package id `org.pinstant.engine.doom`, `"type": "engine"`, providing the
format **`doom-wad`** (kind `runtime`, extension `.wad`, `format_api` 1).
Doom games are separate, code-free packages that say
`"requires": {"format": "doom-wad"}` and list their IWAD in `content`.

Based on [Crispy Doom](https://github.com/fabiangreffrath/crispy-doom) 7.2
(tag and commit in `src/crispy-doom.UPSTREAM`), a limit-raising Chocolate
Doom fork of id Software's Doom source with a 640x400 renderer, widescreen
and frame interpolation. Versions 1-3 were based on doomgeneric; the source
they used is in git history. Software renderer on the CPU; the display
hardware (the HVS plane scaler) scales and places the picture.

| | |
|---|---|
| Picture | Crispy renders 640x400 (852x400 widescreen) or the original 320x200 into an 8-bit screen; `src/pin/i_video.c` expands it through the palette into a GPU buffer object and commits it as a display plane with a destination rectangle (4:3 at Doom's 1.2 pixel aspect, square pixels, or stretched) and the filter (nearest = sharp, or smooth). No CPU scaling. |
| Timing | 35 Hz game tics. Frame rate **Smooth** (Crispy's uncapped mode) draws a new, interpolated frame every vblank (60 fps); **35 fps** draws one per tic. |
| Keyboard | arrows or **WASD** move (A/D strafe), **Ctrl** fire, **Space** or **E** use, **Shift** run, **Alt** strafe, **1-7** weapons, **Tab** map, **Enter/Esc** menus, F1-F12 as in Doom. Cheats and savegame names use the typed letters. Home is the system overlay. |
| Sound | DMX PCM effects as native OS voices (Crispy's pitch shift too); MUS/Standard MIDI music through the WAD's GENMIDI instruments and OPL3 emulation, on a separate OS music stream. |
| Gamepads | player 1's pad (logical buttons: the OS applies the Xbox/Nintendo layout swap). Left stick: analog move + strafe. Right stick: analog turn (Crispy's cubic curve; strafe while **LT** is held), and with Vertical look on, up/down look. **RT** (digital button or analog trigger) or **Y** fire, **A**/**X** use, **B** run toggle, **L3** jump (Allow jump on) or run toggle, **R3** centre the view (Vertical look on), **LB/RB** previous/next weapon, **Select** automap, **Start** menu, d-pad arrows. The air mouse turns, and looks with Vertical look on. Menus: d-pad or left stick (auto-repeat), **A** confirm (Yes in prompts), **B** back (No in prompts; closes the top menu), **Start** close. Save names: an empty slot starts with the map's name; up/down change the last letter, right adds one, left or **X** removes one. |
| Engine settings | Home > Game > Engine settings (manifest `settings`, read at start and when changed): **Resolution** 640x400 widescreen (default) / 640x400 / 320x200; **Frame rate** smooth (default) / 35 fps; **Picture shape** 4:3 sharp (default) / 4:3 smooth / square / stretch / stretch smooth; **Turn speed** 1-10; **Stick dead zone** 0-40% (radial); **Always run** (default on); **Vertical look** off (default) / on / inverted; **Allow jump** (default off). Vertical look and jump are Crispy features, not vanilla Doom: levels were not designed for them. |
| Saves | savegames (`doomsav*.dsg`) and `default.cfg` / `crispy-doom.cfg` go to the root of the **game's** save folder (libc overlay), where versions 1-3 kept them. Crispy loads vanilla saves (so v1-v3 saves load); the saves it writes carry extra Crispy data after the vanilla data, which older versions ignore. |
| WAD | the launched game's `content[0]` (`pin_engine_content(0)`), read from the game folder (read-only) as `/game/<path>`; fallback: `manifest.json` `content`, then well-known IWAD names |
| Lifecycle | `QUIT_REQUEST`/`CARD_REMOVED`: save the config and exit; `SUSPENDING`: save the config; `PAUSED`: release held keys; `RESUMED`: the game clock skips the paused time |
| Opened alone | shows "Start one from the dashboard" and exits on Esc/Enter or A/B |

## Local Duo

Engine 5 advertises Duo for installed Doom games on OS 7.2. Select a game
with multiplayer starts and choose Play Duo. Co-op starts at the first
map. Deathmatch uses that map without monsters. Assign a second controller
to Player 2 in Devices. Home opens a shared Game tab with Duo layout and
Quit Duo. The normal Play button keeps the solo path.

The two copies exchange commands at 35 ticks per second over the local
DU1L link. Each renders its own view. The engine fits each picture into
the current half. Stretch applies to solo play only. Duo preserves the
view aspect and plays a single soundtrack. No network permission
or network server is needed. The host and guest use separate save folders.

## Licence

**The engine is GPL-2.0** (id Software's Doom source, Chocolate Doom and
Crispy Doom are GPL-2.0-or-later; see [LICENSE](LICENSE) and
`licenses/CrispyDoom-COPYING.md`). It links the MIT-licensed Pinstant SDK,
which is compatible; the resulting `game.elf` is distributed under GPL-2.0,
so its full source (this folder plus the SDK version used) must be
available to anyone who receives it. The manifest has
`"license": "GPL-2.0-only"` and a `source` link.

| Part | Licence |
|---|---|
| `src/`, `src/doom/` (Crispy Doom) and `src/pin/` (the Pinstant platform layer), `src/compat/` | GPL-2.0 ([LICENSE](LICENSE)) |
| `src/opl/i_oplmusic.c`, `midifile.h`, `opl.h` | Chocolate Doom GPL-2.0-or-later; pinned source in `chocolate-doom.UPSTREAM` |
| `src/opl/opl3.c`, `opl3.h` | Nuked OPL3, LGPL-2.1-or-later; full license `Nuked-OPL3-LGPL-2.1.txt`, revision in `nukeykt.UPSTREAM` |
| Native sound, bounded MIDI reader, OPL output and host tests | GPL-2.0-or-later |
| `host/` (PC test harness) | GPL-2.0 |
| `art/make_wad_art.py` | MIT (the script only) |
| `media/`, `store/screenshots/` (engine art) | made from Freedoom 0.13.0 graphics and frames: BSD-3-Clause, (c) Contributors to the Freedoom project |
| `games/freedoom*/` (WADs, art made from them) | BSD-3-Clause, Freedoom project (`COPYING.txt`, `CREDITS.txt`) |
| `games/doom1/` (DOOM shareware) | id Software's shareware terms; not in git |

Crispy's SDL platform code (video, input, joystick, sound, music, ENDOOM,
globbing) and its network code are not imported. `src/pin/` replaces them:
`i_pin.c` (entry point, events, keyboard, pad, air mouse, engine settings),
`i_video.c` (palette, frame to display plane), `i_sound.c` and
`i_pin_sound.c` (sound), `i_stubs.c` (no ENDOOM or folder listing), `i_duo.c` (local two-player commands) and a small `SDL.h` stand-in for the few SDL calls the
common code makes (ticks, delay). Changes in Crispy's own files are
marked `#ifdef PINSTANT` (list in `src/crispy-doom.UPSTREAM`): config and
saves in the save folder root, configs from versions 1-3 (their key codes
0xa0-0xa3 for strafe/use/fire), an `fgets` config parser (the SDK `scanf`
has no `%[...]`), plain stdio in `m_misc.c`, the engine settings applied
after the config, pad weapon cycling, pad save-name entry and
`M_PinMenuAtTop`, and the resolution switch.

The music backend uses the instruments already in each IWAD. No soundfont,
external sample bank, commercial music or newly licensed assets are included.

## Build and package

From the SDK root:

```sh
python tools/pin.py build ports/doom          # build/game.elf + build/pkg/
python tools/pin.py package ports/doom        # dist/org.pinstant.engine.doom-<version>.tar.zst
python tools/pin.py package ports/doom/games/freedoom1
python tools/pin.py package ports/doom/games/freedoom2
```

`pin.json` lists every `.c` in `src/`, `src/doom/`, `src/pin/` and
`src/opl/`, defines `PI400` and `DISABLE_SDL2MIXER`, flags
`-fcommon -fno-strict-aliasing -fwrapv -w`, and includes `src/compat`
(stand-ins for headers the SDK libc lacks) and `src/pin` (the `SDL.h`
stand-in).

Version 4 (Crispy Doom) is built with SDK 1.0.0-rc17 (`sdk_min`).
Version 3 added the gamepad and engine settings on doomgeneric.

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

These audio tests were run on version 3. Version 4 keeps the same sound and
music code behind Crispy's interface, but `test_audio.py` still expects the
version 3 file layout and sound API and has not been ported yet; the game
harness below plays the same audio paths.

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
python host/build_host.py /tmp/doomhost.exe       # clang (Windows or Linux)
mkdir run && cd run && printf 'screenblocks 11\nshow_messages 0\n' > default.cfg
/tmp/doomhost.exe <dir with the wad> freedoom1.wad <out dir> script.txt
#   script.txt:  shot 92000 d92000      (frame name at a time in ms)
#                key 5000 29 1          (HID usage, down/up)
#                end 121000
#                pad 7000 0 1           (player 1 pad: PIN_PAD_* number, down/up)
#                axis 9000 1 -32767     (PIN_PAD_AXIS_*, value)
#                pos 9000               (print the player's position and angle)
#                set aspect square      (an engine setting, e.g. resolution 320)
python art/make_wad_art.py --wad freedoom1.wad --out games/freedoom1/media \
    --hero <out dir>/d92000_raw.png --hero-fy 0.45 --icon-crop 95,62,130,128
```

(`*_raw.png` = the rendered frame sampled back from the 1920x1080 output. The published art was made with version 3 at 320x200.)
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
