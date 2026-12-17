#!/usr/bin/env python3
"""pinctl - control and debug a Pinstant console over the LAN (remote tools).

  pinctl pair [ip[:port]] [--name N] pair this PC (type the code the console shows)
  pinctl --host IP pc status         PC64 build, trial and connection
  pinctl --host IP pc deploy KIT.zip [--trial]  PC64 network update
  pinctl --host IP pc confirm|revert            complete or discard a PC trial
  pinctl status                      versions, fps, temperature, memory, network
  pinctl perf                        frame rate / frame time / network counters
  pinctl logs [-f] [--all]           kernel log (-f follows it live)
  pinctl crashes [--since 3d] [--clear] [--kernel-elf K] [--app-elf ID=ELF]
                                     last crash (ESR decoded, ELR named) and app hangs by app
  pinctl shot out.png [--scale 2]    screenshot (PNG, or .ppm)
  pinctl key <key> [--down|--up] [--mods ctrl,shift] [--hold MS]
                                     key press: enter, esc, home, f3, a..z, up, 0x4a ...
  pinctl pad <button>                a b x y start back guide up down left right
  pinctl deploy-os kernel8.img [--direct] [--no-reboot]
  pinctl deploy-os --image boot.img|kernel8.img [--firmware DIR]
                                     boot.img A/B (kernel built with USE_BOOTIMG=1): to tryboot.img + tryboot
                                     to os/next + tryboot (--direct: os/current + reboot)
  pinctl deploy-shell pkg.tar.zst    a dashboard into system/shells (installed at a restart, on trial)
  pinctl deploy-app pkg.tar.zst      a game / app / engine to the card inbox and install
  pinctl launch <id> [--defer]       direct dashboard launch (or explicit legacy queue)
  pinctl ui TARGET [ID] | ui --list  navigate dashboard/settings/Home overlay
  pinctl ls <sys:/path|card:/path>   list a directory
  pinctl get <remote> [local|-]      download a file (- = stdout)
  pinctl put <local> <remote>        upload a file (atomic: .tmp then rename)
  pinctl rm <remote>                 delete a file
  pinctl reboot [--tryboot]          reboot (tryboot: boot os/next once)
  pinctl tokens | revoke <id>        list / revoke paired PCs
  pinctl view                        a one-time code for the remote viewer (browser, /view)
  pinctl status [--brief]            JSON, plus (stderr) who is using it: the program on screen,
                                     what's behind it, seconds since a real keyboard / pad / mouse
  pinctl hello                       is the service there? (no pairing needed)

The console is found as pinstant.local (mDNS) unless --host (or PINCTL_HOST)
says otherwise. Tokens live in ~/.config/pinstant/pinctl.json (Windows:
%APPDATA%\\pinstant\\pinctl.json), one per host. Protocol:
docs/remote-tools.md. Python 3.8+, standard library only.

SPDX-License-Identifier: MIT
Copyright (c) 2026 The Pinstant SDK authors
"""
import argparse
import base64
import http.client
import json
import math
import os
import socket
import struct
import subprocess
import sys
import tempfile
import time
import zlib

PORT = 7800
DEFAULT_HOST = 'pinstant.local'


# ------------------------------------------------------------------ config --
def cfg_path():
    if os.name == 'nt' and os.environ.get('APPDATA'):
        return os.path.join(os.environ['APPDATA'], 'pinstant', 'pinctl.json')
    base = os.environ.get('XDG_CONFIG_HOME') or os.path.join(os.path.expanduser('~'), '.config')
    return os.path.join(base, 'pinstant', 'pinctl.json')


def cfg_load():
    try:
        with open(cfg_path(), encoding='utf-8') as f:
            return json.load(f)
    except (OSError, ValueError):
        return {'hosts': {}}


def cfg_save(c):
    p = cfg_path()
    os.makedirs(os.path.dirname(p), exist_ok=True)
    tmp = p + '.tmp'
    with open(tmp, 'w', encoding='utf-8') as f:
        json.dump(c, f, indent=2)
    if os.name != 'nt':
        os.chmod(tmp, 0o600)
    os.replace(tmp, p)


# ------------------------------------------------------------------- mDNS ---
def _local_ipv4():
    """This PC's IPv4 addresses, the default-route one first."""
    ips = []
    for probe in ('192.168.1.1', '8.8.8.8'):
        try:
            u = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
            u.connect((probe, 9))
            ips.append(u.getsockname()[0])
            u.close()
        except OSError:
            pass
    try:
        ips += [ai[4][0] for ai in socket.getaddrinfo(socket.gethostname(), None, socket.AF_INET)]
    except OSError:
        pass
    out = []
    for ip in ips:
        if ip not in out and not ip.startswith('127.'):
            out.append(ip)
    return out


def mdns_resolve(name, timeout=2.0):
    """One-shot mDNS A query, sent out of every local interface.

    Multicast left alone goes out of whichever adapter the OS picks (often a
    WSL / Hyper-V one), so each interface gets its own socket with
    IP_MULTICAST_IF set and the group joined there. QM queries: the console
    answers to the group, which host firewalls let in (a unicast reply to a
    multicast query is often dropped)."""
    import select
    q = struct.pack('>HHHHHH', 0, 0, 1, 0, 0, 0)
    for label in name.rstrip('.').split('.'):
        q += bytes([len(label)]) + label.encode()
    q += b'\0' + struct.pack('>HH', 1, 0x0001)
    socks = []
    for ip in _local_ipv4() or ['0.0.0.0']:
        try:
            s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM, socket.IPPROTO_UDP)
            s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
            s.bind((ip, 0))
            s.setsockopt(socket.IPPROTO_IP, socket.IP_MULTICAST_TTL, 255)
            s.setsockopt(socket.IPPROTO_IP, socket.IP_MULTICAST_IF, socket.inet_aton(ip))
            try:
                s.setsockopt(socket.IPPROTO_IP, socket.IP_ADD_MEMBERSHIP,
                             socket.inet_aton('224.0.0.251') + socket.inet_aton(ip))
            except OSError:
                pass
            socks.append(s)
        except OSError:
            pass
    try:
        end, nxt = time.time() + timeout, 0
        while time.time() < end:
            if time.time() >= nxt:
                for s in socks:
                    try:
                        s.sendto(q, ('224.0.0.251', 5353))
                    except OSError:
                        pass
                nxt = time.time() + 0.5
            r, _, _ = select.select(socks, [], [], 0.1)
            for s in r:
                try:
                    data, _ = s.recvfrom(1500)
                except OSError:
                    continue
                ip = _parse_a(data, name)
                if ip:
                    return ip
    finally:
        for s in socks:
            s.close()
    return None


def _read_name(d, off):
    labels, jumped, end = [], False, off
    for _ in range(64):
        n = d[off]
        if n == 0:
            off += 1
            break
        if n & 0xC0 == 0xC0:
            if not jumped:
                end = off + 2
            off = ((n & 0x3F) << 8) | d[off + 1]
            jumped = True
            continue
        labels.append(d[off + 1:off + 1 + n].decode(errors='replace'))
        off += 1 + n
    return '.'.join(labels), (end if jumped else off)


def _parse_a(d, want):
    try:
        if len(d) < 12 or not d[2] & 0x80:
            return None
        qd, an = struct.unpack('>HH', d[4:8])
        off = 12
        for _ in range(qd):
            _, off = _read_name(d, off)
            off += 4
        for _ in range(an):
            nm, off = _read_name(d, off)
            typ, _, _, rdlen = struct.unpack('>HHIH', d[off:off + 10])
            off += 10
            if typ == 1 and rdlen == 4 and nm.lower() == want.lower().rstrip('.'):
                return socket.inet_ntoa(d[off:off + 4])
            off += rdlen
    except (IndexError, struct.error):
        pass
    return None


# ------------------------------------------------------------------ client --
class Console:
    def __init__(self, host, token=None, timeout=30):
        self.host, self.token, self.timeout = host, token, timeout

    def conn(self, timeout=None):
        return http.client.HTTPConnection(self.host, PORT, timeout=timeout or self.timeout)

    def request(self, method, path, body=None, ctype=None, headers=None, stream=False, timeout=None):
        h = dict(headers or {})
        if self.token:
            h['Authorization'] = 'Bearer ' + self.token
        if body is not None and not hasattr(body, 'read'):
            if not isinstance(body, (bytes, bytearray)):
                body = json.dumps(body).encode()
                ctype = ctype or 'application/json'
            h['Content-Length'] = str(len(body))
        if ctype:
            h['Content-Type'] = ctype
        c = self.conn(timeout)
        c.request(method, path, body=body, headers=h)
        r = c.getresponse()
        if stream:
            return r
        data = r.read()
        c.close()
        if r.status >= 400:
            try:
                msg = json.loads(data).get('error', '')
            except ValueError:
                msg = data[:200].decode(errors='replace')
            raise SystemExit(f'pinctl: {method} {path}: HTTP {r.status} {msg}')
        return r, data

    def json(self, method, path, body=None, **kw):
        _, data = self.request(method, path, body, **kw)
        return json.loads(data or b'{}')


def q(s):
    from urllib.parse import quote
    return quote(s, safe='/:')


def hello(host, timeout=3.0):
    """/v1/hello of host (no token needed), or None if it doesn't answer."""
    try:
        c = http.client.HTTPConnection(host, PORT, timeout=timeout)
        c.request('GET', '/v1/hello')
        r = c.getresponse()
        d = r.read()
        c.close()
        h = json.loads(d) if r.status == 200 else None
        return h if h and h.get('service') == 'pinstant-remote' else None
    except (OSError, ValueError, http.client.HTTPException):
        return None


def find_host(a):
    """The console's address: --host / $PINCTL_HOST, else mDNS (pinstant.local,
    on whichever interface - Ethernet or Wi-Fi - the console is on), else the
    OS resolver, else the address it last answered on."""
    h = a.host or os.environ.get('PINCTL_HOST')
    if h:
        return h.rsplit(':', 1)[0] if h.count(':') == 1 else h
    ip = mdns_resolve(DEFAULT_HOST)
    if ip:
        return ip
    try:
        return socket.gethostbyname(DEFAULT_HOST)     # OS resolver (Bonjour / Avahi)
    except OSError:
        pass
    cfg = cfg_load()
    for last in [cfg.get('default', {}).get('host')] + [v.get('last_ip') for v in cfg.get('consoles', {}).values()]:
        if last and hello(last, 2):
            print(f'pinctl: mDNS found nothing; using {last}, where the console answered last time', file=sys.stderr)
            return last
    raise SystemExit('pinctl: console not found as pinstant.local; use --host <ip> '
                     '(remote tools must be on: Settings > System > Remote tools)')


def console(a, need_token=True):
    explicit = bool(a.host or os.environ.get('PINCTL_HOST'))
    host = find_host(a)
    tok = a.token or os.environ.get('PINCTL_TOKEN')
    cid = None
    if not tok:
        # Tokens are kept per console id (its MAC, from /v1/hello) so a console
        # that came back on another IP is still recognised; then per IP (older
        # kernels and configs), then the last paired console.
        cfg = cfg_load()
        h = hello(host)
        cid = h.get('console') if h else None
        ent = cfg.get('consoles', {}).get(cid) if cid else None
        if ent:
            tok = ent.get('token')
            if ent.get('last_ip') != host:
                ent['last_ip'] = host
                cfg_save(cfg)
        else:
            tok = cfg.get('hosts', {}).get(host, {}).get('token') or cfg.get('default', {}).get('token')
    if need_token and not tok:
        raise SystemExit(f'pinctl: not paired with {host}: run "pinctl pair" first')
    c = Console(host, tok, a.timeout)
    c.rate = a.rate
    c.explicit, c.cid = explicit, cid
    return c


