# games/

Game packages that live in the SDK.

| Folder | What it is |
|---|---|
| `snake/` | **Snake**: a native reference game in **C** (`org.pinstant.snake`). |
| `2048/` | **2048**: a native reference game in **Rust** (`org.pinstant.2048`). |
| `atari2600/`, `gameboy/` | Engine-run games: freely licensed homebrew packaged for the Atari 2600 and Game Boy engines (see `ports/`). |
| `fonts/` | Plus Jakarta Sans (SIL OFL 1.1), the design-system typeface, used by the reference games. |
| `tools/` | `make_font.py` (bakes the font into a texture atlas) and `make_art.py` (store art for the reference games). |

## The reference games

`samples/` shows one feature at a time. Snake and 2048 are complete,
polished games that use the whole SDK. Copy from them when you build a real
game:

| | Snake (C) | 2048 (Rust) |
|---|---|---|
| Rendering | pgl at 1920x1080. One texture and one batch per frame (`src/gfx*.c`). | The same design in Rust. `gfx.rs` builds a quad list and `lib.rs` sends it to pgl. |
| Animation | Movement interpolated between grid steps, particles, screen shake. | Tiles slide, merges pop, new tiles grow, the score counts up. |
| Text | Plus Jakarta Sans baked into an atlas at build time (`tools/make_font.py`). | Same, with three faces. |
| Input | Keyboard plus gamepad (`PIN_EV_PAD_*` d-pad, left stick, A/B/Start), with fallback defines for older headers. | Same, through `pinstant::input::events()`. |
| Sound | Synthesised effects pushed through `audio_open/write/queued`. Silent if the kernel returns `PIN_E_NOSYS`. | Same (`snd.rs`). |
| Saves | Best score and statistics in `snake.sav`. | The best score and the board in progress in `2048.sav`, written 1.5 s after a move and at once on pause, suspend and quit. |
| System events | `PAUSED` opens the pause menu, `RESUMED` drops the paused time, `SUSPENDING` saves, a quit request saves and returns. | Same. |
| Design system | Void/carbon backgrounds, raspberry accents, key-cap hints, 96/54 safe margins. Snake adds a mint accent of its own. | Same. 2048 adds its own tile ramp (graphite, then raspberry, then gold). |
| PC harness | `host/`: plain C with a software rasteriser and a self-playing autopilot. It writes frames for screenshots. | `host/`: a Cargo crate that uses the same modules, with an expectimax bot. |
| Store | Full section 4a art (`tools/make_art.py`), screenshots from real frames (`store/screenshots/`), MIT licence. | Same. |

Build and publish them like any game:

```sh
python tools/pin.py build games/snake
python tools/pin.py publish games/2048
```

The game folders have their own README files. Each one describes the code
layout and how to run the PC harness.
