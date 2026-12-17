# Remote tools (pinctl)

**PS101 handheld** supports `hello`, `status`, `perf`, `shot`, digital
`pad` buttons and `release` over Wi-Fi. Use the
[PS101 USB pairing helper](../../kernel/ps101/handheld/WIFI.md) once per
boot and pass `--host <address>` to pinctl. The general pairing, mDNS,
file transfer, logs and deployment features below require other profiles.

Deploy to and debug a Pinstant console over the LAN, from a PC: pair once,
then take screenshots, read the kernel log live, press keys, copy files,
install packages, launch games, and deploy a new kernel with a safe
one-shot boot. No keyboard, KVM or SD-card swapping needed.

- **Console side:** a small HTTP + JSON service in the kernel on TCP **7800**
  (`src/net/remote.c` in the console tree, GPL-2.0). It runs inside the
  network's per-frame time slice, so it does not cost frames while idle.
- **PC side:** `tools/pinctl/pinctl.py` (MIT, Python 3.8+, standard library
  only). `tools\pinctl.cmd` on Windows.

## Turning it on: developer mode

The service is **developer mode**: off by default, and while it is off the
whole remote API is closed (pinctl, pairing, the `/view` viewer, input,
deploy, logs). The store's "Install on" / "Play on" keep working (they go
through the store). Developer mode also makes the console's store list
dev-channel builds (docs/publishing.md "Channels").

- **Settings > System > Developer mode** (with a confirmation), or the
  "Turn developer mode on" button on the recovery screen. Paired PCs keep
  their tokens while it is off.
- `system/remote.json` with `"enabled": true` (`mkbootdrive --remote on`
  writes that; a core image from `mkbootdrive core-zip` has no remote.json,
  so a new console is off).
- **Consoles that were already paired** (a remote.json without
  `"version": 2` and with tokens) switch to developer mode **on** when the
  developer-mode kernel first reads it, so nobody loses pinctl; the file is
  then rewritten as version 2 and decides from then on.
- **Recovery override:** an empty file `system/devmode` on the system drive
  (the USB key) forces developer mode on at every boot, whatever the
  setting; Settings shows it as forced (`PIN_REMOTE_FORCED`) and can't turn
  it off. Delete the file to go back to the setting.
- Developer kernels built with `REMOTE_FORCE=1 ./build.sh` have it on
  without a system drive (tokens then live in RAM until the next reboot).
- `GET /v1/status` reports `"remote": {"enabled", "devmode", "devmode_forced", ...}`.

```json
{ "version": 2, "enabled": true, "port": 7800, "lan_only": true,
  "tokens": [ { "id": "3fa2c1d0", "name": "dev-pc",
                "sha256": "<hex sha256 of the 32-byte token>",
                "created": "2026-12-05T15:00:00Z" } ] }
```

## Security

- **LAN only:** connections from anything but 10/8, 172.16/12, 192.168/16
  and 169.254/16 are reset at accept.
- **Pairing:** `pinctl pair` asks the console for a code. The console shows a
  6-digit code on screen (debug overlay, pinned line) for 5 minutes. Five
  wrong codes cancel it. The right code returns a random 256-bit token. The
  console stores only its SHA-256.
- **Bearer tokens:** every request except `/v1/hello` and pairing needs
  `Authorization: Bearer <64 hex>`. Without it you get 401. Tokens are
  revocable (`pinctl tokens`, `pinctl revoke <id>`, or Settings). There is
  no TLS. Use it on a network you trust.

## pinctl