def relocate(c):
    """After a reboot the console may be on another IP (Wi-Fi DHCP): look it up
    again by name and accept it only if it is the same console (same id)."""
    ip = mdns_resolve(DEFAULT_HOST, 1.0)
    if not ip or ip == c.host:
        return False
    h = hello(ip, 2)
    if not h or (getattr(c, 'cid', None) and h.get('console') != c.cid):
        return False
    print(f'console moved: {c.host} -> {ip}')
    c.host = ip
    cfg = cfg_load()
    if c.cid and c.cid in cfg.get('consoles', {}):
        cfg['consoles'][c.cid]['last_ip'] = ip
        cfg_save(cfg)
    return True


# -------------------------------------------------------- hardware lock ---
# One agent / person at a time on the console hardware (deploys, reboots,
# input, measurements). An atomic mkdir of a directory, with an owner file
# "<owner> <unix time> <machine>". Hold it at most 15 minutes; a lock older
# than 25 minutes is stale and may be taken over.
# Where the directory is, in order: PINCTL_LOCK_DIR; "lock_dir" in the user's
# config file (~/.config/pinctl/config.json, or %APPDATA%\pinctl\config.json);
# a folder of this user on this machine. Everyone who shares a console must
# name the same directory (on a share they all reach), or they do not see
# each other's lock.
def pinctl_config_path():
    if os.name == 'nt' and os.environ.get('APPDATA'):
        return os.path.join(os.environ['APPDATA'], 'pinctl', 'config.json')
    return os.path.join(os.environ.get('XDG_CONFIG_HOME') or os.path.join(os.path.expanduser('~'), '.config'),
                        'pinctl', 'config.json')


def pinctl_config():
    try:
        with open(pinctl_config_path(), encoding='utf-8') as f:
            cfg = json.load(f)
        return cfg if isinstance(cfg, dict) else {}
    except (OSError, ValueError):
        return {}


def _lock_dir():
    d = os.environ.get('PINCTL_LOCK_DIR') or pinctl_config().get('lock_dir')
    if isinstance(d, str) and d:
        return d
    if os.name == 'nt' and os.environ.get('LOCALAPPDATA'):
        return os.path.join(os.environ['LOCALAPPDATA'], 'pinctl', 'hwlock')
    return os.path.join(os.environ.get('XDG_STATE_HOME') or os.path.join(os.path.expanduser('~'), '.local', 'state'),
                        'pinctl', 'hwlock')


LOCK_DIR = _lock_dir()
LOCK_HOLD_S, LOCK_STALE_S = 15 * 60, 25 * 60
# Change-over: also take the old lock on the KVM (PicoKVM) while it existed.
# The KVM is gone (2026-12-05): off unless PINCTL_KVM_LOCK=1 and
# PINCTL_KVM_HOST (user@host) are set.
KVM_HOST = os.environ.get('PINCTL_KVM_HOST', '')
KVM_LOCK = os.environ.get('PINCTL_KVM_LOCK', '0') == '1' and bool(KVM_HOST)
KVM_SSH = ['ssh', '-i', os.path.expanduser('~/.ssh/id_picokvm'), '-o', 'BatchMode=yes',
           '-o', 'ConnectTimeout=4', KVM_HOST]
KVM_LOCK_DIR = '/userdata/netboot/hw.lock'


def lock_owner_default():
    return os.environ.get('PINCTL_OWNER') or f'{os.environ.get("USERNAME") or os.environ.get("USER") or "user"}'


def lock_read():
    """(owner, since, machine) of the share lock, or None if free."""
    if not os.path.isdir(LOCK_DIR):
        return None
    try:
        with open(os.path.join(LOCK_DIR, 'owner'), encoding='utf-8') as f:
            line = f.read().strip()
        # "<owner>\t<unix time>\t<machine>"; the owner may contain spaces.
        # Older files: "<owner> <unix time> <machine>" (split from the right).
        parts = line.split('\t') if '\t' in line else line.rsplit(None, 2)
        return parts[0], int(parts[1]), parts[2] if len(parts) > 2 else ''
    except (OSError, ValueError, IndexError):
        try:                                    # owner file not written yet / unreadable
            return '?', int(os.stat(LOCK_DIR).st_mtime), ''
        except OSError:
            return None


def _kvm(cmd):
    import subprocess
    try:
        r = subprocess.run(KVM_SSH + [cmd], capture_output=True, text=True, timeout=12)
        return r.returncode, r.stdout.strip()
    except (OSError, subprocess.SubprocessError) as e:
        return -1, str(e)


def kvm_lock_take(owner):
    """True if taken (or the KVM is unreachable: it is going away), False if held."""
    rc, out = _kvm(f'mkdir {KVM_LOCK_DIR} 2>/dev/null && echo "{owner} $(date +%s)" > {KVM_LOCK_DIR}/owner '
                   f'&& echo GOT || (echo HELD; cat {KVM_LOCK_DIR}/owner)')
    if rc != 0 or not out:
        print(f'pinctl: KVM lock not reachable ({out[:60] or rc}); share lock only', file=sys.stderr)
        return True
    if out.startswith('GOT'):
        return True
    print(f'pinctl: the KVM lock is held: {out.splitlines()[-1]}', file=sys.stderr)
    return False


def kvm_lock_release(owner):
    _kvm(f'grep -q "^{owner} " {KVM_LOCK_DIR}/owner 2>/dev/null && rm -rf {KVM_LOCK_DIR}')


def _age(since):
    s = int(time.time()) - since
    return f'{s // 60} min {s % 60} s'


def lock_try(owner):
    """Take the share lock (and the KVM lock during the change-over).
    Returns None on success, else the holder tuple."""
    machine = socket.gethostname()
    cur = lock_read()
    if cur and cur[0] == owner:                   # already ours: refresh nothing, keep the time
        return None
    if cur and int(time.time()) - cur[1] >= LOCK_STALE_S:
        print(f'pinctl: lock of {cur[0]} is stale ({_age(cur[1])}); taking it over', file=sys.stderr)
        import shutil
        shutil.rmtree(LOCK_DIR, ignore_errors=True)
    try:
        os.makedirs(os.path.dirname(os.path.abspath(LOCK_DIR)), exist_ok=True)
    except OSError:
        pass                                       # e.g. the root of a share: it is there already
    try:
        os.mkdir(LOCK_DIR)                         # atomic, on a share too
    except FileExistsError:
        return lock_read() or ('?', int(time.time()), '')
    with open(os.path.join(LOCK_DIR, 'owner'), 'w', encoding='utf-8') as f:
        f.write(f'{owner}\t{int(time.time())}\t{machine}\n')
    if KVM_LOCK and not kvm_lock_take(owner):
        import shutil
        shutil.rmtree(LOCK_DIR, ignore_errors=True)
        return ('KVM lock', int(time.time()), '')
    return None


def cmd_lock(a):
    owner = a.owner or lock_owner_default()
    if a.status:
        cur = lock_read()
        if not cur:
            print('free')
        else:
            age = int(time.time()) - cur[1]
            note = ' (STALE: may be taken over)' if age >= LOCK_STALE_S else \
                   ' (over the 15 min limit)' if age >= LOCK_HOLD_S else ''
            print(f'held by {cur[0]} for {_age(cur[1])}{" on " + cur[2] if cur[2] else ""}{note}')
        if KVM_LOCK:
            rc, out = _kvm(f'cat {KVM_LOCK_DIR}/owner 2>/dev/null || echo free')
            print(f'KVM lock: {out if rc == 0 else "unreachable"}')
        return
    end = time.time() + a.wait * 60
    shown = None
    while True:
        held = lock_try(owner)
        if not held:
            print(f'locked by {owner} (release within 15 min: pinctl unlock)', flush=True)
            return
        if time.time() >= end:
            raise SystemExit(f'pinctl: locked by {held[0]} for {_age(held[1])}'
                             f'{" on " + held[2] if held[2] else ""}')
        if held[0] != shown:                       # queued: say so (once per holder)
            shown = held[0]
            print(f'waiting: held by {held[0]} for {_age(held[1])}; trying every 10 s '
                  f'for up to {a.wait:g} min', flush=True)
        time.sleep(10)


def cmd_unlock(a):
    owner = a.owner or lock_owner_default()
    cur = lock_read()
    if cur and cur[0] != owner and not a.force:
        raise SystemExit(f'pinctl: the lock is held by {cur[0]}, not {owner} (--force to break it)')
    if cur:
        import shutil
        shutil.rmtree(LOCK_DIR, ignore_errors=True)
        print(f'unlocked (held {_age(cur[1])})')
    else:
        print('was not locked')
    if KVM_LOCK:
        kvm_lock_release(owner)


# ---------------------------------------------------------------- commands --
def cmd_hello(a):
    print(json.dumps(console(a, False).json('GET', '/v1/hello'), indent=2))


def cmd_pair(a):
    if a.target:                                    # "pinctl pair 192.168.0.10:7800" (as Settings shows)
        a.host = a.target.rsplit(':', 1)[0] if a.target.count(':') == 1 else a.target
    c = console(a, False)
    c.token = None
    c.json('POST', '/v1/pair/start')
    code = a.code or input('Code shown on the console: ').strip()
    r = c.json('POST', '/v1/pair', {'code': code, 'name': a.name or socket.gethostname()})
    cfg = cfg_load()
    cfg.setdefault('hosts', {})[c.host] = {'token': r['token'], 'id': r['id']}
    cfg['default'] = {'host': c.host, 'token': r['token']}
    cid = (hello(c.host) or {}).get('console')
    if cid:                                          # kernels from 2026-12-05 on
        cfg.setdefault('consoles', {})[cid] = {'token': r['token'], 'id': r['id'], 'last_ip': c.host}
        cfg['default']['console'] = cid
    cfg_save(cfg)
    note = '' if r.get('persisted') else ' (console has no system drive: token lasts until reboot)'
    print(f'paired with {c.host} as id {r["id"]}{note}; token saved in {cfg_path()}')


def status_summary(st):
    """One line: who is using the console (kernels with "program" / "input_idle_s")."""
    pr = st.get('program')
    if pr is None:
        return 'in use: unknown (kernel before the "program" field)'
    f = pr.get('front')
    front = (f'{f["saver"]} (saver, run by {f["id"]})' if f.get('saver') else f'{f["id"]} ({f["kind"]})') if f else 'nothing'
    behind = ', '.join(f'{x["id"]} ({x["kind"]}, {x["state"]})' for x in pr.get('behind', [])) or 'nothing'
    idle = st.get('input_idle_s')
    idle_s = 'no keyboard / pad / mouse use since boot' if idle is None else f'last keyboard / pad / mouse use {idle} s ago'
    busy = f and f['kind'] in ('game', 'saver', 'modal', 'micro') and idle is not None and idle < 600
    return (f'on screen: {front}; behind: {behind}; suspended: {pr.get("suspended") or "none"}; {idle_s}'
            + ('  << someone may be playing: ask before a deploy or reboot' if busy else ''))


def cmd_status(a):
    st = console(a).json('GET', '/v1/status')
    if a.brief:
        print(status_summary(st))
        return
    print(json.dumps(st, indent=2))
    print(status_summary(st), file=sys.stderr)


