# Quake for Pinstant

id Software's Quake (1996), GLQuake renderer, running on the Pinstant SDK.
It draws through pgl (the SDK's OpenGL 1.1 subset) on the V3D GPU at
1280x720, scaled to the screen by the HVS. Package id
`com.idsoftware.quake`. Keyboard and mouse, sound through HDMI (the SDK
audio stream), no network play.

Controls: arrows or WASD move, Ctrl fires, Space or E jumps, Enter/Esc for
menus. Home opens the system overlay.

## Licence

**id Software's Quake source is GPL-2.0; this port links the MIT-licensed
Pinstant SDK, which is compatible; the resulting game.elf is distributed under
GPL-2.0, so its full source (this folder + the SDK version used) must be
available to anyone who receives it.**

| Part | Licence |
|---|---|
| `src/` (Quake source and the port's platform files) | GPL-2.0 ([LICENSE](LICENSE)) |
| `data/id1/pak0.pak` | id Software's shareware licence ([data/id1/SHAREWARE-LICENSE.txt](data/id1/SHAREWARE-LICENSE.txt)) |
| `media/*.png`, `art/make_art.py` | CC BY 4.0, The Pinstant SDK authors |
| Store art in the package (`art/official-media/`, made by `art/make_official_art.py` from `art/official/` or `pak0.pak`; not in git) | Quake name, logo and artwork (c) id Software, used under the shareware data's redistribution terms; not endorsed by id Software. `pin.json` `"default_art": "official"` packages it by default (`--art original` gives the CC BY art) |
| `art/fonts/PirataOne-Regular.ttf` | SIL Open Font License 1.1 ([art/fonts/OFL.txt](art/fonts/OFL.txt)) |

The package ships `licenses/LICENSE` (GPL-2.0),
`licenses/SHAREWARE-LICENSE.txt` and `licenses/pinstant-sdk.txt` (MIT), and
the manifest has `"license": "GPL-2.0-only"` and a `source` link.

## Data

The game needs `data/id1/pak0.pak`: the Quake 1.06 shareware episode
("Dimension of the Doomed"), 18,689,235 bytes,
md5 `5906e5998fc3d896ddaf5e6a62e03abb`. It is **not in git** (`*.pak` is
ignored); get the shareware `pak0.pak` and put it there.
`data/id1/SHAREWARE-LICENSE.txt` (in git) explains its terms: it may be
copied and given away unmodified, but not sold, and the registered episodes
may not be distributed.

`pin.json` copies `data/id1` into the package as `id1/`.

## Build and package

From the SDK root (see [docs/getting-started.md](../../docs/getting-started.md)):

```sh
python tools/pin.py build ports/quake        # build/game.elf + build/pkg/
python tools/pin.py package ports/quake      # dist/com.idsoftware.quake-<version>.tar.zst
python tools/pin.py run ports/quake --card E:
```

Build settings in `pin.json`: an explicit source list (the same list is in
`src/QUAKE_SOURCES`), defines `GLQUAKE`, `PI400`,
`QUAKE_HUD=0`, flags `-fcommon -fno-strict-aliasing -fwrapv -w`, a 1 MB
stack, and `"libs": ["pgl"]`. Set `QUAKE_HUD=1` to draw an FPS and GPU stats
line over the frame.

## How it is put together

| File | Role |
|---|---|
| `src/pin_glue.c` | `pin_main`, time, key mapping (HID to Quake keys), lifecycle events, logging, quit. Implements `pi_platform.h`. |
| `src/sys_pi.c` | System driver (from id's `sys_null.c`): files through the SDK libc, errors, the main loop, a 96 MB hunk from `malloc`. |
| `src/gl_vidpi.c` | Video driver (structured like id's `gl_vidlinux.c`): `pgl_init` at start, `pgl_swap` per frame. |
| `src/in_pi.c` | Input driver: mouse look from `PIN_EV_MOUSE_MOVE` (buttons and wheel arrive as K_MOUSE / K_MWHEEL keys from `pin_glue.c`); keys arrive through `Sys_SendKeyEvents`. |
| `src/snd_pin.c` | Sound driver: Quake's DMA-style ring (22050 Hz stereo) pushed to the SDK audio stream (`audio_open` / `audio_write` / `audio_queued`). Quake mixes `_snd_mixahead` (0.05 s here) ahead of the stream's play position, so about 50 ms stays queued and frames up to ~45 ms don't starve it. No audio output (DVI) = silent. `volume` and the menu's Sound Volume slider scale the mix; the system volume applies on top. |
| `snd_dma.c`, `snd_mem.c`, `snd_mix.c` | id's mixer, unchanged except the 50 ms `_snd_mixahead` default (`PIN_SND`). Built with `USE_AUDIO=1`. |
| `cd_null.c`, `net_loop.c`, `net_none.c` | No CD audio, single player only. |

Engine changes are marked `#ifdef PI400` (texture cache by name and checksum
in `gl_draw.c`, status bar redraw in `sbar.c`, console log in `console.c`).

Files: Quake opens `./id1/pak0.pak`, which the SDK libc finds in the install
folder. `config.cfg` and savegames go to the save folder (and sync to the
cloud). Extra key bindings come from an in-memory `id1/autoexec.cfg`
(`ramfs_add`).

## Lifecycle

`pin_glue.c` drains kernel events once per host frame:

| Event | What the port does |
|---|---|
| `PAUSED` | `Key_ClearStates()`, so held keys are released. The next `pgl_swap()` blocks until resumed. |
| `RESUMED` | Adds the paused time to a counter that `plat_time()` subtracts, so game time does not jump. |
| `SUSPENDING` | `Host_WriteConfiguration()` (writes `id1/config.cfg`). |
| `QUIT_REQUEST` | `Host_Shutdown()` (writes the config), then `pin_exit(0)`. |
| `CARD_REMOVED` | Same as `QUIT_REQUEST`. |

## Art

All art is original, drawn procedurally by `art/make_art.py` (a dark gothic
fortress with a rune-carved gate, storm clouds and embers). The title is set
in Pirata One (SIL OFL 1.1). **No id Software artwork or logos are used.**
Art licence: CC BY 4.0, The Pinstant SDK authors.

Regenerate it (needs Pillow):

```sh
cd ports/quake/art
python make_art.py --out ../media                     # procedural scene
python make_art.py --keyart key.png --out ../media    # use painted key art as the background
```

## Status

The package builds and passes `pin check` and the art and manifest checks.
It has not yet been verified running as a package through the kernel loader
on hardware. ABI v1 freezes once it has.