```sh
pinctl pair                          # type the code the console shows
pinctl status                        # build, ABI, fps, temp, clocks, IP, card
pinctl perf -w                       # fps / worst frame / temp once a second
pinctl perf --json                   # complete performance response
pinctl perf --json -w                # one JSON object per line for sampling
pinctl logs            # new log lines;  --all = whole ring (256 KB);  -f = follow
pinctl shot out.png [--scale 2]      # screenshot: every plane composited, as the HDMI shows it
pinctl shot --list | shot --plane 1 out.png   # the planes on screen / one plane's buffer
pinctl key home | key f3 | key enter --hold 200 | key c --mods ctrl
pinctl pad a | pad start | pad guide # mapped to the keys every screen takes (also lb rb lt rt)
pinctl lock [--wait 10] | unlock | lock --status   # the hardware lock (see below)
pinctl udpburst --count 400 --mode frame         # UDP burst-loss measurement
pinctl deploy-os build/kernel8.img --wait     # os/next + tryboot, falls back if it fails
pinctl deploy-os build/kernel8.img --direct   # os/current + normal reboot (no fallback)
pinctl deploy-shell dist/org.pinstant.dashboard-1.tar.zst  # system/shells, installed by a restart, on trial
pinctl deploy-app dist/com.example.game-3.tar.zst         # games/apps/engines: card inbox + install
pinctl launch com.idsoftware.quake  # direct dashboard launch, debug endpoint
pinctl launch com.idsoftware.quake --defer # explicit old launch queue
pinctl ui dashboard.settings.storage
pinctl ui overlay.devices
pinctl ui dashboard.details com.idsoftware.quake
pinctl ui --list                    # offline canonical target list
pinctl ls sys:/os        pinctl ls card:/pinstant/games
pinctl get sys:/system/update.log     pinctl put local.json sys:/system/config/x.json
pinctl rm card:/pinstant/inbox/old.tar.zst
pinctl reboot [--tryboot] [--wait] [--no-save]
pinctl --rate 256 put big.bin sys:/x.bin    # pace uploads (old kernels only)
```

`reboot` and `deploy-os` save first, as the mini-dash's Restart does: a game
that is open or held in memory is written to the card before the reset (on
kernels with live run). Nobody is asked at the console; a game that cannot be
saved puts the restart off, and the log says so. `--no-save` resets at once,
for a console that is wedged.

The console is found by mDNS as `pinstant.local`, on Ethernet or Wi-Fi
(it answers on the interface the query came in on). Don't hard-code its IP:
on Wi-Fi it can change at every reboot. If mDNS finds nothing (multicast
blocked), pinctl tries the OS resolver, then the address the console last
answered on; `--host <ip>` or `PINCTL_HOST` overrides all of that.

Tokens are saved per console in `%APPDATA%\pinstant\pinctl.json` (Windows)
or `~/.config/pinstant/pinctl.json`, keyed by the console id that
`/v1/hello` reports (its Ethernet MAC), so a new IP needs no new pairing.
`deploy-os --wait` and `reboot --wait` look the console up again by name if it
comes back on another IP (with `--host`, after 20 s without an answer), and
accept it only if the id matches.

## Crashes and hangs: pinctl crashes

```sh
pinctl crashes                         # last crash + every app hang, addresses named
pinctl crashes --since 3d              # only hangs from the last 3 days (also 12h, 2026-12-06, unix s)
pinctl crashes --kernel-elf build/kernel8.elf --app-elf org.example.game=build/game.elf
pinctl crashes --save logs/            # keep a copy;  --dir logs/ reads such a copy offline
pinctl crashes --clear                 # afterwards delete the logs (skipped if the kernel refuses)
```

It reads `sys:/system/logs/`: `last-crash.log` (the log of the last boot that
ended in a CPU exception or a hang reset), `previous.log` (the boot before this
one), `app-hang.log` (detail of the last app the watcher closed) and
`app-hangs.log` (one line per closed app). It prints:

- **the last crash:** when (only known if it was the boot before this one),
  the kernel build, the program in front (a guess from the loader lines), the
  exception vector, the ESR decoded (exception class in words, fault status),
  ELR and FAR named, the last `--lines` (30) log lines before it, and any
  V3D / GPU error lines;
- **app hangs grouped by app:** count, versions, last time and outcome, and
  the functions the watcher caught the app in (an app that stops
  heartbeating while running user code is usually spinning there);
- **the last hang's** pc and lr from `app-hang.log`.