def cmd_audio_filter(a):
    """Try the kernel's owner filter by ear, tune it, read its cost (kernel docs/audio-filter.md)."""
    q = []
    for key, val in (('mode', a.mode), ('ramp', a.ramp), ('slot', a.slot), ('hz', a.hz), ('db', a.db),
                     ('default_ramp', a.default_ramp), ('exempt', a.exempt), ('bench', a.bench)):
        if val is not None:
            q.append(f'{key}={val}')
    c = console(a)
    r = c.json('POST', '/v1/debug/audio/filter?' + '&'.join(q)) if q else c.json('GET', '/v1/debug/audio/filter')
    print(json.dumps(r, indent=2))
    if 'bench_ns_per_frame_x100' in r:
        ns = r['bench_ns_per_frame_x100'] / 100
        print(f'{ns:.1f} ns per stereo frame = {ns * 48000 / 1e7:.3f} % of a core per muffled voice', file=sys.stderr)


def cmd_perf(a):
    c = console(a)
    while True:
        p = c.json('GET', '/v1/perf')
        if a.json:
            print(json.dumps(p, separators=(',', ':')) if a.watch else json.dumps(p, indent=2), flush=True)
            if not a.watch:
                return
            time.sleep(1)
            continue
        fields = [f'{p["fps"]:5.1f} fps']
        if p.get('frame_us_max') is not None:
            fields.append(f'max frame {p["frame_us_max"] / 1000:6.2f} ms')
        if p.get('temp_c') is not None:
            fields.append(f'{p["temp_c"]:.1f} C')
        if p.get('arm_mhz') is not None:
            fields.append(f'{p["arm_mhz"]} MHz')
        fields.append(f'rx {p["net"]["rx"]} tx {p["net"]["tx"]}')
        print('  '.join(fields), flush=True)
        gpu = p.get('gpu')
        if isinstance(gpu, dict) and gpu.get('up'):
            clock = f'{gpu["clock_hz"] / 1000000:g} MHz' if gpu.get('clock_hz') else 'clock unknown'
            print(f'  gpu: {clock}  phase {gpu.get("phase")}  AXI max-len {gpu.get("axi_max_len")}  '
                  f'CL/CSD completed {gpu.get("cl_jobs")}/{gpu.get("csd_jobs")}  '
                  f'SoC throttled 0x{p.get("throttled", 0):x}', flush=True)
        bg = p.get('bg')                              # background microapp ticks (console docs/modal-apps.md)
        if isinstance(bg, dict):
            fr = bg.get('front')                     # CPU time per frame of the program in front
            if isinstance(fr, dict):
                print(f'  front {fr.get("id")}: busy avg {fr.get("busy_us_avg", 0) / 1000:.2f} ms  '
                      f'max {fr.get("busy_us_max", 0) / 1000:.2f} ms  >=15 ms {fr.get("over_15ms")}  '
                      f'missed vblank {fr.get("over_frame")}  of {fr.get("frames")} frames', flush=True)
            cores = bg.get('cores')                  # SMP stage 1: which cores are up (console USE_SMP)
            if isinstance(cores, list) and any(c.get('alive') for c in cores[1:] if isinstance(c, dict)):
                print('  cores: ' + '  '.join(f'{i}:{"up" if c.get("alive") else "down"} wakes {c.get("wakes")}'
                                              for i, c in enumerate(cores) if isinstance(c, dict)), flush=True)
            apps = {k: v for k, v in bg.items() if isinstance(v, dict) and k != 'front'}
            if not bg.get('on'):
                print('  bg: off (no timer interrupt)', flush=True)
            for app_id, s in apps.items():
                print(f'  bg {app_id}: {s.get("state")}  cpu {s.get("cpu_ms")} ms  ticks {s.get("ticks")} '
                      f'(forced {s.get("forced")}, starved {s.get("starved")})  slices {s.get("slices")}  '
                      f'spare {s.get("spare_ms")} ms  overruns {s.get("overruns")}  max {s.get("max_us")} us', flush=True)
        if not a.watch:
            return
        time.sleep(1)


def ws_connect(c, path):
    s = socket.create_connection((c.host, PORT), timeout=c.timeout)
    key = base64.b64encode(os.urandom(16)).decode()
    req = (f'GET {path} HTTP/1.1\r\nHost: {c.host}\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n'
           f'Sec-WebSocket-Key: {key}\r\nSec-WebSocket-Version: 13\r\n'
           f'Authorization: Bearer {c.token}\r\n\r\n')
    s.sendall(req.encode())
    head = b''
    while b'\r\n\r\n' not in head:
        b = s.recv(1)
        if not b:
            raise SystemExit('pinctl: connection closed during websocket handshake')
        head += b
    if b' 101 ' not in head.split(b'\r\n')[0]:
        raise SystemExit('pinctl: websocket refused: ' + head.split(b'\r\n')[0].decode(errors='replace'))
    s.settimeout(None)
    return s


def ws_frames(s):
    buf = b''

    def need(n):
        nonlocal buf
        while len(buf) < n:
            d = s.recv(65536)
            if not d:
                raise EOFError
            buf += d
    while True:
        need(2)
        op, ln = buf[0] & 15, buf[1] & 127
        hl = 2
        if ln == 126:
            need(4)
            ln, hl = struct.unpack('>H', buf[2:4])[0], 4
        elif ln == 127:
            need(10)
            ln, hl = struct.unpack('>Q', buf[2:10])[0], 10
        need(hl + ln)
        payload, buf = buf[hl:hl + ln], buf[hl + ln:]
        if op == 8:
            return
        if op in (1, 2):
            yield payload


def cmd_logs(a):
    c = console(a)
    out = sys.stdout.buffer
    if a.previous:
        # the previous boot's log, kept in RAM across the warm reset (crash,
        # hang + watchdog, or a requested reboot); also in sys:/system/logs/
        r, data = c.request('GET', '/v1/logs?previous=1')
        sys.stderr.write('previous boot ended by %s after %.1f s\n' % (
            r.getheader('X-Log-Ended') or '?', int(r.getheader('X-Log-Uptime-Ms') or 0) / 1000))
        out.write(data)
        out.flush()
        return
    path = '/v1/logs' + ('?since=0' if a.all else '')
    r, data = c.request('GET', path)
    out.write(data)
    out.flush()
    if not a.follow:
        return
    nxt = r.getheader('X-Log-Next') or '0'
    s = ws_connect(c, f'/v1/logs/stream?since={nxt}')
    try:
        for p in ws_frames(s):
            out.write(p)
            out.flush()
    except (KeyboardInterrupt, EOFError):
        pass
    finally:
        s.close()


def png_write(path, w, h, rgb):
    raw = b''.join(b'\0' + rgb[y * w * 3:(y + 1) * w * 3] for y in range(h))

    def chunk(t, d):
        return struct.pack('>I', len(d)) + t + d + struct.pack('>I', zlib.crc32(t + d) & 0xFFFFFFFF)
    with open(path, 'wb') as f:
        f.write(b'\x89PNG\r\n\x1a\n')
        f.write(chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 2, 0, 0, 0)))
        f.write(chunk(b'IDAT', zlib.compress(raw, 6)))
        f.write(chunk(b'IEND', b''))


def cmd_shot(a):
    c = console(a)
    if a.list:
        for p in c.json('GET', '/v1/screenshot?list=1').get('planes', []):
            what = 'main' if p['overlay'] < 0 else f'overlay {p["overlay"]}'
            print(f'plane {p["plane"]}: {what:10} {p["src"][0]}x{p["src"][1]} at {p["pos"][0]},{p["pos"][1]} '
                  f'shown {p["size"][0]}x{p["size"][1]} alpha {p["alpha"] * 100 // 4095}%')
        return
    t0 = time.time()
    qs = f'/v1/screenshot?scale={a.scale}' + (f'&plane={a.plane}' if a.plane is not None else '')
    _, data = c.request('GET', qs, timeout=120)
    if a.out.lower().endswith('.ppm'):
        open(a.out, 'wb').write(data)
    else:
        parts = data.split(b'\n', 3)
        w, h = map(int, parts[1].split())
        png_write(a.out, w, h, parts[3][:w * h * 3])
    print(f'{a.out}  ({len(data) // 1024} KB in {time.time() - t0:.1f} s)')


def cmd_burst(a):
    """A run of frames as the screen showed them (the console records them at
    its own flips; a screenshot is too slow for anything that moves)."""
    c = console(a)
    if a.action == 'arm':
        q = f'/v1/debug/burst?frames={a.frames}&every={a.every}&scale={a.scale}&start={"front" if a.front else "now"}'
        c.json('POST', q)
        print(f'armed: {a.frames} frames, every {a.every} flip(s), 1/{a.scale} size, '
              + ('from the first flip after the program in front changes' if a.front else 'from now'))
        return
    if a.action == 'drop':
        c.json('DELETE', '/v1/debug/burst')
        print('dropped')
        return
    st = c.json('GET', '/v1/debug/burst')
    if a.action == 'status' or not st.get('captured'):
        print(json.dumps(st, separators=(',', ':')))
        return
    os.makedirs(a.out, exist_ok=True)
    for i in range(st['captured']):
        _, data = c.request('GET', f'/v1/debug/burst?frame={i}', timeout=60)
        parts = data.split(b'\n', 3)
        w, h = map(int, parts[1].split())
        png_write(os.path.join(a.out, f'{a.prefix}{i:03d}.png'), w, h, parts[3][:w * h * 3])
    with open(os.path.join(a.out, f'{a.prefix}times.json'), 'w') as f:
        json.dump({'w': st['w'], 'h': st['h'], 't_ms': st['t_ms']}, f)
    print(f'{st["captured"]} frames {st["w"]}x{st["h"]} over {st["t_ms"][-1]} ms -> {a.out}')


PAD_AXES = ('lx', 'ly', 'rx', 'ry', 'lt', 'rt')


def cmd_mouse(a):
    """A remote virtual mouse on the console: move dx dy | click [l|r|m] | down/up [l|r|m] | wheel n."""
    v = a.args
    if a.what == 'move':
        if len(v) != 2:
            sys.exit('pinctl mouse move DX DY')
        body = {'move': [int(v[0]), int(v[1])]}
    elif a.what in ('click', 'down', 'up'):
        b = (v[0] if v else 'l').lower()[:1]
        if b not in 'lrm':
            sys.exit('pinctl mouse click [l|r|m]')
        body = {'button': {'l': 'left', 'r': 'right', 'm': 'middle'}[b], 'action': a.what}
    else:
        if len(v) != 1:
            sys.exit('pinctl mouse wheel N   (+ = up)')
        body = {'wheel': int(v[0])}
    console(a).json('POST', '/v1/input/mouse', body)


def cmd_pointer(a):
    """The OS mouse pointer on/off for the program on screen (a test before apps opt in)."""
    console(a).json('POST', '/v1/pointer', {'on': 1 if a.state == 'on' else 0})


def cmd_view(a):
    """A one-time code for the console's remote viewer page (http://<host>:7800/view)."""
    c = console(a)
    r = c.json('POST', '/v1/view/code', {})
    if not r.get('ok') or not r.get('code'):
        raise SystemExit(f'pinctl: view: no code: {r.get("error", r)}')
    path = r.get('path') or '/view'
    mins = max(1, round(int(r.get('expires_s') or 120) / 60))
    if a.json:
        print(json.dumps({'url': f'http://{c.host}:{PORT}{path}', 'code': r['code'], 'expires_s': r.get('expires_s')}))
    else:
        print(f'Open http://{c.host}:{PORT}{path} and enter code {r["code"]} ({mins} min)')


