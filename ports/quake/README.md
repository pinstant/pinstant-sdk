# Quake for Pinstant

The upstream source is [id Software's GLQuake](https://github.com/id-Software/Quake).
See [LICENSE](LICENSE) for the engine licence.

## Separate GLQuake engine

Run `python3 ports/quake/package_engine.py` from the SDK root in Linux
or WSL with the sibling kernel checkout, SDK LLVM tools, zstd and the
[ARM toolchain](../../../kernel/ps101/README.md). This produces one local
`dist/org.pinstant.engine.glquake-4.tar.zst` with original procedural
media and no game data. The SDK builds both entries from the same
staged pin.json, including snd_dma, snd_mem, snd_mix and snd_pin.

| Runtime | Package member | Host interface |
| --- | --- | --- |
| Pi 400 | game.elf | AArch64 Pinstant ABI |
| PS101 | slices/armv7/GLQUAKE.ARM | ARMv7 services v3 |

The firmware builder extracts and checks its member before preparing a
card. The PC64 and R40 profiles have no GLQuake runtime binding yet.
The archive is a trusted local build. File hashes detect damage and do
not authenticate third-party code.

A `quake-pak` cart must supply `id1/pak0.pak` as its first content file. The separate
vkQuake provider is maintained under `kni-pinstant/ports/vkquake`.

## Renderer

ARMv7 uses the fixed-function PGL path. AArch64 enables `PGL_QUAKE_MODERN`. Ordinary lightmapped
surfaces use GPU vertex buffers, indexed triangle batches and a single
[shader pair](src/world.frag) for texture and lighting. Sky, water, special
lightmap modes, models and the HUD retain their existing paths. The shader
header is checked in. See the [shader build instructions](../../tools/shaders/native/README.md)
and [renderer comparison](test/renderers/README.md).

## Bundled game

id Software's Quake (1996), GLQuake renderer, running on the Pinstant SDK.
It draws through native pgl on the V3D GPU at
1280x720, scaled to the screen by the HVS. Package id
`com.idsoftware.quake`. Keyboard, mouse and controller support, HDMI sound.
On OS 7.2, select Play Duo on the details page for local co-op or deathmatch. Assign a controller to Player 2. Open Home and go to Game. Press A or Enter on **Duo layout** to switch between **Side by side** and **Over and under** without restarting. Player 1 is on the left or top. Back returns to play and **Quit Duo** ends the session for both players.

Controls: arrows or WASD move, Ctrl fires, Space or E jumps, Enter/Esc for
menus. Home opens the system overlay. On a controller use the left stick
to move, right stick to look, A or LT to jump, B or RT to fire, X/RB and
Y/LB to cycle items. Start opens the menu, D-pad navigates, A selects
and B goes back.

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

See the [renderer comparison](test/renderers/README.md) for the Pi 400
timedemo, the experimental GLES backend and the 720p and 1080p results.

## How it is put together

| File | Role |
|---|---|
| `src/pin_glue.c` | `pin_main`, time, key mapping (HID to Quake keys), lifecycle events, logging, quit. Implements `pi_platform.h`. |
| `src/sys_pi.c` | System driver (from id's `sys_null.c`): files through the SDK libc, errors, the main loop, a 96 MB hunk from `malloc`. |
| `src/gl_vidpi.c` | Video driver (structured like id's `gl_vidlinux.c`): `pgl_init` at start, `pgl_swap` per frame. |
| `src/in_pi.c` | Input driver: mouse look from `PIN_EV_MOUSE_MOVE` (buttons and wheel arrive as K_MOUSE / K_MWHEEL keys from `pin_glue.c`); keys arrive through `Sys_SendKeyEvents`. |
| `src/snd_pin.c` | Sound driver: Quake's DMA-style ring (22050 Hz stereo) pushed to the SDK audio stream (`audio_open` / `audio_write` / `audio_queued`). Quake mixes `_snd_mixahead` (0.05 s here) ahead of the stream's play position, so about 50 ms stays queued and frames up to ~45 ms don't starve it. No audio output (DVI) = silent. `volume` and the menu's Sound Volume slider scale the mix; the system volume applies on top. |
| `snd_dma.c`, `snd_mem.c`, `snd_mix.c` | id's mixer, unchanged except the 50 ms `_snd_mixahead` default (`PIN_SND`). Built with `USE_AUDIO=1`. |
| `cd_null.c`, `net_loop.c`, `net_none.c` | No CD audio. Loopback for solo and the host, plus an optional Duo link. |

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