Kernel addresses are named against a `kernel8.elf` whose banner matches the
log's first line (`pinstant Dec 12 2026 00:35:32`): pinctl searches the
current folder and the folder above the SDK checkout (or `--kernel-search DIR`,
`PINCTL_KERNEL_SEARCH`) for one, or takes `--kernel-elf`. App addresses are
relative to the app's loader slot (game 0x80000000, shell 0xC0000000,
screensaver / modal 0xEC000000, microapp 0xFA000000, background 0x14000000 /
0x16000000) and named against its `game.elf`, fetched from the console
(cached in `~/.cache/pinstant/pinctl-elf`) unless `--app-elf ID=PATH` gives a
local build; if the installed version is newer than the one that hung, pinctl
says so. Naming uses `llvm-symbolizer` / `llvm-addr2line` (LLVM's bin folder,
or `LLVM_BIN`), else the nearest symbol from `llvm-nm` / `nm`.

## Kernel deploys and tryboot

`deploy-os` uploads the image to `sys:/os/next/kernel8.img` (written as
`.tmp`, then renamed; the reply carries the SHA-256, which pinctl checks).
It then reboots with the firmware's **tryboot** flag (mailbox tag
`0x00038064`, value 1). The firmware boots `tryboot.txt` → `os/next` once.
If that kernel hangs, the boot watchdog resets the Pi and the firmware boots
`os/current` again. Promoting `os/next` to `os/current` once it has booted
healthy is the system drive's job (PLATFORM_PLAN §3a).

`--direct` writes `os/current` and does a plain reboot. Use it only for a
kernel you trust: a bad one needs the USB key re-made.

## Hardware lock

One agent or person at a time drives the console (deploys, reboots, input,
measurements). Take the lock first, release it when done:

```sh
pinctl lock --owner B            # or set PINCTL_OWNER=B; --wait 10 keeps trying for 10 min (--wait alone: 60 min; it prints who holds it while queued)
pinctl deploy-os build/kernel8.img --wait
pinctl unlock --owner B
pinctl lock --status             # who holds it, for how long
```

The lock is a directory created atomically, with an `owner` file:
`<owner> <unix time> <machine>`. Where it is, in order:

1. `PINCTL_LOCK_DIR`;
2. `lock_dir` in the user's pinctl config file, `~/.config/pinctl/config.json`
   (`%APPDATA%\pinctl\config.json` on Windows), for example
   `{"lock_dir": "\\\\server\\share\\pinstant-hwlock"}`;
3. a folder of this user on this machine (`%LOCALAPPDATA%\pinctl\hwlock`, or
   `~/.local/state/pinctl/hwlock`).

Everyone who shares a console has to name the same directory, on a share they
all reach: with the per-user default (3) the lock only keeps one user's own
sessions apart. Set it once per machine in the config file. Hold it at most 15 minutes.
A lock older than 25 minutes is stale: `pinctl lock` takes it over and says so.
`unlock` only releases your own lock; `--force` breaks someone else's.

This share lock is the only hardware lock. The old KVM rig and its
`hw.lock` are gone; `PINCTL_KVM_LOCK=1` with `PINCTL_KVM_HOST=user@host`
still takes that one too, for history only.

## Deploy workflow

Deploys go through pinctl. There is no KVM or netboot any more: the console
runs on Wi-Fi; a kernel that does not come up healthy falls back by itself
(tryboot), and recovery beyond that needs someone at the Pi.

```sh
./build.sh                                        # console tree: build/kernel8.img
pinctl deploy-os build/kernel8.img --wait         # os/next, tryboot, waits until it answers
pinctl status                                     # kernel.build = your build time? fps sane?
pinctl logs --all | tail -50                      # boot log: errors?
pinctl shot check.png                             # what the screen shows

pin package apps/dashboard                        # SDK tree: a shell package
pinctl deploy-shell dist/org.pinstant.dashboard-1.tar.zst   # restarts; prints the install and start lines
pin package apps/mygame                           # a game / app / engine package
pinctl deploy-app dist/com.example.mygame-1.tar.zst
pinctl logs -f                                    # watch the install
```