def cmd_release(a):
    """Let go of every remote key and button, and remove the remote virtual keyboard / pad."""
    console(a).json('POST', '/v1/input/release', {})


def cmd_key(a, pad=False):
    c = console(a)
    action = 'down' if a.down else 'up' if a.up else 'tap'
    if pad and a.value is not None:
        # a stick / trigger position on the remote virtual pad (docs/virtual-input.md)
        if a.name.lower() not in PAD_AXES:
            sys.exit('pinctl: a value is for an axis: ' + '|'.join(PAD_AXES))
        body = {'axis': a.name.lower(), 'value': a.value}
        if a.kind:
            body['kind'] = a.kind
        c.json('POST', '/v1/input/pad', body)
        return
    body = {'button' if pad else 'key': a.name, 'action': action, 'hold_ms': a.hold}
    if pad and a.kind:
        body['kind'] = a.kind
    if not pad and a.mods:
        body['mods'] = [m.strip() for m in a.mods.split(',') if m.strip()]
    c.json('POST', '/v1/input/pad' if pad else '/v1/input/key', body)


class Paced:
    """File reader that holds uploads to `rate` bytes/s (--rate): kernels
    before the rxq fix stalled once more than 64 KB of a body was waiting."""
    def __init__(self, f, rate):
        self.f, self.rate, self.n, self.t0 = f, rate, 0, time.time()

    def read(self, n=-1):
        d = self.f.read(min(n if n > 0 else 8192, 8192))
        self.n += len(d)
        ahead = self.n / self.rate - (time.time() - self.t0)
        if ahead > 0:
            time.sleep(ahead)
        return d


def upload(c, method, path, local, what):
    size = os.path.getsize(local)
    t0 = time.time()
    with open(local, 'rb') as f:
        body = Paced(f, c.rate * 1024) if getattr(c, 'rate', 0) else f
        r, data = c.request(method, path, body=body, ctype='application/octet-stream',
                            headers={'Content-Length': str(size)}, timeout=600)
    res = json.loads(data)
    import hashlib
    with open(local, 'rb') as f:
        want = hashlib.sha256(f.read()).hexdigest()
    if res.get('sha256') != want:
        raise SystemExit(f'pinctl: {what}: checksum mismatch (console {res.get("sha256")}, local {want})')
    dt = max(time.time() - t0, 1e-3)
    print(f'{what}: {size} bytes in {dt:.1f} s ({size / dt / 1e6:.2f} MB/s), sha256 ok')
    return res


def is_fat_image(path):
    with open(path, 'rb') as f:
        b = f.read(512)
    return len(b) == 512 and b[0] == 0xEB and b[510:512] == b'\x55\xaa' and b[54:59] in (b'FAT12', b'FAT16')


def boot_image_for(a):
    """--image: the file itself if it is a boot.img, else one built around this kernel8.img."""
    if is_fat_image(a.image):
        return a.image
    sdk = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    fw = a.firmware or next((p for p in (os.path.join(os.path.dirname(sdk), name, 'boot', 'firmware') for name in ('kernel', 'Pi400ConsoleProject')) if os.path.isdir(p)), os.path.join(os.path.dirname(sdk), 'kernel', 'boot', 'firmware'))
    if not os.path.isfile(os.path.join(fw, 'start4.elf')):
        raise SystemExit(f'pinctl: --image needs the Pi firmware (start4.elf ...): --firmware DIR ({fw} has none)')
    out = os.path.join(tempfile.mkdtemp(prefix='pinctl-bootimg-'), 'boot.img')
    subprocess.check_call([sys.executable, os.path.join(sdk, 'tools', 'mkbootdrive', 'mkbootdrive.py'), 'bootimg', out,
                           '--firmware', fw, '--kernel', a.image])
    return out


def activity_refusal(st):
    """The standing Pi rule: no foreground game or physical input <120 s.

    null input_idle_s explicitly means no real input since boot. Missing,
    malformed or older status fields cannot establish that a deploy is safe.
    """
    unknown = 'console activity is unknown (status needs program.front and input_idle_s)'
    if not isinstance(st, dict) or not isinstance(st.get('program'), dict):
        return unknown
    if 'front' not in st['program'] or 'input_idle_s' not in st:
        return unknown
    front = st['program']['front']
    if front is not None:
        if not isinstance(front, dict) or front.get('kind') not in ('game', 'shell', 'saver', 'modal', 'micro', 'background'):
            return unknown
        if front['kind'] == 'game':
            return 'a game is on screen; return to the dashboard before deploying or rebooting'
    idle = st['input_idle_s']
    if idle is not None:
        if isinstance(idle, bool) or not isinstance(idle, (int, float)) or not math.isfinite(idle) or idle < 0:
            return unknown
        if idle < 120:
            return f'real input was {idle:g} s ago (need at least 120 s idle)'
    return None


def guard_activity(c, action):
    """Fetch immediately before each deploy/upload and each reboot, never cache."""
    if os.environ.get('PINCTL_ALLOW_ACTIVE_USE') == '1':
        print(f'pinctl: {action}: activity guard overridden by PINCTL_ALLOW_ACTIVE_USE=1 '
              '(requires explicit user authorization)', file=sys.stderr)
        return
    try:
        st = c.json('GET', '/v1/status')
    except (SystemExit, OSError, http.client.HTTPException) as e:
        raise SystemExit(f'pinctl: {action} refused: cannot verify current console activity ({e})')
    reason = activity_refusal(st)
    if reason:
        raise SystemExit(f'pinctl: {action} refused: {reason}')


def cmd_deploy_os(a):
    c = console(a)
    if a.image_mode:
        if a.direct:
            raise SystemExit('pinctl: --image always goes through tryboot (no --direct)')
        img = boot_image_for(a)
        guard_activity(c, 'deploy-os')
        try:
            upload(c, 'POST', '/v1/os/deploy?target=img', img, 'tryboot.img')
        except SystemExit as e:
            if 'target=next|current' in str(e):
                raise SystemExit('pinctl: this console\'s kernel has no boot.img support (build it with USE_BOOTIMG=1)')
            raise
        target = 'next'
    else:
        target = 'current' if a.direct else 'next'
        guard_activity(c, 'deploy-os')
        upload(c, 'POST', f'/v1/os/deploy?target={target}', a.image, f'os/{target}/kernel8.img')
    if a.no_reboot:
        return
    guard_activity(c, 'reboot')
    c.json('POST', '/v1/reboot', {'tryboot': not a.direct, 'save': not a.no_save})
    print('rebooting' + ((' (tryboot into tryboot.img)' if a.image_mode else ' (tryboot into os/next)') if not a.direct else ''))
    if a.direct:
        if a.wait:
            wait_back(c)
        return
    # A tryboot kernel deployed over the network is promoted only once this
    # PC reaches it and confirms; else the console goes back to os/current
    # after 5 minutes. So always wait for it, even without --wait.
    wait_back(c, limit=240)
    print(confirm_tryboot(c, a.image_mode))


def confirm_tryboot(c, image_mode=False, tries=5, pause=2.0):
    """POST /v1/os/confirm after a tryboot. Only an HTTP 404 (no endpoint) means an
    older kernel that promotes on its own. Any other failure is an error: the
    console would go back to os/current after 5 minutes, mid-test."""
    last = ''
    for i in range(tries):
        try:
            r = c.json('POST', '/v1/os/confirm')
        except SystemExit as e:
            last = str(e)
            if ': HTTP 404' in last:
                return 'nothing to confirm (an older kernel promotes on its own)'
        except (OSError, ValueError, http.client.HTTPException) as e:
            last = f'{type(e).__name__}: {e}'
        else:
            if r.get('confirmed'):
                return ('confirmed: ' + ('tryboot.img becomes boot.img' if image_mode else 'os/next becomes os/current') +
                        ' after 30 s healthy')
            return 'nothing to confirm (the console reports no tryboot pending)'
        if i + 1 < tries:
            time.sleep(pause)
    raise SystemExit(f'pinctl: deploy-os: the tryboot confirm failed ({last}); the console goes back to '
                     'os/current in 5 minutes unless it is confirmed: deploy again')


def wait_back(c, limit=90):
    # "Back" only once the console has really restarted: its uptime is shorter
    # than the time since the request. A restart the console put off (a game
    # that can't be suspended, an unsaved state) still answers, with its old
    # uptime: that is not "back up" (2026-12-12: it printed "back up" anyway).
    t_req = time.time()
    time.sleep(5)
    end = time.time() + limit
    t_lost = time.time()
    seen_old = False
    while time.time() < end:
        try:
            c.json('GET', '/v1/hello', timeout=3)
        except (OSError, http.client.HTTPException, SystemExit):
            # Found by name: it may come back on another IP (Wi-Fi DHCP). Given
            # an IP: look it up by name too once it has been gone for 20 s.
            if (not getattr(c, 'explicit', True) or time.time() - t_lost > 20) and relocate(c):
                continue
            time.sleep(2)
            continue
        try:
            st = c.json('GET', '/v1/status', timeout=5)
        except SystemExit as e:
            print(f'back up, but {e} (tokens of a console without a system drive end at reboot: pair again)')
            return
        up = st.get('uptime_ms')
        if up is not None and up / 1000 > time.time() - t_req + 3:
            if not seen_old:
                print('waiting: the console has not restarted yet (put off? see "pinctl logs" for "safe stop")')
                seen_old = True
            time.sleep(3)
            continue
        print(f'back up: kernel {st["kernel"]["build"]}, {st["fps"]} fps')
        return
    if seen_old:
        raise SystemExit('pinctl: the console did not restart within %d s: the restart was put off '
                         '(pinctl logs | grep "safe stop")' % limit)
    raise SystemExit('pinctl: console did not come back within %d s' % limit)


def pkg_manifest(path):
    """manifest.json of a .tar.zst package (the zstandard module, else the zstd tool)."""
    import io
    import tarfile
    try:
        import zstandard
        with open(path, 'rb') as f:
            data = zstandard.ZstdDecompressor().stream_reader(f).read()
    except ImportError:
        import shutil
        exe = shutil.which('zstd')
        if not exe:
            raise SystemExit('pinctl: reading the package needs zstd: "pip install zstandard" (or the zstd tool)')
        data = subprocess.check_output([exe, '-dc', path])
    with tarfile.open(fileobj=io.BytesIO(data), mode='r:') as t:
        for m in t.getmembers():
            if m.isfile() and m.name.lstrip('./') == 'manifest.json':
                return json.load(t.extractfile(m))
    raise SystemExit(f'pinctl: {path}: no manifest.json in the package')


def cmd_deploy_app(a):
    m = pkg_manifest(a.pkg)
    if m.get('type') == 'shell':
        raise SystemExit(f'pinctl: {m.get("id")} is a dashboard (shell) package: use "pinctl deploy-shell" '
                         '(installed as an app it would sit on the card and never run)')
    c = console(a)
    name = os.path.basename(a.pkg)
    upload(c, 'POST', '/v1/shell/deploy?name=' + q(name), a.pkg, 'card:/pinstant/inbox/' + name)
    print('installing on the console (watch "pinctl logs -f")')


UPDATE_DIR = 'sys:/system/tmp/update'


