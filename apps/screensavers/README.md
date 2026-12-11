# Example screensavers

Three screensaver apps for pinstant, MIT, original work:

| Folder | Id | What |
|---|---|---|
| `clock/` | `org.pinstant.saver.clock` | Large digital clock (Plus Jakarta Sans, design-system colours), drifts slowly against burn-in; local time from the console's UTC + the `tz=` zone |
| `pipes/` | `org.pinstant.saver.pipes` | 3D pipes growing through space on the GPU (pgl), lit per vertex on the CPU once, 1080p60 |
| `artshow/` | `org.pinstant.saver.artshow` | Slideshow of random game art from the console's store (public catalog API, read-only), Ken Burns + crossfades + caption; RAM cache, small card cache for instant start / offline |

## What makes an app a screensaver

`pin.json` manifest: `"type": "app"`, `"category": "Screen savers"`. The
kernel (console `src/kernel/scrsave.c`, design in the console's
`docs/screensavers.md`):

- starts it when the dashboard has been idle for the time set in
  Settings (never during a game), in its own memory slot, over the frozen
  dashboard;
- passes `argv[1] = "tz=<IANA zone> store=<store URL> [preview=1]"`
  (`common/ss.c` `ss_args_parse`);
- ends it on the first key, button or stick movement **without asking it**:
  the dashboard's last frame is back at the next vblank. So a screensaver
  needs no input code, no quit handling, no saves it can't lose, and gets no
  sound, no mini-dash and no suspend;
- grants only the `net` permission (if the manifest asks for it).

## Build

```sh
python ../../tools/pin.py build clock && python ../../tools/pin.py package clock
```

## PC harness

`common/host/` runs a screensaver on a PC with the SDK's pgl front-end
over a small software back-end, and writes chosen frames as PPM:

```sh
sh common/host/build_host.sh clock /tmp/clock.exe
SS_FRAMES="0,60,3600" SS_OUT=/tmp SS_ARGS="tz=Europe/London" /tmp/clock.exe
# Includes real production libpinhttp + mbedTLS, certificate verification on:
python common/host/build_host.py artshow
SS_REALTIME=1 SS_FRAMES="600" SS_ARGS="store=https://store.example" common/host/build/linux/artshow/saver
# Windows executable: common/host/build/win32/artshow/saver.exe
# Local HTTP/HTTPS fixture, certificate rejection, bounded catalog, cache/offline,
# clock/pipes renders at 0, 1 and 60 seconds (no console required):
python common/host/test_network.py
```

`common/host/test_ss.c` tests the time-zone table and civil time:
`clang -DSS_NO_GL -Icommon common/host/test_ss.c common/ss.c`.
Store art (`media/`) is made from harness frames by `common/make_art.py`.

Fonts: Plus Jakarta Sans (OFL 1.1, `games/fonts/OFL.txt`), baked by
`games/tools/make_font.py` into `src/font_atlas.h`.

## rc14 rebuild

Version 2 packages require SDK 1.0.0-rc14 (ABI remains 1.0). Clock and Pipes
retain their existing rendering and need no audio permissions. Game Art now
uses public `pin_http` requests: verified HTTPS, no HTTPS-to-HTTP downgrade,
64 KiB maximum body copying per frame, bounded catalog/detail/image buffers,
and explicit request cleanup. Existing on-card offline art remains compatible.
The host harness uses the canonical ABI, OS entropy and real network sockets;
`SS_TEST_CA` trusts a supplied test CA only in that host process. Production
builds use libpinhttp's normal system/bundled roots and never bypass verification.

Host tests may run on Linux with `CC=gcc`; `SS_CFLAGS` accepts sanitizer flags.
The TLS fixture certificates are TEST-ONLY files under `tests/host/https/certs`.
No extra artwork or fonts were added. Host rendering does not validate actual
V3D display timing, kernel input teardown or physical card/network behavior.