After a tryboot, the boot flow promotes `os/next` to `os/current` once the
new kernel is healthy. If it isn't, the next reset boots the old one.
`pinctl ls sys:/os/current` shows which kernel is installed.

**`--rate KB/s`**: upload pacing. Kernels built before 2026-12-05 17:00
(remote.c before the `rxq.h` fix) stall when more than 64 KB of an upload is
waiting. On such a console, `pinctl --rate 256 deploy-os new.img` (about
0.26 MB/s) still gets a fixed kernel on. Current kernels take full speed
(about 1.3 MB/s to the USB key), so leave `--rate` off.

`fps` / `frame_us_max` in `status` and `perf` count frames as they reach the
screen, whoever draws them (the dashboard, a shell package or a game). 0 fps
means nothing has been shown for 2 s.

## HTTP API (v1)

All JSON replies carry `"ok": true|false`. Errors are `{"ok":false,"error":"…"}`
with a matching HTTP status. Bodies use `Content-Length`. No chunked encoding.
Keep-alive is supported. At most 4 connections at once.

| Method | Path | Body / query | Reply |
|---|---|---|---|
| GET | `/v1/hello` | (no auth) | service, api version, pairing in progress |
| POST | `/v1/pair/start` | (no auth) | shows the code on the console |
| POST | `/v1/pair` | `{"code","name"}` (no auth) | `{"token","id","persisted"}` |
| GET | `/v1/status` | | kernel build, ABI, uptime, utc, fps, temp, clocks, net, card |
| POST | `/v1/view/code` | `{}` | `{"ok","code","expires_s","path"}`: a one-time code (2 min) for the browser viewer at `http://<host>:7800/view`; `pinctl view` prints it |
| GET | `/v1/perf` | | fps, `frame_us_max`, temp, net counters, optional GPU diagnostics |
| GET | `/v1/logs` | `?since=<cursor>` | text; headers `X-Log-Cursor` (start), `X-Log-Next` |
| GET | `/v1/logs/stream` | WebSocket, `?since=` | text frames as lines are logged |
| GET | `/v1/screenshot` | `?scale=1\|2\|4` | binary PPM (P6), the main display plane |
| POST | `/v1/input/key` | `{"key","action":"tap\|down\|up","mods":[…],"hold_ms"}` | |
| POST | `/v1/input/pad` | `{"button","action","hold_ms"}` | |
| POST | `/v1/input/release` | | releases every injected key |
| POST | `/v1/reboot` | `{"tryboot":bool}` | reboots ~0.3 s after replying |
| GET | `/v1/fs/list` | `?path=sys:/…\|card:/…` | `{"entries":[{"name","dir","size"}]}` |
| GET | `/v1/fs/file` | `?path=` | file bytes |
| PUT | `/v1/fs/file` | `?path=`, raw body | `{"size","sha256"}` (atomic write) |
| DELETE | `/v1/fs/file` | `?path=` | |
| POST | `/v1/fs/mkdir` | `?path=` | |
| POST | `/v1/os/deploy` | `?target=next\|current`, raw image | `{"size","sha256"}` |
| POST | `/v1/shell/deploy` | `?name=x.tar.zst`, raw package | written to the card inbox, then installed |
| POST | `/v1/debug/navigate` | `{"target","id"?}` | `{"ok":true,"accepted":true,"serial":N}`: dashboard mailbox or immediate overlay (`serial:0`) |
| POST | `/v1/app/launch` | `{"id"}` | runs after the reply; while a program runs, after it exits |
| GET | `/v1/tokens` | | `{"tokens":[{"id","name","created"}]}` |
| DELETE | `/v1/tokens/<id>` | | revokes |

Paths: `sys:` is the USB system drive (PINSTANTSYS), `card:` the SD game
card. `..` is refused. If a volume is missing you get 503. A kernel built
without storage (`USE_STORAGE=0`) answers 503 to every `/v1/fs`, `/v1/os`
and `/v1/app` call.

