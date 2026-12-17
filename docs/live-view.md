# Live view (PLV1)

`<pinstant/pin_live_view.h>` is an optional side table for **shells**. It lets
the dashboard show where a suspended game stopped, and place the picture of
the game frozen in memory anywhere on screen while the dashboard is in front.
It is separate from ABI 1: nothing in `struct pin_abi` changed, and a console
without it returns NULL.

```c
const struct pin_boot *b = pin_boot_info();
const struct pin_live_view_api *lv =
    (const void *)b->get_abi(PIN_LIVE_VIEW_ABI, sizeof *lv);   /* "PLV1" */
if (!lv) { /* older console: show artwork */ }
```

Only a program started as a shell is given the table. Call it from the main
context.

## The still of a suspended game

Every time a game is frozen the kernel keeps its last frame. When the
snapshot reaches the game card, a 960x540 copy is written beside it, so the
picture is there after a restart and after a system update. It goes when the
snapshot goes (quit, ended, replaced, deleted).

`app_suspend_list()` marks an entry that has one with `PIN_SUSPEND_F_STILL`
in `_reserved[0]`.

```c
struct pin_live_still st = { .size = sizeof st };
if (lv->still_info(id, &st) == 0) {
    uint32_t *px = malloc((size_t)st.stride * st.height);
    if (lv->still_read(id, px, st.stride * st.height, &st) == 0) {
        /* XRGB8888, top row first, st.width x st.height, no row padding */
    }
}
```

| Result | Meaning |
|---|---|
| `0` | `*out` is filled; `still_read` also copied the pixels |
| `PIN_E_NOENT` | no still for this game: show its artwork |
| `PIN_E_NOSPC` | the buffer is too small; `*out` says what is needed |
| `PIN_E_IO` | the file was damaged; it has been removed |
| `PIN_E_INVAL` | not a game id |

Read the size from `*out`; do not assume 960x540. `PIN_LIVE_STILL_MEMORY` in
`flags` says the picture is from the last freeze and newer than the card's.
`still_read` reads and unpacks a file: call it once per game and keep the
result, not every frame.

A still can outlive the game it shows: after a system update the snapshot may
no longer resume. `app_suspend_list()` is what says whether it can.

## Kept card art (OS 7)

A game whose manifest names no card, cover or hero art gets one picture kept
by the console: taken at a clean quit (not a crash or a forced close), or its
suspend still. Near-black and flat frames are skipped, and the first good one
stays. `art_read` was appended to the table: check `size` before calling it.

```c
const struct pin_live_view_api *lv = ...;   // as above
if (lv->size >= offsetof(struct pin_live_view_api, art_read) + sizeof lv->art_read &&
    lv->art_read(id, px, cap, &st) == 0) { /* 960x540 XRGB, as still_read */ }
```

Same results as `still_read`; `PIN_E_NOENT` when none is kept. Show it after
the game's own art and before a placeholder. Uninstalling the game removes it.

## The picture of the game frozen in memory

`info()` describes the game held in memory (hold Home). With
`PIN_LIVE_F_VIEW` the kernel holds its last frame at full size and can show
it as a display plane:

```c
struct pin_live_info inf = { .size = sizeof inf };
lv->info(&inf);
if (inf.state == PIN_LIVE_FROZEN && (inf.flags & PIN_LIVE_F_VIEW)) {
    struct pin_live_place pl = { .size = sizeof pl, .flags = PIN_LIVE_PLACE_UNDER,
                                 .x = 96, .y = 652, .w = 384, .h = 216, .alpha = 255 };
    lv->place(&pl);
}
```

- The rectangle is in screen pixels (`view_w` x `view_h`), must lie inside the
  screen and be at least `min_w` x `min_h`.
- It takes effect with the caller's next `display_commit`, on the same
  vblank as that commit's planes, and stays until changed. `w = 0` hides it.
- `PIN_LIVE_PLACE_UNDER` puts it below the shell's planes. The shell then
  commits a `PIN_FMT_ARGB8888` plane (straight alpha) with alpha 0 where the
  picture should show. With pgl: set `pgl_plane_alpha = 1` and write the
  frame's alpha deliberately (`glColorMask`), because ordinary blending
  leaves it anywhere. Without the flag the picture is above the shell's planes.
- `PIN_E_NOENT`: there is no view; draw the still instead. `PIN_E_INVAL`: the
  rectangle is outside the screen or too small.
- When the shell ends (the game resumes, or another program starts) the view
  ends with it. The kernel keeps the last picture on screen until the next
  program's first frame.

The dashboard uses this for the morph between a game's card and the whole
screen. For a game suspended on the card there is no view: it draws the still
into the same rectangle.

## The game's sound

`audio(mode, ramp_ms)` sets how the game is heard: `PIN_LIVE_AUDIO_OPEN`,
`PIN_LIVE_AUDIO_MUFFLED` (low-passed and quieter) or `PIN_LIVE_AUDIO_CLOSED`
(swept shut, then silent), reached over `ramp_ms`. `PIN_E_NOSYS` on a console
without the filter, `PIN_E_NOENT` with no game.

## A game that keeps running under the dashboard

On a console whose kernel can (the Pi 400 from the live-run kernel on), a
game the user leaves with a held Home is not frozen: it keeps running, small,
in its card on the dashboard.

