# Dynamic resolution

A game or engine renders fewer pixels when frames take too long, and more
again when there is room. The display hardware (the HVS) scales whatever was
rendered up to the full screen, at no GPU cost. Header:
[`pin_dynres.h`](../include/pinstant/pin_dynres.h); code:
`runtime/libpin/dynres.c` (in libpin, always linked).

- **Off** (the default) changes nothing: the full size every frame.
- **On:** the picture drops quickly when frames miss 60 fps, and climbs back
  slowly once there is room. It stays between a lowest scale (50 % of the
  width by default, a setting) and 100 %.
- The player turns it on and off in the mini-dash, under **Engine settings**:
  a standard setting that your manifest adds with one key.
- The current scale is shown in the performance overlay (mini-dash >
  Settings > Performance overlay).

## How the picture is scaled

The target stays at the full size. Each frame you render only into its
top-left `w` x `h` corner and show that corner as the source rectangle of
your display plane. The HVS scales the plane to the screen with its
polyphase filter, so no blit and no second render pass are needed. Nothing
is reallocated when the size changes, so a change costs nothing.

| You draw with | Render size | Show the corner |
|---|---|---|
| pgl | `pgl_render_size(w, h)` (`0, 0` at full size) | `pgl_swap()` does it |
| Vulkan, native present | viewport and scissor `w` x `h` | `pin_vk_present(dev, fence, mem, offset, w, h, row_pitch)`: the full target's row pitch |
| your own planes | viewport `w` x `h` | `pin_plane.src_w = w, src_h = h`, `pitch` of the full buffer |

Vulkan WSI swapchains have a fixed size: a program that wants dynamic
resolution presents through `pin_vk_present` (two linear BGRA8 targets, as
`apps/screensavers/pipes-vulkan` does). Changing a swapchain's size with
`pin_vk_resize_surface` rebuilds the chain and stalls a frame: not for every
change.

Sizes keep the aspect ratio exactly when the full size allows it: 1920x1080
steps by 16x9 (every size is a multiple of 16 wide and exactly 16:9),
1280x720 by 16x9, 640x400 by 16x10. An awkward ratio steps by `align`
pixels in width and rounds the height to an even number.

## The controller

```c
#include <pinstant/pin_dynres.h>

static struct pin_dynres dr;
struct pin_dynres_config c = { .full_w = 1280, .full_h = 720 };   /* min_pct 50, align 16, 16.7 ms */
pin_dynres_init(&dr, &c);
while (!pin_quit_requested()) {
    pin_input_update();
    if (pin_engine_settings_changed()) pin_dynres_apply_settings(&dr);   /* "dynres", "dynres_min" */
    struct pin_dynres_size s = pin_dynres_begin_frame(&dr);
    pgl_render_size(s.w == 1280 ? 0 : (int)s.w, s.w == 1280 ? 0 : (int)s.h);
    draw_the_frame();
    pgl_swap();
    pin_dynres_end_frame(&dr, pgl_frame_ms(), PIN_DYNRES_WORK_TIME);
}
```

| Call | What it does |
|---|---|
| `pin_dynres_init(&d, &config)` | `full_w`, `full_h`: 100 %. `min_pct`: lowest scale, percent of the width (0 = 50; 10..100). `align`: width multiple (0 = 16). `target_ms`: the budget (0 = 16.667). `floor_pct`, `floor_ms`: the automatic floor (below). Starts off. |
| `pin_dynres_start_at(&d, w)` | Start from this width instead of the full size (one remembered from an earlier run). Below `min_pct` it lowers the floor too (to `floor_pct` at most). After `enable`. |
| `pin_dynres_floor_w(&d)` | The lowest width in use (`min_pct`, or lower where the automatic floor moved it), to remember with the size. |
| `pin_dynres_enable(&d, on)` / `pin_dynres_enabled(&d)` | Turning it on or off starts again from the full size. |
| `pin_dynres_set_min_pct(&d, pct)` | The lowest scale. |
| `pin_dynres_apply_settings(&d)` | Reads `dynres` and `dynres_min` (below). Returns 1 if on. Call it where you handle `pin_engine_settings_changed()`. |
| `pin_dynres_begin_frame(&d)` | The size to render this frame. Also tells the OS the scale for the performance overlay when it changes, and every 2 s. |
| `pin_dynres_end_frame(&d, ms, kind)` | This frame's cost. |
| `pin_dynres_scale_x10(&d)`, `pin_dynres_size(&d)` | The current scale (tenths of a percent of the width; 1000 = full) and size, for your own indicator. |