Key names: `enter esc tab space backspace home end insert delete pageup
pagedown up down left right a…z 0…9 f1…f12`, or a raw HID usage `0x4a`.
F3 toggles the debug overlay. Home goes back to the dashboard.

## Direct debug navigation

`pinctl launch ID` sends `POST /v1/debug/navigate` with
`{"target":"app","id":"ID"}`. The dashboard dispatches the requested app
without waiting for the dashboard to exit. `pinctl launch ID --defer` explicitly
uses the older `/v1/app/launch` queue. There is no automatic fallback on older
kernels: unsupported debug navigation reports an error.

`pinctl ui TARGET [ID]` accepts these canonical targets:

- `dashboard.home`, `dashboard.games`, `dashboard.emulated`, `dashboard.apps`,
  `dashboard.store`, `dashboard.settings`;
- `dashboard.settings.storage`, `.account`, `.stores`, `.network`, `.engines`,
  `.system`, `.theme`, `.screensaver` (each uses the full `dashboard.settings.` prefix);
- `dashboard.details ID` for the page of something installed (a game's page; an
  engine, app, screen saver or store bridge has its own page from the dashboard
  after v29, where older ones opened the Storage action dialog), or `app ID` for
  direct launch;
- `overlay.home`, `overlay.game`, `overlay.apps`, `overlay.status`,
  `overlay.devices`, `overlay.settings` (OS settings: the performance overlay;
  needs a kernel with the Settings tab), `overlay.wifi`, `overlay.close`.

`pinctl ui --list` lists the full names locally, without finding a console,
reading a token or making requests. Targets are exact; no shorthand aliases.
Only `app` and `dashboard.details` take an ID. IDs contain1..64 ASCII letters,
digits, underscore, hyphen or dot; `.` and `..` are refused.

A valid response acknowledges acceptance: the printed serial identifies queued
shell work; immediate overlay work returns0. Acceptance does not prove app
startup or navigation completion. Existing authentication and developer-mode
server checks still apply. HTTP401/403 and busy errors remain visible. HTTP404,
405 and501 explicitly report unsupported navigation; no legacy launch is sent.
Python and native `pin ctl`/`pinctl` use the same contract; `PIN_PY=1` remains the
explicit reference fallback.

## For AI agents

- **Take the hardware lock first** (`pinctl lock --owner <you> --wait 10`),
  hold it at most 15 minutes, and `pinctl unlock --owner <you>` when done,
  also when you stop early. See [Hardware lock](#hardware-lock).
- **This is the deploy path.** Build, then `pinctl deploy-os build/kernel8.img --wait`.
  There is no KVM or netboot: pinctl is the only way to the console.
  See [Deploy workflow](#deploy-workflow).
- Check with `pinctl status` (the `kernel.build` timestamp must be your build)
  and `pinctl shot` (look at the PNG). Then read `pinctl logs --all` for errors.
- Always use tryboot (the default) for kernels you have not seen boot. Use
  `--direct` only to repeat a kernel that has already booted fine.
- Games and apps: `pin package`, then `pinctl deploy-app dist/<pkg>.tar.zst`,
  then `pinctl launch <id>`. Watch `pinctl logs -f` during install and launch.
- Dashboards (`"type": "shell"`): `pinctl deploy-shell`. It stages the
  package as a pending update in `sys:/system/tmp/update/`, restarts, and the
  boot installs it into `system/shells/<id>/<version>/` like a store update
  (every file checked; from OS 7.1.1 a folder of the same version is
  replaced atomically). The new version runs on trial: one that does not
  start is parked and the previous one runs. It refuses when an update is
  already waiting, and each command refuses the other's package type.
- Drive the UI with `pinctl key` / `pinctl pad`, then `pinctl shot` to see
  the result. `key home` returns to the dashboard from anything.
- Never pair from a script without a human reading the code off the screen.
  Reuse the saved token. Do not print or commit the token
  (`pinctl.json` holds it).
- If `pinctl` cannot find the console: `pinctl --host <ip> hello`. If that fails
  too, remote tools are off (`system/remote.json`) or the console is not on
  the network. Report it; do not try other ports.