def cmd_deploy_shell(a):
    """A dashboard package into system/shells/<id>/<version>/, the way a store
    update goes in: staged in system/tmp/update/ as a pending "local" update,
    installed by the next boot (every file sha256-checked, the version folder
    replaced atomically), started on trial (a version that does not start is
    parked and the previous one runs). Before 7.1.1 the app install path put
    a shell package on the card, where it never ran, and left a stale folder
    of the same version in place."""
    import hashlib
    m = pkg_manifest(a.pkg)
    sid, v = m.get('id'), m.get('version')
    if m.get('type') != 'shell':
        raise SystemExit(f'pinctl: {a.pkg}: package type "{m.get("type")}", not a dashboard (shell): use "pinctl deploy-app"')
    if not isinstance(sid, str) or not sid or not isinstance(v, int) or v < 0:
        raise SystemExit(f'pinctl: {a.pkg}: manifest needs an "id" and an integer "version"')
    c = console(a)
    if not a.no_reboot:
        guard_activity(c, 'deploy-shell')
    try:
        names = [e.get('name') for e in c.json('GET', '/v1/fs/list?path=' + q(UPDATE_DIR)).get('entries', [])]
    except SystemExit as e:
        if 'no system drive' in str(e):
            raise SystemExit('pinctl: deploy-shell needs the console\'s system drive (sys:)')
        names = []                                  # no update folder yet
    if 'pending.json' in names:
        raise SystemExit(f'pinctl: an update is already waiting for the next restart ({UPDATE_DIR}/pending.json): '
                         'restart first ("pinctl reboot --wait"), then deploy again; nothing was changed')
    with open(a.pkg, 'rb') as f:
        sha = hashlib.sha256(f.read()).hexdigest()
    upload(c, 'PUT', '/v1/fs/file?path=' + q(UPDATE_DIR + '/f0.bin'), a.pkg, f'{sid} {v} (staged)')
    pending = {'store': 'pinctl', 'shell': {'id': sid, 'version': v, 'sha256': sha, 'kind': 'local',
                                            'from': -1, 'files': ['f0.bin']}}
    tmp = os.path.join(tempfile.mkdtemp(prefix='pinctl-shell-'), 'pending.json')
    with open(tmp, 'w', encoding='utf-8', newline='\n') as f:
        f.write(json.dumps(pending) + '\n')
    upload(c, 'PUT', '/v1/fs/file?path=' + q(UPDATE_DIR + '/pending.json'), tmp, 'pending.json')
    if a.no_reboot:
        print(f'staged: {sid} {v} installs at the next restart, on trial')
        return
    c.json('POST', '/v1/reboot', {'tryboot': False, 'save': True})
    print('rebooting to install it')
    wait_back(c, limit=150)
    _, data = c.request('GET', '/v1/logs?since=0')
    log = data.decode('utf-8', 'replace')
    lines = [ln for ln in log.splitlines() if f'{sid} {v}' in ln and ('update:' in ln or 'shell:' in ln)]
    for ln in lines:
        print('  ' + ln.strip())
    if f'shell: starting {sid} {v} ' not in log and not any(f'starting {sid} {v} ' in ln for ln in lines):
        raise SystemExit(f'pinctl: {sid} {v} did not start (see above; "pinctl logs" for the whole boot)')
    if any('(same manifest)' in ln for ln in lines):
        print(f'note: this OS (before 7.1.1) kept the {v} folder already there because its manifest is the same; '
              f'if that copy is damaged, "pinctl rm" sys:/system/shells/{sid}/{v} and deploy again')
    print(f'{sid} {v} installed and started')


UI_TARGETS = (
    'app', 'dashboard.home', 'dashboard.games', 'dashboard.emulated',
    'dashboard.apps', 'dashboard.store', 'dashboard.settings',
    'dashboard.settings.storage', 'dashboard.settings.account',
    'dashboard.settings.stores', 'dashboard.settings.network',
    'dashboard.settings.engines', 'dashboard.settings.system',
    'dashboard.settings.theme', 'dashboard.settings.screensaver',
    'dashboard.details', 'overlay.home', 'overlay.game', 'overlay.apps',
    'overlay.status', 'overlay.devices', 'overlay.settings', 'overlay.wifi',
    'overlay.close',
)


def debug_id(value):
    if (not value or len(value) > 64 or value in ('.', '..') or
            not all('a' <= c <= 'z' or 'A' <= c <= 'Z' or '0' <= c <= '9' or c in '_.-' for c in value)):
        raise SystemExit('pinctl: invalid app ID (1..64 ASCII letters, digits, _, - or .)')


def debug_navigate(a, target, app_id=None):
    if target not in UI_TARGETS:
        raise SystemExit('pinctl: unknown UI target: ' + target + ' (use ui --list)')
    if target in ('app', 'dashboard.details'):
        if app_id is None:
            raise SystemExit('pinctl: ' + target + ' requires an app ID')
        debug_id(app_id)
    elif app_id is not None:
        raise SystemExit('pinctl: ' + target + ' does not accept an app ID')
    body = {'target': target}
    if app_id is not None:
        body['id'] = app_id
    try:
        r = console(a).json('POST', '/v1/debug/navigate', body)
    except ValueError:
        raise SystemExit('pinctl: debug navigation returned an invalid acceptance response')
    except SystemExit as error:
        for code in (404, 405, 501):
            if str(error).startswith('pinctl: POST /v1/debug/navigate: HTTP ' + str(code) + ' '):
                raise SystemExit('pinctl: debug navigation unsupported (HTTP ' + str(code) +
                                 '); update kernel/dashboard; launch --defer uses the legacy queue')
        raise
    serial = r.get('serial') if isinstance(r, dict) else None
    if (not isinstance(r, dict) or r.get('ok') is not True or r.get('accepted') is not True or
            type(serial) is not int or not 0 <= serial <= 0xffffffffffffffff):
        raise SystemExit('pinctl: debug navigation returned an invalid acceptance response')
    note = ''
    if target.startswith('overlay.') and not overlay_wait(console(a), target != 'overlay.close'):
        note = ', overlay not seen yet'
    print('accepted: ' + target + ((' ' + app_id) if app_id is not None else '') + ' (serial ' + str(serial) + note + ')')


SYSUI_PLANE = 3   # the kernel's system overlay (mini-dash) HVS slot


def overlay_wait(c, shown, timeout=3.0):
    """The kernel opens the overlay at once but it takes keys only from its
    first frame, at the program's next pause point: until then the program's
    input poll drains (and drops) them, and that first frame ignores any key
    already down (sysui_open waits for a release after the opening press).
    The panel's plane appears in that first frame: wait for it (or, closing,
    for it to go) so keys sent next reach the overlay."""
    end = time.time() + timeout
    while True:
        try:
            planes = c.json('GET', '/v1/screenshot?list=1').get('planes', [])
            if any(p.get('overlay') == SYSUI_PLANE for p in planes) == shown:
                time.sleep(0.05)   # one more overlay frame: the release that ends the opening guard
                return True
        except (SystemExit, ValueError, AttributeError):
            pass                   # (no RGB frame to list: try again)
        if time.time() >= end:
            return False
        time.sleep(0.03)


def cmd_ui(a):
    if a.list:
        if a.target is not None or a.id is not None:
            raise SystemExit('pinctl: ui --list does not accept TARGET or ID')
        for target in UI_TARGETS:
            print(target + (' ID' if target in ('app', 'dashboard.details') else ''))
        return
    if a.target is None:
        raise SystemExit('pinctl: ui requires TARGET (use --list)')
    debug_navigate(a, a.target, a.id)


def cmd_launch(a):
    debug_id(a.id)
    if not a.defer:
        return debug_navigate(a, 'app', a.id)
    r = console(a).json('POST', '/v1/app/launch', {'id': a.id})
    if r.get('deferred') is True:
        print(f'launch queued: {a.id} starts when the running program exits '
              '(the dashboard counts: quit it, or start the app from the dashboard)')
    elif r.get('deferred') is False:
        print(f'launching {a.id}')
    else:   # kernels before 2026-12-06 don't say
        print(f'launch requested: {a.id} (if the dashboard or another program is running, '
              'it starts only once that program exits)')


def cmd_ls(a):
    r = console(a).json('GET', '/v1/fs/list?path=' + q(a.path))
    for e in r['entries']:
        print(f'{"d" if e["dir"] else "-"} {e["size"]:>12}  {e["name"]}{"/" if e["dir"] else ""}')
    if r.get('truncated'):
        print('... (truncated)')


# System-drive files that hold secrets (token hashes, store credentials):
# never printed or saved unless --force.
SECRET_FILES = ('system/remote.json', 'system/stores.json')


def is_secret(remote):
    vol, _, path = remote.partition(':')
    path = '/'.join(p for p in path.replace(chr(92), '/').split('/') if p and p != '.').lower()
    return vol.lower() == 'sys' and any(path == f or path.startswith(f + '.') for f in SECRET_FILES)


def cmd_get(a):
    if is_secret(a.remote) and not a.force:
        raise SystemExit(f'pinctl: get: {a.remote} holds token hashes / credentials; '
                         'not printed or saved without --force (never commit or share it)')
    c = console(a)
    r = c.request('GET', '/v1/fs/file?path=' + q(a.remote), stream=True, timeout=600)
    if r.status != 200:
        raise SystemExit(f'pinctl: get: HTTP {r.status} {r.read()[:200].decode(errors="replace")}')
    to_stdout = a.local == '-'
    local = a.local or os.path.basename(a.remote.split(':', 1)[-1].rstrip('/'))
    n = 0
    f = sys.stdout.buffer if to_stdout else open(local, 'wb')
    try:
        while True:
            d = r.read(65536)
            if not d:
                break
            f.write(d)
            n += len(d)
    finally:
        if to_stdout:
            f.flush()
        else:
            f.close()
    if not to_stdout:
        print(f'{local}: {n} bytes')


def cmd_put(a):
    upload(console(a), 'PUT', '/v1/fs/file?path=' + q(a.remote), a.local, a.remote)


def cmd_rm(a):
    console(a).json('DELETE', '/v1/fs/file?path=' + q(a.remote))


def cmd_mkdir(a):
    console(a).json('POST', '/v1/fs/mkdir?path=' + q(a.remote))


def cmd_reboot(a):
    c = console(a)
    guard_activity(c, 'reboot')
    c.json('POST', '/v1/reboot', {'tryboot': a.tryboot, 'save': not a.no_save})
    print('rebooting' + (' (tryboot)' if a.tryboot else '')
          + (' without saving a game that is open' if a.no_save else ' (a game that is open or held is saved to the card first)'))
    if a.wait:
        wait_back(c, limit=150)   # a restart put off by a game that can't be suspended waits 60 s, then the game is closed


