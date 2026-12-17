# Control hints

The row of "A Select · B Back" at the bottom of a screen. Pinstant draws it
one way everywhere (the dashboard's footer, the mini-dash and its
microapps, modal apps, games) and always for the controller the player is
using now: plug in a PlayStation pad and the hints become shapes, press a
key and they become key caps, switch a Switch pad to the Xbox layout and
"A" moves to where the A button is.

Header: `<pinstant/pin_hints.h>`. The glyph code is in libpin (linked
into everything); the pinui helpers are in libpinui (`"libs": ["pinui"]`).

## The quick way (pinui: modal apps and microapps)

```c
#include <pinstant/pin_hints.h>
#include <pinstant/pinui.h>

static const struct pin_hint hints[] = {
    { PIN_HINT_CONFIRM, "Open" },
    { PIN_HINT_ALT,     "Delete" },
    { PIN_HINT_BACK,    "Back" },
};
...
pui_hint_bar(&ui, 24, win.h - 30, hints, 3, 0);      /* left edge, row centre */
```

`pui_hint_bar` asks the console what was used last, picks the glyphs and
draws them with the console's measurements. Redraw when
`pui_hints_generation()` changes (it changes the moment the player picks
up another controller). `PIN_HINTS_RIGHT` right-aligns the row to x.

## Any renderer (games)

The glyph code draws through five callbacks, so it works on a GPU, a
software framebuffer, or anything else:

```c
struct pin_hints_draw d = { my_ctx, my_rrect, my_ring, my_text, my_text_w, my_line };
struct pin_input_hint st;
struct pin_hints_ctx cx;
pin_hints_query(&st);                 /* each frame is fine: it is one call */
pin_hints_ctx_init(&cx, &st, 0);      /* 0 dark colours, 1 light */
pin_hints_bar(&d, &cx, x, cy, hints, n, 0, 0);
```

- `rrect(user, x, y, w, h, r, argb)`: a filled rounded rectangle (r = 0 a box).
- `ring(user, x, y, w, h, r, t, argb)`: its outline, t px thick, inside the box.
- `text(user, face, x, y_top, argb, s)` / `text_w` / `line`: face
  `PIN_HINTS_FACE_KEY` is the key-cap text (the console uses 16 px bold),
  `PIN_HINTS_FACE_LABEL` the labels (the caption style, 18-20 px).

A pinui canvas has ready callbacks: `pui_hints_backend(&d, &canvas)`.
`pin_hints_glyph()` draws one glyph on its own (an in-game prompt over an
object, say). You may change `cx.style` colours to fit your game; keep
the sizes.

## Actions

| Action | Pad | Keyboard (default) |
|---|---|---|
| `PIN_HINT_CONFIRM` | A (`PIN_PAD_A`) | Enter |
| `PIN_HINT_BACK` | B | Esc |
| `PIN_HINT_ALT` | X | X |
| `PIN_HINT_INFO` | Y | I |
| `PIN_HINT_MENU` | Start / Menu / Options / + | M |
| `PIN_HINT_OPTIONS` | Back / View / touchpad / - | Tab |
| `PIN_HINT_TAB_PREV`, `_TAB_NEXT`, `_TABS` | LB, RB, both | Q, E, Q E |
| `PIN_HINT_PAGE` | LT + RT | PgUp PgDn |
| `PIN_HINT_SCROLL` | right stick | up/down arrows |
| `PIN_HINT_MOVE` | d-pad | arrow keys |
| `PIN_HINT_LEFT_RIGHT`, `_UP_DOWN` | arrows | arrows |
| `PIN_HINT_HOME` | Home | Home |
| raw: `PIN_HINT_A` .. `_Y`, `_LB`, `_RB`, `_LT`, `_RT`, `_LS`, `_RS`, `_START`, `_SELECT`, `_DPAD` | that button | as above |
| `PIN_HINT_KEYS_ONLY` | (left out) | `keys` |

`keys` in a `struct pin_hint` replaces the keyboard side: caps separated
by spaces (`"Ctrl S"`), `"<>"` and `"^v"` for arrow pairs, `"arrows"` for
all four. `""` leaves the hint out on a keyboard (a pad-only action).

The kernel already swaps A/B and X/Y for a pad on the Nintendo layout, so
`PIN_PAD_A` is always the confirm button; `PIN_HINT_CONFIRM` draws the
glyph of the button that sends it.

## What each family shows

- **Xbox** (360, One, Series): A B X Y in green, red, blue, yellow; LB RB
  LT RT; the View and Menu marks.
- **Nintendo** (Switch Pro, 8BitDo in Switch mode): neutral buttons with
  the letters where Nintendo prints them (east A, south B, north X, west
  Y), so with the Nintendo layout confirm is "A" on the right, with the
  Xbox layout it is "B" at the bottom; L R ZL ZR; + and -.
- **PlayStation**: cross, circle, square, triangle; L1 R1 L2 R2; Options
  and the touchpad.
- **Generic HID pads**: A B X Y on neutral buttons, Xbox shoulder names.
- **Keyboard or mouse**: key caps.

Everything is drawn from shapes and text; there is no controller artwork.
`tests/host/run_hints_test.sh` draws a contact sheet of every family.

## The state: HNT1

`pin_hints_query()` fills a `struct pin_input_hint` (32 bytes):

- `device`: `PIN_HINT_DEV_KEYBOARD`, `_MOUSE` or `_PAD`, whichever was
  used last. A key or button going down counts, a stick pushed past the
  deadzone, a mouse click, wheel or a deliberate move; held keys, idle
  sticks and a nudged mouse do not, so hints never flicker.
- `family`, `pad_kind`: of the pad used last (kept while the keyboard is
  in use, so switching back is instant).
- `flags & PIN_HINT_F_SWAPPED`: that pad's face buttons are swapped
  (Devices > its settings > Button layout; Switch pads default to it).
- `generation`: changes whenever any of the above does.

On OS 7 this comes from the kernel's HNT1 side table
(`get_abi(PIN_HINTS_ABI)`), which every program may read, games and
microapps included. On an older OS the library falls back to
`input_last_device` (keyboard or pad and the pad's kind, no mouse, no
layout setting: Switch pads are assumed to be on their default Nintendo
layout) and sets `PIN_HINT_F_FALLBACK`.

## Who uses it

- the dashboard's footer (a verbatim copy of `pin_hints.c` in its `src/ui`);
- the kernel's mini-dash (`src/kernel/pin_hints.c`, also a verbatim copy);
- microapps and modal apps through `pui_hint_bar`.

Change `runtime/libpin/pin_hints.c` and `include/pinstant/pin_hints.h`
here, then copy both to the kernel and the dashboard: the kernel's
`test/test_pad_glyph_mirror.py` checks the dashboard's hint bar against
the mini-dash's.
