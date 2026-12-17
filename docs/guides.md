# Guides: game guides in the mini-dash and over the game

The **Guides** microapp (`org.pinstant.micro.guides`, `apps/micro/guides`)
opens over a game from the mini-dash (Hold Home) and lists guides for that
game:

- **Your own files** in the app's save folder: on the card
  `pinstant/saves/org.pinstant.micro.guides/guides/<game id or title>/*.txt`
  (`.md`, `.html` too), or a file named after the game directly in that
  `guides/`. (Apps may only use their own folders: `storage.all` is for
  shells.) Matched by the game's id, the last part of its id, or
  its title (letters and digits only, case ignored). Plain text with
  `Title` / `=====` underlines, Markdown `#` headings and HTML `<h1>`..`<h6>`
  become sections.
- **StrategyWiki** (CC BY-SA 4.0): "Find on StrategyWiki: <game>" or a search
  by any name (on-screen keyboard). Picking a guide downloads its pages one at
  a time (the root, then the order of its Table of Contents, then the rest) as
  plain text (TextExtracts: pictures and tables are left out) and keeps it on
  the console as `guides/<game id>/<Title> (StrategyWiki).txt` in the app's
  LOCAL folder (the system drive, not synced to the cloud; the save folder
  when there is no system drive), with a
  header naming the source URL, the licence and the authors, and an "About
  this guide" section. From then on it works offline.

**Reading:** Up / Down a line, A or Right a page, Left a page back, LB / RB
the previous / next section, Y the list of sections, B back. The place is
remembered per game and guide (`positions.txt` in the app's save folder). The
source and licence are shown under every guide.

**Over the game (OS 7):** X pins the guide to the game. Close the mini-dash
and the OS draws it as a see-through side panel while the game runs and stays
playable. Hold Select and press Up / Down (scroll), LB / RB (page), Left /
Right (section) or Y (hide / show; Select + Y, not Y alone): those presses
never reach the game.
Opening Guides again picks up where the panel was; "Take the guide off the
game" unpins it. The overlay is the kernel's GDO1 side table
(`include/pinstant/pin_guide.h`, kernel `docs/guide-overlay.md`); on OS 6 the
app reads guides but can't pin them.

## Sources (checked 2026-12-11)

| Source | Verdict |
| --- | --- |
| GameFAQs | **Not used.** Its pages answer automated clients with a Cloudflare challenge (HTTP 403, robots.txt carries `Content-Signal: ... use=reference`), it has no public API, and it is owned by Fandom, whose Terms of Use forbid "any robot, spider, scraper or other automated means to access the Services for any purpose without our express written permission". FAQ authors also keep the copyright of their guides. |
| Fandom wikis | **Not used online.** The text is CC BY-SA (some wikis GFDL), but the same Fandom Terms of Use clause covers the MediaWiki API. Pages saved by hand into the guides folder work as your own files. |
| StrategyWiki | **Used.** Text CC BY-SA 4.0 (`StrategyWiki:Copyrights`; contributions before 2024-10-01 CC BY-SA 3.0). robots.txt allows `/w/api.php`. The app follows MediaWiki API etiquette: its own User-Agent (`PinstantGuides/1.0 ...`), one request at a time with a pause between, only when the player asks, and each guide is downloaded once and kept. Images (often fair-use game assets) are not downloaded. |
| Your files | Always supported. |

## Tests

`python apps/micro/guides/test/run.py`: the conversions, matching, the API
replies and positions (`test_gd.c`), then the window in the PC harness with
StrategyWiki and the card faked (open your own file, pin it; find, download
in contents order, the attribution header; an OS without the overlay).