It is the user's choice: "Keep games running in the background" in the
dashboard's Settings > System, off by default (from OS 7). Off, every game
is frozen on Home as before. A shell says the setting with its stay call,
`app_launch(NULL, on ? "" : "off", PIN_LAUNCH_F_STAY)`: on, the shell also
stays loaded behind the games it starts; off, it is unloaded as before and
no game keeps running. The kernel keeps the last choice while the shell is
gone, and starts each boot with it off, so say it at every start. A kernel
without either answers `PIN_E_INVAL`: do not offer the setting then. `info()` then reports `PIN_LIVE_RUNNING`, and
`view()` works as for a frozen game, except that the picture moves.

### For the shell

- `place(x, y, w, h, flags)` as before. Add `PIN_LIVE_PLACE_REST` once the
  rectangle has stopped moving (the dashboard waits 200 ms): the kernel then
  tells the game it may render that small. Without the flag (a morph in
  progress) the game is only told when the rectangle grows by more than a
  quarter, so it never has to follow an animation. A kernel that does not
  know the flag answers `PIN_E_INVAL`; call again without it.
- Cut the hole only where the game's whole picture may show. The dashboard
  shows the still instead whenever a dialog, a page, a toast or a screen
  change is up, or the card is partly off the screen.
- Ask `info()` again now and then (the dashboard: twice a second). The game
  may have ended by itself or been frozen for a snapshot.
- Launching or resuming another game, quitting it, and restart / shut down
  need nothing new: the kernel freezes the running game first, with its sound
  swept shut, and writes it to the card.

### For the game

A game that does nothing at all keeps working: it is simply given less time,
gets no input, and is heard through a wall. To be a good citizen, handle
three events (`pin_abi.h`):

| Event | value | Meaning | What to do |
|---|---|---|---|
| `PIN_EV_BACKGROUNDED` (43) | `PIN_BG_NO_INPUT`, `PIN_BG_THROTTLED` | The dashboard is in front. You keep running, with no input, and frames may be dropped. | Pause a single-player game if that is what the player would want (or keep an attract loop, a race replay, a multiplayer match going). Do not save here: this is not a suspend. |
| `PIN_EV_VIEW_CHANGED` (45) | value = w, value2 = h | Your picture is shown about this size. The size is at least the card, in the screen's shape, width a multiple of 32, never under 320 wide (a 384x216 card: 384x216; the focused card: 416x234). | Render at this size from your next frame: commit a plane whose source is w x h. The display scales it into the card. |
| `PIN_EV_FOREGROUNDED` (44) | | You are in front again, full size, with input. | Go back to your normal render size before your next frame. |

Rules the kernel keeps to, so you can rely on them:

- `VIEW_CHANGED` comes only when the window has come to rest, never during
  the morph, and not for changes of less than a quarter downwards.
- Before a snapshot is written (another game is launched, restart, shut
  down) you get `FOREGROUNDED` first. So a snapshot always holds a game that
  believes it is in front at full size, and it resumes as that.
- Every wait you make (`display_commit`, `display_wait_vsync`, `gpu_wait`,
  `gpu_wait_bo`, `time_sleep_us`) is where the dashboard gets the core back.
  A game that spins without ever waiting is cut off after a slice and carries
  on in the next one. It still works; it just gets less done.
- A long call into the kernel (reading a big file) cannot be interrupted, and
  holds the dashboard's frame up. Load in pieces while backgrounded if you can.

**If you ignore `VIEW_CHANGED`:** 1.5 s after it, a game still committing a
plane of more than twice the suggested area is shown at half its frame rate.
That is the whole cost; nothing else changes. It exists because a game that
renders 1280x720 into a 384x216 card takes GPU time the dashboard needs.

**Changing the render size.** With `pgl` it is one call, and nothing else in
the game changes (coordinates, viewports and textures stay as they are):

```c
case PIN_EV_VIEW_CHANGED: pgl_render_size(e.value, e.value2); break;
case PIN_EV_FOREGROUNDED: pgl_render_size(0, 0); break;      /* full size */
```

The Quake port (`ports/quake/src/pin_glue.c`) does exactly this. With the
display and GPU calls directly, commit a plane with the new source size
(allocate the smaller target once and keep both).

**Not kept running:** a game that owns threads (PTH1) is frozen in memory as
before, and so is any game on a console without the display view. Media apps
are not muffled (the sound filter leaves media owners alone).

`focus()` and `checkpoint()` still return `PIN_E_NOSYS`.

## Test

`bash tests/host/run_live_view_test.sh` checks the layout and the call shapes.

## Shell textures and game input focus

Shells can query PIN_LIVE_SURFACE_ABI using the size of
`struct pin_live_surface_api` from `pinstant/pin_live_surface.h`.
Use PLV1 for a simple live rectangle. For an ordinary sampleable texture,
use PLS2 and call `pgl_live_texture(next, api, w, h, radius, &serial)` on
the shell main thread. Reserve two fresh texture names and initialize the
64-bit serial to zero. Pass the spare name. On 0, swap names and draw the
new texture. On 1, draw the previous texture. On error, use card art.
Use PLV1 place with zero width to hide the game.

The GPU writes the shell's RGBA8 texture directly. The game retains its own
buffers. Dimensions range from 32 by 8 to 960 by 540. Reset the serial
when changing the corner radius. Delete both textures and start again on
resize or session change. Apply UV cropping, transforms or effects as for
any other texture.

Games can continue presenting while the mini-dash is open. PIN_EV_INPUT_FOCUS
with value 0 means the OS owns input, and 1 returns it. Clear held actions
on focus changes. libpin does so automatically. Keep pumping events and
honour real pause, suspend and quit requests as usual. Games can opt into
[pausing simulation](input.md#choosing-whether-to-pause-gameplay) with
`pin_set_pause_on_minidash(1)`.
