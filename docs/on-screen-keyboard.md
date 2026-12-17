# The on-screen keyboard

One keyboard for the whole console. When a player activates a text field
with a pad, the OS brings up its on-screen keyboard: a glass panel at the
bottom of the screen, over your app, which keeps running and keeps drawing
its own field. The OS takes the pads while it is up and gives you the text
after every change, then Done, Cancel, or "a physical keyboard was used".
With a keyboard, typing goes straight into your field as before.

Most apps want the pinui text field, which does all of this by itself. The
raw table (`pin_osk.h`) is there for apps with their own UI.

## The pinui text field

```c
#include <pinstant/pinui.h>
#include <pinstant/pin_osk.h>            /* the kinds */

static char name[64];
static const struct pui_field_opts o = { "Your name", PIN_OSK_TEXT, 0, 30 };
unsigned r = pui_text_field(u, ID_NAME, x, y, 600, 52, name, sizeof name, "Type a name...", &o);
if (r & PUI_FIELD_DONE) save_name(name);  /* Done / Search on the keyboard, Enter on a keyboard */
```

- Focused, a physical keyboard types into it (Backspace, Enter = `DONE`).
- Activated (A, Enter, a click) after a pad or a pointer was used last
  (`pin_osk_wanted()`, from the control hints' "device used last"), it opens
  the keyboard. `name` follows every edit (`PUI_FIELD_CHANGED`); the end is
  `PUI_FIELD_DONE` or `PUI_FIELD_CANCEL` (the text is put back). While it is
  up the field reports `PUI_FIELD_EDITING`.
- `pui_field_opts`: the keyboard's `title` (default: the placeholder), the
  `kind` (`PIN_OSK_TEXT`, `_SEARCH`: Done reads Search, `_NUMBER`: a number
  pad, `_URL`, `_EMAIL`, `_PASSWORD`: masked, here and on the keyboard),
  extra `flags` (`PIN_OSK_F_MULTILINE`: an Enter key), `max_len` in
  characters. The keyboard shows the text on its own preview line unless you
  pass `PUI_FIELD_NO_PREVIEW` (when your field stays in view above it: the
  panel is about 500 px tall at 1080p).
- `pui_text_field_activate(id)`: activate it on its next draw (a "Search..."
  row that leads to a page with the field).
- `pui_keyboard_up()`, `pui_keyboard_close()`. Leaving the page (the field
  is not drawn in a pass) closes the keyboard.
- Text is UTF-8: the keyboard types £, €, ß, é, ü ... (its layout follows
  the keyboard layout setting: UK, US, German, French), and pinui's faces
  draw ASCII, Latin-1, Œ œ Ÿ € • … (`pui_text` is UTF-8 now).
- Add `runtime/libpinui/pui_textfield.c` to host builds; `pin build` takes
  all of libpinui.

### An older OS

On an OS without the keyboard (an OS older than the OSK1 table; `pin_osk_get()` returns
NULL) pinui draws its own: four rows of letters, digits and symbols, Shift,
Space, Delete and Done, at the bottom of your canvas, over everything
(`pui_end` draws it). While it is up pinui routes the pad and keyboard events
to it, so the rest of your page sees none. Same results, same code.

## The raw table (`pin_osk.h`, OSK1)

```c
const struct pin_osk_api *osk = pin_osk_get();      /* NULL: an older OS */
struct pin_osk_params p = { .size = sizeof p, .kind = PIN_OSK_SEARCH,
                            .flags = PIN_OSK_F_PREVIEW, .max_len = 40,
                            .title = "Search", .text = query, .cursor = -1 };
if (osk && osk->open(&p) == 0) up = 1;

/* every frame */
static struct pin_osk_event ev;
while (up && (ev.size = sizeof ev, osk->poll(&ev) == 1)) {
    copy(query, ev.text);                 /* EDIT, DONE, KEYBOARD; CANCEL: the text it opened with */
    if (ev.type == PIN_OSK_EV_DONE) run_search(query);
    if (ev.type != PIN_OSK_EV_EDIT) up = 0;
}
```

| | |
| --- | --- |
| `open(&params)` | 0, `PIN_E_INVAL`, `PIN_E_BUSY` (another program's keyboard is up). Opening again replaces yours. |
| `poll(&ev)` | 1 = news: `EDIT` (the whole text and the cursor, after any change), or the end, once: `DONE`, `CANCEL` (`text` = what it opened with), `KEYBOARD` (a physical key closed it; its character is in `text`: go on with direct typing). 0 = nothing new. `ev.panel_y` is the panel's top in screen pixels. |
| `close()` | take it away (no event) |
| `set_text(text, cursor)` | you changed the text while it is up |

Params: `kind` (above), `flags` (`PIN_OSK_F_MULTILINE`, `PIN_OSK_F_PREVIEW`: a
line with the text on the panel, `PIN_OSK_F_KEEP_ON_KEY`: a physical key types
into the keyboard instead of closing it), `max_len` (characters, at most 500),
`title` (up to 63 bytes), `text` (UTF-8, up to 1023 bytes), `cursor` (byte
offset, -1 = the end).

While it is up the OS has the pads: your app sees Guide only (Home works),
sticks centred, and buttons held when it closes stay away until released.
A physical keyboard's keys go to it too, unless they close it. The panel
shows only while your app is in front (it hides under the mini-dash, and
for a microapp it shows over the mini-dash). Microapps get the table too.

## What the player sees

| Pad | Does |
| --- | --- |
| D-pad / left stick | move between keys |
| A | type the key |
| B | delete |
| Y | space |
| X | shift, caps lock |
| LB / RB | move the cursor |
| LT / RT | letters / accents / symbols |
| Start | Done (Search) |
| View / Back | Cancel |

The control hints along the panel's bottom follow the controller used last
(Xbox, PlayStation, Nintendo glyphs, or keys). A pointer clicks keys (right
click deletes); a physical keyboard types with its own layout (£ on a UK
Shift+3, ß / ü / ö / ä on German, é / è / ç / à on French, € with AltGr).

## Who uses it

Social (find people, chat), Guides (search StrategyWiki), the dashboard
(search, console name, store URL, store names), `samples/hello` (the raw
table: Y types). The kernel's side is its `docs/on-screen-keyboard.md`.

## Tests

`python apps/micro/social/test/run.py` and `python apps/micro/guides/test/run.py`
run the field both ways in the PC harness: pinui's own keyboard (the harness
has no OS keyboard) and, with `HOST_OSK=1`, a fake OSK1 table driven by the
script (`osk:<text>` an edit, `osk!done`, `osk!cancel`, `osk!kbd`).