### Frame-rate target

60 fps by default. `pin_dynres_set_target_fps(&d, 30)` (after init, before
`start_at`) rounds to a whole number of display refreshes (60 Hz: 60, 30, 20,
15 ...) and sets the frame budget accordingly. At 60 Hz, a GPU frame over
87% of budget triggers a drop toward 78%, and climbs target at most 85%.
With a budget of at least 25 ms (including 30 and 20 fps), these limits
are 93%, 86% and 90%. A failed climb backs off for 20 seconds at the target
rate, doubling for repeated failures up to 160 seconds. The floor and
overlay's GPU figure all follow it. The SDK does not own your presents, so pace
them: `pin_dynres_pace(&d)` just before presenting (sleeps until the frame is
due), `pin_dynres_presented(&d)` just after (waits for that latch). Or present
every `pin_dynres_interval(&d)` vblanks yourself. The shader engine uses 30 as
the screensaver: infinite-chocolate gets 496x280 at 30 instead of 336x190 at 60.

### What to measure

- **GPU time (preferred):** `pin_dynres_gpu_us(&us)` reads the GPU's busy time
  so far (OS 7 dynres, PDR1 minor 2; 0 = cannot tell). Read it before you
  submit and after the frame's fence; pass the difference with the time since
  the last frame started to `pin_dynres_end_frame_gpu(&d, gpu_ms, frame_ms)`.
  At 60 fps the controller drops resolution when
  the GPU takes over 87 % of the budget (14.5 ms of 16.7) and climbs to a
  size predicted to take under 85 %. Predictions use a cost model fitted from
  the averages at the last two sizes: a fixed part (job setup, probes, tile
  overheads) plus a part that grows with the pixels. Sizes are 16 px steps, so
  at small sizes one step is a big jump: procedural-ocean stops at 112x64
  (68 %) because 128x72 costs 87 %, on the drop line. A frame late (over 1.25 budgets) while
  the GPU was busy under half the budget is **CPU-bound**: the size is left
  alone and the overlay says so. Times are the OS's job scheduler's (job kick
  to done interrupt), so only the program on screen should use the GPU.
- `PIN_DYNRES_WORK_TIME`: CPU and GPU time of the frame, **without** the wait
  for vsync. This shows the headroom, so the controller can tell whether the
  next size up still fits. pgl: `pgl_frame_ms()`. Vulkan: the time from
  starting to record to the frame's fence, as the shader engine measures it.
- `PIN_DYNRES_INTERVAL`: the time between presented frames. It is all you
  have when you cannot see GPU time, but a vsynced interval is 16.7 or
  33.3 ms whatever the load, so the controller cannot see headroom. It climbs
  on a guess, and drops back if the climb does not fit.

### Rules (the same for every program)

| | |
|---|---|
| Budget | 16.7 ms (60 Hz). Work time over it is a miss; an interval over 1.25 x it is a miss. |
| Settle | The first 3 frames at a new size are not judged: earlier frames may still be in flight. |
| Start | Until a frame fits, with work times, one slow frame is enough: it jumps straight to the size predicted from it (settles from 2.8 s per full-size frame in 2 frames in the host test). |
| Automatic floor | With `floor_pct` set: when frames at the lowest size still miss - one frame at the start, else 2 of the last 4 - the lowest size moves down to the size predicted to meet the aim, never under `floor_pct`. With GPU time the aim is the budget itself (87 % of it: 60 fps), so a shader too heavy for `min_pct` goes as low as 60 fps needs (infinite-chocolate: 30 fps at 26 % before, 60 fps at about 18 % now). With work time or intervals (no GPU figure) the aim is `floor_ms` (0 = twice the budget: 30 fps), and content between 30 and 60 fps at `min_pct` stays there. Off (0) = never below `min_pct`. The overlay's GPU figure is the GPU's busy share of the time between frames (at most 100 %). |
| Down, fast | 2 misses in the last 4 frames. The new size comes from the slow frame (time grows with pixels, aimed at 78 % of the budget with GPU time, 85 % with work time), 15 % narrower with intervals; at least about 8 % of the full width. Reacts in about 5 frames. |
| Up, slowly | 60 frames in a row with room (GPU time: the next step predicted under 70 % of the budget; work time: under 90 %; intervals: no miss), then one step adding about a quarter of the pixels (k/8 steps, at most 4 % of the width: a fixed step multiplied a 64x36 picture fourfold, which never fitted). |
| Stalls | Frames over 3 x this size's average (the system busy: an install, the card, a slow chore) are ignored unless they last 30 frames; then they are the picture's cost. |
| Hysteresis | A drop within 2 s of a climb returns to the size before the climb, keeps the size that failed out of reach for 20 s and doubles the 60 frames (up to 8 s). 10 s without a drop halves them again. |
| Single hitches | One slow frame (a load, a garbage collection) does not drop the size. |
| Clamp | Never below the lowest scale, never above the full size. |