def cmd_udpburst(a):
    """Measure UDP burst loss: a sink on the console counts sequence numbers."""
    import threading
    c = console(a)
    host = c.host
    try:
        c.json('DELETE', '/v1/debug/udpsink')
    except SystemExit:
        pass
    qs = f'/v1/debug/udpsink?port={a.port}' + (f'&depth={a.depth}' if a.depth else '')
    res = {}
    spin_ms = int(a.bursts * (a.gap + 50) + 600) if a.mode == 'spin' else 0
    if a.mode == 'spin':
        t = threading.Thread(target=lambda: res.update(r=c.json('POST', qs + f'&spin_ms={spin_ms}', timeout=spin_ms / 1000 + 20)))
        t.start()
        time.sleep(0.3)
    else:
        c.json('POST', qs)
        time.sleep(0.2)
    sk = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sk.setsockopt(socket.SOL_SOCKET, socket.SO_SNDBUF, 8 << 20)
    payload = bytearray(os.urandom(a.size))
    total_s = 0.0
    for b in range(a.bursts):
        bid = (int(time.time() * 1000) + b) & 0xFFFFFFFF
        t0 = time.perf_counter()
        for i in range(a.count):
            struct.pack_into('>II', payload, 0, bid, i)
            sk.sendto(payload, (host, a.port))
        total_s += time.perf_counter() - t0
        if b + 1 < a.bursts:
            time.sleep(a.gap / 1000)
            if a.mode == 'frame':
                r = c.json('GET', '/v1/debug/udpsink')
                print(f'burst {b + 1}: {r["unique"]}/{a.count} received')
    if a.mode == 'spin':
        t.join()
        r = res.get('r', {})
    else:
        time.sleep(0.5)
        r = c.json('GET', '/v1/debug/udpsink')
    c.json('DELETE', '/v1/debug/udpsink')
    mbit = a.count * a.size * 8 / (total_s / a.bursts) / 1e6 if total_s else 0
    print(f'sent {a.bursts} x {a.count} x {a.size} B, {total_s / a.bursts * 1000:.1f} ms per burst ({mbit:.0f} Mbit/s)')
    print(f'last burst: {r.get("unique")}/{a.count} received, lost {a.count - r.get("unique", 0)} '
          f'(socket queue {r.get("socket_dropped")} dropped, NIC ring {r.get("nic_discards")} discarded; '
          f'mode {r.get("mode")}, depth {r.get("depth")}, {r.get("drains")} drains, max batch {r.get("max_batch")})')
    if a.json:
        print(json.dumps(r, indent=2))


def cmd_tokens(a):
    for t in console(a).json('GET', '/v1/tokens')['tokens']:
        print(f'{t["id"]}  {t["created"]:<22} {t["name"]}')


def cmd_revoke(a):
    console(a).json('DELETE', '/v1/tokens/' + a.id)


# ----------------------------------------------------------------- crashes --
# `pinctl crashes`: the console's crash and hang logs (sys:/system/logs),
# summarised, with addresses turned into function names.
LOG_DIR = 'sys:/system/logs'
CRASH_FILES = ('last-crash.log', 'previous.log', 'app-hang.log', 'app-hangs.log')

# The loader's program slots (kernel src/kernel/loader.c slot_mem); app ELFs
# are static-PIE linked at 0, so an app PC is relative to its slot's base.
APP_SLOTS = ((0x80000000, 0x40000000, 'game'), (0xC0000000, 0x2C000000, 'shell'),
             (0xEC000000, 0x0E000000, 'saver/modal'), (0xFA000000, 0x02000000, 'micro'),
             (0x14000000, 0x02000000, 'bg micro 0'), (0x16000000, 0x02000000, 'bg micro 1'))

# boot.S passes the vector index: 4 groups of (sync, IRQ, FIQ, SError)
EXC_KIND = ('synchronous', 'IRQ', 'FIQ', 'SError')
EXC_FROM = ('current EL, SP0', 'current EL, SPx', 'lower EL (AArch64)', 'lower EL (AArch32)')
ESR_EC = {
    0x00: 'unknown reason (undefined instruction, or a jump into non-code)',
    0x01: 'WFI/WFE trapped', 0x07: 'SIMD/FP access trapped', 0x0E: 'illegal execution state',
    0x15: 'SVC (AArch64)', 0x16: 'HVC (AArch64)', 0x17: 'SMC (AArch64)', 0x18: 'MSR/MRS/system instruction trapped',
    0x20: 'instruction abort from a lower EL', 0x21: 'instruction abort (bad PC: unmapped or non-executable)',
    0x22: 'PC alignment fault (jump to a misaligned address: bad function pointer / return address)',
    0x24: 'data abort from a lower EL', 0x25: 'data abort (bad load/store address, e.g. NULL or freed pointer)',
    0x26: 'SP alignment fault (stack pointer misaligned: corrupted stack)',
    0x2C: 'floating-point exception', 0x2F: 'SError interrupt (asynchronous external abort)',
    0x30: 'breakpoint (lower EL)', 0x31: 'breakpoint', 0x3C: 'BRK instruction (assert / __builtin_trap)',
}
DFSC = {0x00: 'address size fault L0', 0x04: 'translation fault L0', 0x05: 'translation fault L1',
        0x06: 'translation fault L2', 0x07: 'translation fault L3', 0x09: 'access flag fault L1',
        0x0A: 'access flag fault L2', 0x0B: 'access flag fault L3', 0x0D: 'permission fault L1',
        0x0E: 'permission fault L2', 0x0F: 'permission fault L3', 0x10: 'synchronous external abort',
        0x21: 'alignment fault'}


def esr_decode(esr):
    ec, il, iss = esr >> 26 & 0x3F, esr >> 25 & 1, esr & 0x1FFFFFF
    s = f'EC 0x{ec:02x}: {ESR_EC.get(ec, "exception class 0x%02x" % ec)}'
    if ec in (0x20, 0x21, 0x24, 0x25):
        fsc = iss & 0x3F
        s += f'; {DFSC.get(fsc, "fault status 0x%02x" % fsc)}'
        if ec in (0x24, 0x25) and iss >> 24 & 1:
            s += ', write' if iss >> 6 & 1 else ', read'
    if not il:
        s += ' (16-bit instruction)'
    return s


def addr_where(pc):
    """('app', slot base, slot name) for a PC in a program slot, else ('kernel', 0, 'kernel')."""
    for base, size, name in APP_SLOTS:
        if base <= pc < base + size:
            return 'app', base, name
    return 'kernel', 0, 'kernel'


def _tool(*names):
    import shutil
    for n in names:
        p = shutil.which(n)
        if p:
            return p
        for d in (os.environ.get('LLVM_BIN', ''), r'C:\Program Files\LLVM\bin', '/usr/lib/llvm/bin', '/opt/homebrew/opt/llvm/bin'):
            for ext in ('', '.exe'):
                c = os.path.join(d, n + ext) if d else ''
                if c and os.path.isfile(c):
                    return c
    return None


class Symbolizer:
    """Address -> 'function (file:line)' for one ELF: llvm-symbolizer /
    llvm-addr2line when there is one, else the nearest symbol from nm."""
    def __init__(self, elf):
        self.elf, self.cache, self.syms = elf, {}, None
        self.tool = _tool('llvm-symbolizer', 'llvm-addr2line')

    def _nm(self):
        if self.syms is None:
            self.syms = []
            nm = _tool('llvm-nm', 'nm', 'aarch64-none-elf-nm', 'aarch64-linux-gnu-nm')
            if nm:
                try:
                    out = subprocess.run([nm, '-n', '-S', '-C', self.elf], capture_output=True, text=True, timeout=60).stdout
                except (OSError, subprocess.SubprocessError):
                    out = ''
                for ln in out.splitlines():
                    p = ln.split(None, 3)
                    if len(p) == 4 and p[2].lower() in 'tw':
                        self.syms.append((int(p[0], 16), int(p[1], 16), p[3]))
                    elif len(p) == 3 and p[1].lower() in 'tw':
                        self.syms.append((int(p[0], 16), 0, p[2]))
        return self.syms

    def nearest(self, a):
        best = None
        for s in self._nm():
            if s[0] > a:
                break
            best = s
        if not best:
            return None
        off = a - best[0]
        if best[1] and off >= best[1] and off > 0x10000:
            return None
        return f'{best[2]}+0x{off:x}'

    def __call__(self, a):
        if a in self.cache:
            return self.cache[a]
        r = None
        if self.tool:
            try:
                args = [self.tool, '--obj=' + self.elf, hex(a)] if 'symbolizer' in self.tool else [self.tool, '-f', '-C', '-e', self.elf, hex(a)]
                out = subprocess.run(args, capture_output=True, text=True, timeout=30).stdout.split('\n')
                fn, loc = (out + ['', ''])[:2]
                if fn and fn != '??':
                    loc = loc.strip()
                    r = fn.strip() + ('' if not loc or loc.startswith('??') or loc.endswith(':0:0') or loc.endswith(':0') else f' ({loc})')
            except (OSError, subprocess.SubprocessError):
                pass
        if r is None or '(' not in r:
            n = self.nearest(a)
            r = n if n and (r is None or n.split('+')[0] == r) else (r or n)
        self.cache[a] = r or '?'
        return self.cache[a]


def parse_crash_log(text):
    """Header, kernel build, exception block and log lines of a previous.log / last-crash.log."""
    import re
    lines = text.splitlines()
    d = {'header': lines[0] if lines and lines[0].startswith('#') else '', 'lines': lines, 'exc': None,
         'build': None, 'exc_at': None}
    for i, ln in enumerate(lines):
        if d['build'] is None:
            m = re.match(r'pinstant ([A-Z][a-z]{2} [ \d]\d \d{4} \d\d:\d\d:\d\d)$', ln.strip())
            if m:
                d['build'] = m.group(1)
        m = re.match(r'!! EXCEPTION type (\d+)', ln)
        if m:
            e = {'type': int(m.group(1))}
            for k in lines[i + 1:i + 4]:
                m2 = re.match(r'\s+(ESR|ELR|FAR) (0x[0-9a-fA-F]+)', k)
                if m2:
                    e[m2.group(1).lower()] = int(m2.group(2), 16)
            d['exc'], d['exc_at'] = e, i      # the last one wins (a fault while reporting prints again)
    m = re.match(r'# previous boot \(warm boot #(\d+)[^)]*\) ended by (.+?) after ([\d.]+) s', d['header'])
    if m:
        d['boot'], d['why'], d['after_s'] = int(m.group(1)), m.group(2), float(m.group(3))
    return d


def front_programs(lines):
    """(in front, [alive]) from the loader / teardown lines: a best guess."""
    import re
    alive, front = [], None
    for ln in lines:
        m = re.match(r'loader: (\S+) loaded \S+ in \d+ ms, heap (\d+)M', ln)
        if m:
            pid = m.group(1)
            if pid in alive:
                alive.remove(pid)
            alive.append(pid)
            if int(m.group(2)) > 32:            # background microapps get 32 MB slots
                front = pid
            continue
        m = re.match(r'abi: (\S+) torn down', ln)
        if m and m.group(1) in alive:
            alive.remove(m.group(1))
            if front == m.group(1):
                front = None
    if front is None or front not in alive:
        big = [p for p in alive if 'dashboard' in p or 'shell' in p]
        front = big[-1] if big else (alive[-1] if alive else None)
    return front, alive


def parse_hangs(text):
    import re
    out = []
    for ln in text.splitlines():
        m = re.match(r'(\d+) (\S+) v(\d+) (\S+) pc=0x([0-9a-fA-F]+) (app|kernel) silent=(\d+)ms (.*)$', ln.strip())
        if m:
            out.append({'t': int(m.group(1)), 'id': m.group(2), 'ver': int(m.group(3)), 'kind': m.group(4),
                        'pc': int(m.group(5), 16), 'where': m.group(6), 'silent': int(m.group(7)), 'outcome': m.group(8)})
    return out


def parse_since(s):
    """Unix seconds, an ISO date/time, or an age: 30m, 12h, 3d, 2w."""
    import re
    import datetime as dt
    if s is None:
        return None
    m = re.fullmatch(r'(\d+)([smhdw])', s.strip())
    if m:
        return time.time() - int(m.group(1)) * {'s': 1, 'm': 60, 'h': 3600, 'd': 86400, 'w': 604800}[m.group(2)]
    if s.strip().isdigit():
        return float(s)
    try:
        t = dt.datetime.fromisoformat(s.strip().replace('Z', '+00:00'))
    except ValueError:
        raise SystemExit(f'pinctl: crashes: --since {s!r}: use unix seconds, 2026-12-06[T12:00], or 30m / 12h / 3d')
    return (t if t.tzinfo else t.astimezone()).timestamp()


