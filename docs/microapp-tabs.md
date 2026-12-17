# Microapp tabs (dashboard 7.2)

An app (`"type": "app"`, usually a microapp) can have a dashboard tab of its
own instead of only a tile on the Apps tab. Apps that name the same tab id
share one tab.

```json
"tab": { "id": "media", "title": "Media", "icon": "play" },
"hide_from_apps": true
```

- `tab.id`: 1 to 23 of `a-z 0-9 - _`. Apps with the same id share the tab.
- `tab.title` (optional, at most 23 bytes): the tab's name. Known ids have a
  built-in name that wins (`media` Media, `social` Social, `music` Music,
  `video` Video); otherwise the earliest-installed app's title is used, and
  then that app's own title.
- `tab.icon` (optional): a built-in glyph for the tab bar and its page, one of `play`,
  `media`, `music`, `tv`, `video`, `users`, `people`, `social`, `chat`,
  `message`, `globe`, `star`, `gamepad`, `camera`, `clock`, `sparkle`.
- `hide_from_apps` (optional, needs `tab` or `minidash_tab`): the app is no
  longer listed on the dashboard's Apps tab. It is still in Settings > Storage.
  A microapp leaves the mini-dash's Apps list only when it has a `minidash_tab`.

The dashboard reads both fields from the installed `manifest.json`. App tabs
appear between Store and Settings, sorted by title. The main bar shows each
tab's icon and the active tab's name. Tabs without a recognised icon use
their first letter. The bar fits six app tabs. With more than six, it shows
the first five and groups the rest under **More**.

A tab with one app shows that app: its picture, what it is,
**Open** (OK) and **Details**. A shared tab adds a row of chips, one per app.
The focused chip picks the app, and the dashboard remembers the choice. Opening
the app runs it over the dashboard, just as from the Apps tab. When the last
app of a tab is uninstalled, the tab goes away. Apps without these fields
work as before. Older dashboards and kernels ignore the fields.

`pin package` checks the fields (see `tools/pinpkg/pinpkg.py`).

## Mini-dash tabs (kernel 7.2)

A microapp (`"presentation": "micro"`) can also have a tab in the mini-dash,
the panel that opens over a game, and run inside it. To appear only there,
omit `tab` and use the following fields. Social, Jellyfin and DLNA do this.

```json
"minidash_tab": { "id": "media", "title": "Media", "icon": "play", "compact": true },
"hide_from_apps": true
```

- `id`, `title`, `icon`: as for `tab` above (the same ids, sizes and icons;
  `media` and `social` have built-in titles).
- `compact` (**required**, `true`): the app lays itself out in the tab body
  (about 600 x 680 at 1080p). The console doesn't scale windows, so an app
  without a compact layout gets no tab: it stays on the Apps list, opening
  over the mini-dash as before. `pin package` refuses a `minidash_tab`
  without `"compact": true`.

App tabs follow Apps. Only the active tab shows its title beside its icon. A
shared tab has a selector. The visible selection loads immediately. Left
and Right change the selection, and Down or confirm gives the loaded app
focus. A single-app tab focuses its content immediately. The app runs
with argv[1] = `tab=<id> w=<w> h=<h>`; `pin_micro_tab()` (pin_micro.h) reads
it:

```c
struct pin_micro_tab_info tab;
if (pin_micro_tab(&tab)) present_compact(tab.w, tab.h);   // about 600 x 750
...
if (back && at_root) {
    if (pin_micro_tab(0)) pin_micro_tab_unfocus();   // the tab strip gets the input
    else pin_request_quit();
}
```

`pin_micro_tab_open_full()` swaps the tab for the app's full window over the
mini-dash ("Open full app", for what doesn't fit in the tab).

In compact mode, check for unused Up after widgets and spatial navigation
have had a chance to handle it. This preserves navigation inside a list.

```c
int moved = pui_end(&ui);
if (pui_up_at_edge(&ui, moved)) pin_micro_tab_unfocus();
```

While the app runs in its tab, Q/E and LB/RB change tabs even while the app has focus.
Returning to the same app resumes it.
Opening a different app quits it (one microapp at a time). Home closes the
mini-dash and quits the app. Kernels without mini-dash tabs ignore the field
and the app opens over the mini-dash as before; `pin_micro_tab()` then
returns 0, and `pin_micro_tab_unfocus()` would act as a quit request.

## Window glass (kernel 7.2)

A modal app's or microapp's window gets the same glass as the mini-dash's panels: the console
draws a blurred, dimmed copy of what is behind the window, cut to the window's rounded corners,
under it (kernel `docs/modal-apps.md` "Window glass"). The glass follows Settings › Theme:
Glass on or off, Glass blur, and Glass dim. In a mini-dash tab the window sits on the panel's own
glass instead.

- **The app's side:** leave the window's background clear. pinui does that for you: when
  `theme_get` reports `PUI_THEME_WINDOW_GLASS` (flag 4), `pui_window_frame()` draws only the rim,
  and `pui_window_bg()` is 0 (clear) instead of the theme's BG. Cards, rows and buttons stay
  opaque. The window must be ARGB (pinui's is). An older console, or Glass off, doesn't report
  the flag, and the frame is opaque as before.
- **Opting out:** `"window_glass": false` in pin.json, for an app that must stay opaque (video,
  say). pinpkg accepts it only for `"presentation": "modal"` or `"micro"`.
- **PC harness:** `apps/modal/host` draws the same glass under the window. `HOST_GLASS=0` turns it
  off; `HOST_GLASS_BLUR` (0..30) and `HOST_GLASS_DIM` (50..100) set the theme's values.
- `struct pui_theme` now names the two fields that were `_reserved`: `glass_blur` (0..30) and
  `glass_dim` (50..100; 0 from an older console means 75).

### Media browsers

Use the `media` tab for browsing sources and starting a queue. Playback controls and artwork belong to the mini-dash. The OS keeps the selected browser running while its selector or player has focus, so discovery can finish without a button press. Other tabs still park when hidden.

Allocate the full tab plane once. On `PIN_EV_VIEW_CHANGED`, use `value` and `value2` as the width and usable height starting at the top of that plane. The player reserves only its own height while visible. Clear the remaining pixels to transparent. On `PIN_EV_INPUT_FOCUS`, show the selection ring only when `value` is 1. Reset pending input on each transition.

A list starts as one focus target. Use `pui_list` or `pui_list_input` for custom rows. Confirm activates the list. A second Confirm chooses a row. Up on the first row, Down on the last row, and either horizontal direction release a vertical list. The same input reaches the next control if there is one. Down into a nonempty list enters the first row immediately when there is nothing below. Confirm on the outline resumes the remembered selection. Set `ui.control_below` for a docked player and `ui.focus_from_above` on a Down handoff from the host. Use `pui_back` before page navigation so the first Back leaves the rows and keeps the selection. Reset activation when the app loses input focus.

With the list inactive, Up at the top returns to the app selector using `pin_micro_tab_unfocus()`. At the bottom, Down calls `pin_micro_tab_player()`. If no player is available the browser keeps focus. Up from the first transport control resumes the same browser and selection. F2 or Y can shortcut to the player from a long list.