Host tests: `python tests/host/run_dynres.py` (drops at the first slow frame
of a 30 ms load and settles where it fits; climbs from 50 % to full in about
16 s, at least a second apart; no oscillation at the edge of the budget;
clamps; ignores single spikes; a 2.8 s full-size frame settles at 30 fps
below the minimum within 2 frames; a remembered start stays put).

## The setting

Add `"dynamic_resolution"` to your manifest. It adds two standard settings,
which the mini-dash shows under **Engine settings** while your program runs:

```json
"dynamic_resolution": { "default": false, "min": 50 }
```

or simply `"dynamic_resolution": true` (off, 50 %).

| Setting | Type | Values |
|---|---|---|
| `dynres` "Dynamic resolution" | toggle | `default` (false if absent) |
| `dynres_min` "Lowest resolution (%)" | range | 25..100 in steps of 5; `min` (50 if absent) |

- **Engines:** they come after the engine's own `settings` (together at most
  8). Settings are per engine, so every game the engine runs shares them.
- **Games** (`"type": "game"` with their own program): a game may not declare
  `settings` of its own, but `dynamic_resolution` gives it these two. The
  values are stored per game, in
  `system/config/engine-settings/<game id>.json`.
- **Engine-run games** use their engine's: the key is refused there.
- **Screensavers run by an engine** (the shader engine) read the engine's
  values when they start, but a screensaver cannot open the mini-dash; the
  values are changed where the engine runs as a game, or in that file.
- `pin build` / `pinpkg` check the key. On an OS without these settings
  (before OS 7 dynres), or one that serves settings to engines only,
  `pin_engine_setting_get` returns your manifest's defaults.

## The performance overlay

`pin_dynres_begin_frame` reports the scale through the PDR1 side table
([`pin_dynres_abi.h`](../include/pinstant/pin_dynres_abi.h)) when the size
changes, and every 30 frames while it is on, with the lowest scale in use,
the GPU's share of the budget and the CPU-bound flag (`report3`; older OSes
get `report2` or `report`). The overlay shows it in each level:
"60.0 FPS  75%" (FPS), "75% res" in place of the average (graph), a
**Resolution** row "1440x810 (75%)" (detail), and on the full level always
**Resolution** "1440x810 -> 1920x1080" and **Dynamic** "75%, min 35%, GPU 81%"
(or "CPU-bound", or "off"). It disappears when the
program turns it off, ends, or stops reporting for 3 s. An OS without PDR1
ignores the report.

## Adopters

- **Shader engine** (`madninjaskillz/shader-engine`, branch `dynres`, on by
  default with a 35 % minimum): 100 % is the display's size for every
  shader; the package's own size is used only with the setting off. Shaders
  with buffers are rebuilt at each new size with their buffers rescaled into
  it, so feedback effects carry on. The automatic floor (3 %) keeps heavy
  shaders at 30 fps, and the size each shader settles at is remembered for
  its next start. It measures GPU time per frame (`pin_dynres_gpu_us` around
  its submit and fence), falling back to work time on an older OS. Its ENGINE-DESIGN.md section 17 has the details.
- **pgl games:** `pgl_render_size` + `pgl_frame_ms`, as above (not with
  `pgl_fx` effects, which are sized for the full frame).
- **vkQuake:** not yet (its renderer presents through its own swapchain path).