def fmt_time(t):
    return time.strftime('%Y-%m-%d %H:%M:%S', time.localtime(t))


def _build_stamp(build):
    """'Dec 12 2026 00:35:32' -> unix time (local), or None."""
    try:
        return time.mktime(time.strptime(' '.join(build.split()), '%b %d %Y %H:%M:%S'))
    except (ValueError, OverflowError, AttributeError):
        return None


def find_kernel_elf(build, roots):
    """A local kernel8.elf whose banner is 'pinstant <build>' (the kernel's
    __DATE__ __TIME__, first line of every boot log)."""
    if not build:
        return None
    want = ('pinstant ' + build).encode()
    t = _build_stamp(build)
    seen = set()
    for root in roots:
        root = os.path.abspath(os.path.expanduser(root))
        if not os.path.isdir(root):
            continue
        depth0 = root.rstrip(os.sep).count(os.sep)
        for dp, dns, fns in os.walk(root):
            dns[:] = [x for x in dns if x not in ('.git', 'node_modules', '__pycache__', '.cache')]
            if dp.count(os.sep) - depth0 >= 6:
                dns[:] = []
            for fn in fns:
                if not fn.endswith('.elf') or 'kernel' not in fn:
                    continue
                p = os.path.join(dp, fn)
                rp = os.path.realpath(p)
                if rp in seen:
                    continue
                seen.add(rp)
                try:
                    mt = os.path.getmtime(p)
                    if t and not (t - 3600 <= mt <= t + 3 * 86400):
                        continue                      # built long before / after that banner
                    with open(p, 'rb') as f:
                        if want in f.read():
                            return p
                except OSError:
                    continue
    return None


def kernel_search_roots(a):
    roots = list(a.kernel_search or [])
    env = os.environ.get('PINCTL_KERNEL_SEARCH')
    if env:
        roots += env.split(os.pathsep)
    if not roots:
        here = os.path.dirname(os.path.abspath(__file__))       # <sdk>/tools/pinctl
        roots = [os.getcwd(), os.path.normpath(os.path.join(here, '..', '..', '..', '..'))]
    return roots


def _fetch(c, remote):
    """Bytes of a console file, or None if it isn't there."""
    r = c.request('GET', '/v1/fs/file?path=' + q(remote), stream=True, timeout=120)
    data = r.read()
    return data if r.status == 200 else None


def _app_elf_cache(app_id, ver):
    # not %LOCALAPPDATA%: the Microsoft Store Python redirects writes there,
    # out of sight of llvm-symbolizer
    base = os.environ.get('XDG_CACHE_HOME') or os.path.join(os.path.expanduser('~'), '.cache')
    d = os.path.join(base, 'pinstant', 'pinctl-elf')
    os.makedirs(d, exist_ok=True)
    return os.path.join(d, f'{app_id}-v{ver}.elf')


def cmd_crashes(a):
    c = None
    logs = {}
    if a.dir:
        for n in CRASH_FILES:
            p = os.path.join(a.dir, n)
            if os.path.isfile(p):
                with open(p, 'rb') as f:
                    logs[n] = f.read().decode(errors='replace')
    else:
        c = console(a)
        for n in CRASH_FILES:
            d = _fetch(c, f'{LOG_DIR}/{n}')
            if d is not None:
                logs[n] = d.decode(errors='replace')
        if a.save:
            os.makedirs(a.save, exist_ok=True)
            for n, t in logs.items():
                with open(os.path.join(a.save, n), 'w', encoding='utf-8', newline='') as f:
                    f.write(t)
    st = None
    if c:
        try:
            st = c.json('GET', '/v1/status')
        except SystemExit:
            st = None
    since = parse_since(a.since)
    app_elfs = {}
    for spec in a.app_elf or []:
        k, _, v = spec.rpartition('=')
        app_elfs[k or '*'] = v
    syms = {}

    def sym_for(path):
        if path and path not in syms:
            syms[path] = Symbolizer(path)
        return syms.get(path)

    def app_sym(app_id, ver=None):
        p = app_elfs.get(app_id) or app_elfs.get('*')
        if p:
            return sym_for(p), ''
        if not c or not app_id:
            return None, ' (no ELF: --app-elf ID=PATH)'
        note = ''
        cache = _app_elf_cache(app_id, ver if ver is not None else 'x')
        if not os.path.isfile(cache):
            data = None
            for root in ('card:/pinstant/games', 'sys:/pinstant/games', 'sys:/system/apps', 'sys:/apps'):
                data = _fetch(c, f'{root}/{app_id}/game.elf')
                if data:
                    m = _fetch(c, f'{root}/{app_id}/manifest.json')
                    try:
                        iv = json.loads(m).get('version') if m else None
                    except ValueError:
                        iv = None
                    if ver is not None and iv is not None and iv != ver:
                        note = f' (installed ELF is v{iv}, the hang was v{ver}: names may be off)'
                    break
            if not data:
                return None, ' (ELF not found on the console: --app-elf ID=PATH)'
            with open(cache, 'wb') as f:
                f.write(data)
        return sym_for(cache), note

    def name(pc, app_id=None, ver=None, ksym=None):
        where, base, slot = addr_where(pc)
        if where == 'app':
            s, note = app_sym(app_id, ver)
            return f'{app_id or slot}+0x{pc - base:x}' + (f' {s(pc - base)}' if s else '') + note
        return 'kernel' + (f' {ksym(pc)}' if ksym else '')

    # ---- the last crash
    crash = parse_crash_log(logs['last-crash.log']) if 'last-crash.log' in logs else None
    prev = parse_crash_log(logs['previous.log']) if 'previous.log' in logs else None
    kelf = a.kernel_elf
    print('== last crash ' + '=' * 58)
    if not crash:
        print('no last-crash.log: no crash or hang reset since the logs were cleared')
    else:
        same = prev is not None and prev['lines'][1:] == crash['lines'][1:]
        when = None
        if same and st and st.get('utc') and st.get('uptime_ms') is not None:
            import datetime as dt
            boot = dt.datetime.fromisoformat(st['utc'].replace('Z', '+00:00')).timestamp() - st['uptime_ms'] / 1000
            when = boot - 11            # the panic screen waits 10 s, then the reset
        if since and when and when < since:
            print(f'last crash ~{fmt_time(when)} is before --since')
        else:
            print(crash['header'].lstrip('# ') or '(no header)')
            print('when:    ' + (f'~{fmt_time(when)} (the boot before this one)' if when else
                                 'the boot before this one' if same else
                                 'an earlier boot (time not recorded; the previous boot ended normally)'
                                 if prev else 'not recorded'))
            print(f'kernel:  built {crash["build"] or "?"}', end='')
            if not kelf and crash['build']:
                kelf = find_kernel_elf(crash['build'], kernel_search_roots(a))
            mismatch = ''
            if kelf and a.kernel_elf and crash['build']:
                try:
                    with open(kelf, 'rb') as f:
                        if ('pinstant ' + crash['build']).encode() not in f.read():
                            mismatch = '  (NOT this build: names may be wrong)'
                except OSError:
                    pass
            print(f' -> {kelf}{mismatch}' if kelf else ' (no matching kernel8.elf found: --kernel-elf PATH / --kernel-search DIR)')
            ks = sym_for(kelf) if kelf else None
            front, alive = front_programs(crash['lines'][:crash['exc_at'] or len(crash['lines'])])
            print(f'front:   {front or "?"}' + (f'   (loaded: {", ".join(alive)})' if alive else ''))
            e = crash['exc']
            if e:
                ty = e['type']
                print(f'type:    {ty} = {EXC_KIND[ty % 4]} exception from {EXC_FROM[ty // 4 % 4]}')
                if 'esr' in e:
                    print(f'ESR:     0x{e["esr"]:x}  {esr_decode(e["esr"])}')
                for k in ('elr', 'far'):
                    if k in e:
                        v = e[k]
                        extra = ''
                        if k == 'elr' or addr_where(v)[0] == 'app':
                            extra = '  ' + name(v, front if addr_where(v)[0] == 'app' else None, None, ks)
                        if k == 'far' and v < 0x10000:
                            extra += '  (near NULL: a NULL pointer + offset)'
                        print(f'{k.upper()}:     0x{v:x}{extra}')
                if e.get('elr', 1 << 20) < 0x80000:
                    print('         ELR below the kernel image (0x80000): a call through a NULL / garbage function pointer')
                body = [ln for ln in crash['lines'][1:crash['exc_at']] if ln.strip()]
            else:
                print('no "!! EXCEPTION" block: a hang or reset (watchdog / reset line), not a CPU exception')
                body = [ln for ln in crash['lines'][1:] if ln.strip()]
            v3d = [ln for ln in crash['lines'] if ('v3d' in ln.lower() or ln.startswith(('pgl:', 'gpu:')))
                   and any(w in ln.lower() for w in ('err', 'fail', 'fault', 'timeout', 'time out', 'hang', 'reset', 'out of', 'stuck', 'lost'))]
            print(f'--- last {min(a.lines, len(body))} log lines before it ---')
            for ln in body[-a.lines:]:
                print('  ' + ln)
            print('--- V3D / GPU errors ---' if v3d else 'V3D / GPU errors: none')
            for ln in v3d[-20:]:
                print('  ' + ln)
        if prev and not same:
            print(f'previous boot: {prev["header"].lstrip("# ")}')

    # ---- hangs
    hangs = parse_hangs(logs.get('app-hangs.log', ''))
    if since:
        hangs = [h for h in hangs if h['t'] >= since]
    print()
    print(f'== app hangs: {len(hangs)}' + (' since ' + fmt_time(since) if since else '') + ' ' + '=' * 40)
    run_kelf = None
    if any(h['where'] == 'kernel' for h in hangs):
        rb = (st or {}).get('kernel', {}).get('build')
        run_kelf = a.kernel_elf or (find_kernel_elf(rb, kernel_search_roots(a)) if rb else None)
    rks = sym_for(run_kelf) if run_kelf else None
    groups = {}
    for h in hangs:
        groups.setdefault(h['id'], []).append(h)
    import collections
    for app_id, hs in sorted(groups.items(), key=lambda kv: (-len(kv[1]), kv[0])):
        last = max(hs, key=lambda h: h['t'])
        vers = sorted({h['ver'] for h in hs})
        print(f'{app_id}  x{len(hs)}  (v{",".join(map(str, vers))}, {last["kind"]})  last {fmt_time(last["t"])}: {last["outcome"]}')
        fns = collections.Counter()
        ex = {}
        for h in hs:
            if h['where'] == 'kernel':
                fn = 'kernel ' + (rks(h['pc']).split(' (')[0].split('+0x')[0] if rks else hex(h['pc']))
            else:
                where, base, _ = addr_where(h['pc'])
                s, note = app_sym(app_id, h['ver'])
                fn = (s(h['pc'] - base).split(' (')[0].split('+0x')[0] if s else f'+0x{h["pc"] - base:x}')
                if note:
                    ex.setdefault('_note', note)
            fns[fn] += 1
            ex.setdefault(fn, h['pc'])
        for fn, n in fns.most_common(5):
            print(f'    {n:>3}x  {fn}  (e.g. pc 0x{ex[fn]:x})')
        if ex.get('_note'):
            print('         ' + ex['_note'].strip())
    if hangs and rks is None and any(h['where'] == 'kernel' for h in hangs):
        print('(kernel PCs not named: no kernel8.elf of the running build found; --kernel-elf PATH)')
    elif rks is not None:
        print(f'(kernel PCs named with the running kernel {run_kelf}; older hangs may have run another build)')
    if 'app-hang.log' in logs:
        hd = dict(ln.split(': ', 1) for ln in logs['app-hang.log'].splitlines()[1:12] if ': ' in ln)
        if hd.get('pc'):
            pc = int(hd['pc'].split()[0], 16)
            lr = int(hd.get('lr', '0').split()[0], 16)
            ver = int(hd['version']) if hd.get('version', '').isdigit() else None
            print(f'last hang detail (app-hang.log): {hd.get("app")} v{hd.get("version")}, {hd.get("silent_ms")} ms silent')
            print(f'    pc {name(pc, hd.get("app"), ver, rks)}')
            if lr:
                print(f'    lr {name(lr, hd.get("app"), ver, rks)}')

    # ---- clear
    if a.clear:
        if not c:
            print('\n--clear: only with a console (not --dir)')
            return
        print()
        for n in CRASH_FILES:
            if n not in logs:
                continue
            try:
                c.json('DELETE', '/v1/fs/file?path=' + q(f'{LOG_DIR}/{n}'))
                print(f'cleared {LOG_DIR}/{n}')
            except SystemExit as e:
                print(f'not cleared: this kernel refused to delete {n} ({e}); skipped')
                break


class _Parser(argparse.ArgumentParser):
    """Argument errors are loud: on stdout and stderr (agents often keep only
    one of them), exit status 2."""
    def error(self, message):
        msg = f'pinctl: ERROR: {message}\n{self.format_usage()}'
        print(msg, file=sys.stdout, flush=True)
        print(msg, file=sys.stderr, flush=True)
        raise SystemExit(2)


def main(argv=None):
    p = _Parser(prog='pinctl', description='Pinstant console remote tools')
    p.add_argument('--host', help='console address (default: pinstant.local via mDNS, or $PINCTL_HOST)')
    p.add_argument('--token', help='bearer token (default: saved by "pinctl pair", or $PINCTL_TOKEN)')
    p.add_argument('--timeout', type=float, default=30)
    p.add_argument('--rate', type=int, default=0, metavar='KB/s',
                   help='limit upload speed (only for consoles with kernels before 2026-12-05 that stall on big uploads)')
    sp = p.add_subparsers(dest='cmd', required=True)

    def add(name, fn, *aliases):
        s = sp.add_parser(name, aliases=list(aliases))
        s.set_defaults(fn=fn)
        return s
    def cmd_pc(args):
        import pc64
        pc64.run(args)
    def cmd_cart(args):
        import carts
        carts.run(args, console)
    s = add('cart', cmd_cart)
    s.add_argument('action', choices=('list','install','launch','run','uninstall','home','status','reload','gpu','audio'))
    s.add_argument('target', nargs='?', help='signed .pcart or Store .tar.zst for install/run, game id for launch/uninstall')
    s.add_argument('--pc',action='store_true',help='use authenticated PC64 transport')
    s.add_argument('--key',help='paired PC64 LAN key')
    s = add('pc', cmd_pc)
    s.add_argument('action', choices=('status','deploy','confirm','revert'))
    s.add_argument('image', nargs='?')
    s.add_argument('--port', type=int, default=7801)
    s.add_argument('--key', help='path to a paired private PC key')
    s.add_argument('--trial', action='store_true', help='leave candidate in memory until explicitly confirmed')
    add('hello', cmd_hello)
    s = add('pair', cmd_pair); s.add_argument('target', nargs='?', help='ip[:port] shown in Settings')
    s.add_argument('--name'); s.add_argument('--code')
    s = add('status', cmd_status)
    s.add_argument('--brief', action='store_true', help='only the one-line "who is using it" summary')
    s = add('audio-filter', cmd_audio_filter)
    s.add_argument('--mode', choices=['open', 'muffled', 'closed'], help='state of the game (or the program in front)')
    s.add_argument('--ramp', type=int, help='ramp of this change, ms (default: the console default)')
    s.add_argument('--slot', type=int, help='program slot instead of the game')
    s.add_argument('--hz', type=int, help='muffled cutoff, 60..8000 Hz (live, not stored)')
    s.add_argument('--db', type=int, help='muffled attenuation, dB (live, not stored)')
    s.add_argument('--default-ramp', type=int, help='default ramp, ms')
    s.add_argument('--exempt', type=int, choices=[0, 1], help='set or clear the exemption flag')
    s.add_argument('--bench', type=int, help='time the filter on the console over this many frames')
    s = add('perf', cmd_perf); s.add_argument('-w', '--watch', action='store_true'); s.add_argument('--json', action='store_true', help='Print complete performance JSON; watch mode emits one object per line')
    s = add('logs', cmd_logs); s.add_argument('-f', '--follow', action='store_true')
    s.add_argument('--all', action='store_true', help='whole log ring, not just what is new')
    s.add_argument('--previous', action='store_true',
                   help="the previous boot's log (after a crash, hang or reboot)")
    s = add('burst', cmd_burst)          # a run of frames at the console's own flips: arm, then get
    s.add_argument('action', choices=('arm', 'status', 'get', 'drop'))
    s.add_argument('out', nargs='?', default='burst'); s.add_argument('--prefix', default='f')
    s.add_argument('--frames', type=int, default=30); s.add_argument('--every', type=int, default=1)
    s.add_argument('--scale', type=int, default=4, choices=(2, 3, 4, 6, 8))
    s.add_argument('--front', action='store_true', help='start at the first flip after the program in front changes')
    s = add('crashes', cmd_crashes, 'crash')
    s.add_argument('--since', help='only hangs (and a crash) after this: unix seconds, 2026-12-06[T12:00], or 30m / 12h / 3d')
    s.add_argument('--clear', action='store_true', help='then delete the crash and hang logs (skipped if the kernel refuses)')
    s.add_argument('--kernel-elf', help='kernel8.elf to name kernel addresses (default: a local one whose banner matches the log)')
    s.add_argument('--kernel-search', action='append', metavar='DIR',
                   help='where to look for kernel8.elf builds (repeatable; also $PINCTL_KERNEL_SEARCH)')
    s.add_argument('--app-elf', action='append', metavar='ID=ELF',
                   help='a local game.elf for app addresses (default: fetched from the console)')
    s.add_argument('--lines', type=int, default=30, help='log lines shown before the crash')
    s.add_argument('--dir', help='read saved logs from this folder instead of the console')
    s.add_argument('--save', metavar='DIR', help='also save the fetched logs here')
    s = add('shot', cmd_shot, 'screenshot'); s.add_argument('out', nargs='?', default='shot.png')
    s.add_argument('--scale', type=int, default=1, choices=[1, 2, 4])
    s.add_argument('--plane', type=int, metavar='N',
                   help='one HVS plane only (0 = main, see --list); default: every plane composited')
    s.add_argument('--list', action='store_true', help='list the planes on screen')
    for name, pad in (('key', False), ('pad', True)):
        s = add(name, lambda a, pad=pad: cmd_key(a, pad)); s.add_argument('name')
        g = s.add_mutually_exclusive_group(); g.add_argument('--down', action='store_true'); g.add_argument('--up', action='store_true')
        s.add_argument('--hold', type=int, default=80, help='tap length in ms')
        if not pad:
            s.add_argument('--mods', help='ctrl,shift,alt,gui')
        else:   # a real virtual pad on the console (button hints follow --kind)
            s.add_argument('value', nargs='?', type=int, help='axis position (name lx|ly|rx|ry: -32768..32767, lt|rt: 0..32767)')
            s.add_argument('--kind', choices=['xboxone', 'xbox360', 'ps4', 'ps5', 'switch', 'generic'],
                           help='controller type (default: keep the current one, xboxone at first)')
    add('release', cmd_release)
    s = add('pointer', cmd_pointer); s.add_argument('state', choices=['on', 'off'])
    s = add('mouse', cmd_mouse); s.add_argument('what', choices=['move', 'click', 'down', 'up', 'wheel'])
    s.add_argument('args', nargs='*')
    s = add('deploy-os', cmd_deploy_os); s.add_argument('image')
    s.add_argument('--direct', action='store_true', help='write os/current and reboot normally (no fallback)')
    s.add_argument('--no-reboot', action='store_true'); s.add_argument('--wait', action='store_true')
    s.add_argument('--no-save', action='store_true',
                   help='reset at once: a game that is open or held in memory is not saved first (for a wedged console)')
    s.add_argument('--image', dest='image_mode', action='store_true',
                   help='boot.img A/B: send a boot.img (or build one around kernel8.img) as tryboot.img')
    s.add_argument('--firmware', help='Pi firmware folder for building the boot.img (default: the console project\'s)')
    s = add('deploy-shell', cmd_deploy_shell); s.add_argument('pkg')
    s.add_argument('--no-reboot', action='store_true', help='stage it only: it installs at the next restart')
    s = add('deploy-app', cmd_deploy_app); s.add_argument('pkg')
    s = add('launch', cmd_launch); s.add_argument('id')
    s.add_argument('--defer', action='store_true', help='use the legacy launch queue instead of direct debug launch')
    s = add('ui', cmd_ui); s.add_argument('target', nargs='?'); s.add_argument('id', nargs='?')
    s.add_argument('--list', action='store_true', help='list navigation targets without contacting a console')
    s = add('ls', cmd_ls); s.add_argument('path', nargs='?', default='sys:/')
    s = add('get', cmd_get); s.add_argument('remote'); s.add_argument('local', nargs='?', help='file, or - for stdout')
    s.add_argument('--force', action='store_true', help='allow system/remote.json and system/stores.json')
    s = add('put', cmd_put); s.add_argument('local'); s.add_argument('remote')
    s = add('rm', cmd_rm); s.add_argument('remote')
    s = add('mkdir', cmd_mkdir); s.add_argument('remote')
    s = add('reboot', cmd_reboot); s.add_argument('--tryboot', action='store_true'); s.add_argument('--wait', action='store_true')
    s.add_argument('--no-save', action='store_true',
                   help='reset at once: a game that is open or held in memory is not saved first (for a wedged console)')
    s = add('udpburst', cmd_udpburst); s.add_argument('--count', type=int, default=400)
    s.add_argument('--size', type=int, default=1400); s.add_argument('--port', type=int, default=5999)
    s.add_argument('--depth', type=int, default=0, help='socket queue (default: the kernel default)')
    s.add_argument('--mode', choices=['frame', 'spin'], default='frame',
                   help='frame: the console reads once per frame; spin: it polls continuously')
    s.add_argument('--bursts', type=int, default=1); s.add_argument('--gap', type=int, default=200, help='ms between bursts')
    s.add_argument('--json', action='store_true')
    s = add('lock', cmd_lock); s.add_argument('--owner', '--name', dest='owner',
                                              help='who holds it, may contain spaces (default: $PINCTL_OWNER or the user name)')
    s.add_argument('--status', action='store_true', help='show the holder, take nothing')
    s.add_argument('--wait', type=float, nargs='?', const=60, default=0, metavar='MIN',
                   help='queue: keep trying for MIN minutes (default 60 if MIN is left out)')
    s = add('unlock', cmd_unlock); s.add_argument('--owner', '--name', dest='owner'); s.add_argument('--force', action='store_true')
    add('tokens', cmd_tokens)
    s = add('view', cmd_view); s.add_argument('--json', action='store_true')
    s = add('revoke', cmd_revoke); s.add_argument('id')
    a = p.parse_args(argv)
    try:
        a.fn(a)
    except (ConnectionError, socket.timeout, OSError) as e:
        raise SystemExit(f'pinctl: {e}')


if __name__ == '__main__':
    main()
