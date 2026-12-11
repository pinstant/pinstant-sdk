#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The Pinstant SDK authors
"""Host tests for the store bridge (runtime/libpinbridge, tools/pinbridge).

    python tests/host/run_bridge_tests.py [--live]

1. C unit tests of the guards (tests/host/test_bridge.c).
2. The host API guards, end to end, with the test-only probe bridge and a
   local HTTP server.
3. The folder bridge: package contents, the manifest template.
4. Store-contract conformance: the recorded client requests
   (tests/host/bridge/client_requests.json) against the folder bridge.
5. The real installer: libpinsys (tests/host/test_pinsys.c) adds the bridge
   as a store over `pin bridge serve`, installs an item and records its origin.
--live adds the Homebrew Hub and PICO-8 GitHub bridges against the live
sites (catalogue pages and one open-licensed entry each).

Needs: host clang (Windows), Python `zstandard`. Nothing is written outside
a temporary folder.
"""
import hashlib, json, os, re, shutil, socket, subprocess, sys, tempfile, threading, time, urllib.parse
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

SDK = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
H = os.path.join(SDK, 'tests', 'host')
sys.path.insert(0, os.path.join(SDK, 'tools', 'pinbridge'))
import hostbuild   # noqa: E402
import pinbridge   # noqa: E402

fails = 0


def check(cond, what):
    global fails
    print(('  ok   ' if cond else '  FAIL ') + what)
    if not cond:
        fails += 1
    return cond


def free_port():
    s = socket.socket()
    s.bind(('127.0.0.1', 0))
    p = s.getsockname()[1]
    s.close()
    return p


# ---------------------------------------------------------------- a source
class Source(BaseHTTPRequestHandler):
    """A stand-in for a bridge's source site."""
    protocol_version = 'HTTP/1.1'
    port = 0

    def do_GET(self):
        def send(code, body=b'', headers=()):
            self.send_response(code)
            for k, v in headers:
                self.send_header(k, v)
            self.send_header('Content-Length', str(len(body)))
            self.end_headers()
            self.wfile.write(body)
        p = self.path
        if p == '/ok':
            send(200, b'hello')
        elif p == '/rom':
            send(200, b'NES\x1a' + bytes(range(256)) * 64)
        elif p == '/big':
            send(200, b'x' * (3 << 20))
        elif p == '/bigchunked':
            self.send_response(200)
            self.send_header('Transfer-Encoding', 'chunked')
            self.end_headers()
            try:
                for _ in range(48):
                    self.wfile.write(b'10000\r\n' + b'y' * 65536 + b'\r\n')
                self.wfile.write(b'0\r\n\r\n')
            except OSError:
                pass
        elif p == '/to-undeclared':
            send(302, headers=[('Location', f'http://localhost:{self.port}/ok')])
        elif p == '/to-relative':
            send(302, headers=[('Location', '/ok')])
        elif p == '/to-file':
            send(302, headers=[('Location', 'file:///etc/passwd')])
        elif p == '/loop':
            send(302, headers=[('Location', '/loop')])
        else:
            send(404, b'no')

    def do_HEAD(self):
        n = 4 + 256 * 64 if self.path == '/rom' else 0
        self.send_response(200 if n else 404)
        self.send_header('Content-Length', str(n))
        self.end_headers()

    def log_message(self, *a):
        pass


class Quiet(ThreadingHTTPServer):
    def handle_error(self, request, client_address):     # the bridge drops refused connections: expected
        pass


def start_source():
    port = free_port()
    Source.port = port
    srv = Quiet(('127.0.0.1', port), Source)
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    return srv, port


# ------------------------------------------------------------------- probes
def probe_tests(tmp):
    print('2. host API guards (probe bridge, local source)')
    srv, port = start_source()
    games = os.path.join(tmp, 'games')
    os.makedirs(os.path.join(games, 'sub'))
    open(os.path.join(tmp, 'secret.txt'), 'w').write('outside the approved folder')
    open(os.path.join(games, 'a.nes'), 'wb').write(b'NES\x1a' + b'\0' * 100)
    open(os.path.join(games, 'big.bin'), 'wb').write(b'z' * (2 << 20))
    w = pinbridge.Work(os.path.join(H, 'bridge', 'probe'), os.path.join(tmp, 'probe-card'), [f'games={games}'])
    U = ['--unsafe-private']                 # the manifest declares 127.0.0.1: a test source

    def cmd(q, opts=U):
        st, h, body, log = w.request('/api/v1/games?per_page=100&q=' + urllib.parse.quote(q) + '&category=&creator=', options=opts)
        return st, body, log

    def refused(q, needle, what):
        st, body, log = cmd(q)
        check(st == 200 and 'REFUSED' in log and needle in log, what + ('' if needle in log else f'  [{log.strip()[-160:]}]'))

    base = f'http://127.0.0.1:{port}'
    st, body, log = cmd(f'get {base}/ok')
    check('get OK 200 5' in log, 'http.get to the declared host works')
    refused(f'get http://localhost:{port}/ok', 'not in the bridge', 'http.get to an undeclared host is refused')
    refused(f'get {base}/to-undeclared', 'redirect refused', 'a redirect to an undeclared host is refused')
    refused(f'get {base}/to-file', 'redirect refused', 'a redirect to file:// is refused')
    refused(f'get {base}/loop', 'too many redirects', 'a redirect loop ends')
    st, body, log = cmd(f'head {base}/rom')
    check('head OK 200 16388' in log, 'http.head gives the size without the body' + ('' if 'head OK' in log else f'  [{log.strip()[-160:]}]'))
    refused(f'head http://localhost:{port}/rom', 'not in the bridge', 'http.head to an undeclared host is refused')
    st, body, log = cmd(f'get {base}/to-relative')
    check('get OK 200 5' in log, 'a redirect inside the declared host is followed')
    refused(f'get {base}/big', 'larger than the limit', 'a response over the size limit is refused (Content-Length)')
    refused(f'get {base}/bigchunked', 'larger than the limit', 'a response over the size limit is cut off (chunked, no length)')
    st, body, log = cmd(f'get {base}/ok', opts=[])
    check(st == 0 and 'not a public host' in log, 'without the tests-only switch the same bridge does not open (an address as a host)')
    st, body, log = cmd(f'get {base}/ok', opts=U + ['--no-net'])
    check('REFUSED' in log and 'no network' in log, 'a bridge without network access cannot fetch')

    refused('read games|../secret.txt', 'stay inside', 'files.read: ".." out of the approved folder is refused')
    refused('read games|sub/../../secret.txt', 'stay inside', 'files.read: ".." in the middle is refused')
    refused('read games|' + os.path.join(tmp, 'secret.txt').replace('\\', '/'), 'stay inside', 'files.read: an absolute path is refused')
    refused('read games|..\\secret.txt', 'stay inside', 'files.read: a backslash path is refused')
    refused('ls games|..', 'stay inside', 'files.list: ".." is refused')
    refused('read other|a.nes', 'not in the bridge', 'files.read: an undeclared folder is refused')
    refused('read unapproved|a.nes', 'not been approved', 'files.read: a declared folder the user did not approve is refused')
    refused('read games|big.bin', 'larger than the limit', 'files.read: a file over 1 MiB is refused')
    st, body, log = cmd('read games|a.nes')
    check('read OK 104' in log, 'files.read inside the approved folder works')
    st, body, log = cmd('ls games|')
    check('ls OK 3' in log, 'files.list inside the approved folder works')
    refused('cacheput 300000', '256 KiB', 'cache.put: a value over 256 KiB is refused')
    st, body, log = cmd('cacheput 1000')
    check('cacheput OK true' in log and 'cacheget OK 1000' in log, 'cache.put / cache.get round trip')

    t0 = time.time()
    st, body, log = cmd('loop')
    check(st == 504 and time.time() - t0 < 15, 'a script that never returns is stopped (504)')
    st, body, log = cmd('mem')
    check(st in (502, 504) and b'bridge_error' in body, 'a script that eats memory is stopped')
    st, body, log = cmd('err')
    check(st == 502 and b'deliberate failure' in body, 'a script error becomes a 502 with the message')
    st, body, log = cmd('globals')
    check('globals 0 nil' in log, 'the script has no io, os, debug, package, require, dofile, loadfile, coroutine, string.dump')
    st, body, log = cmd('json {"a":[1,2,{"b":null}],"c":"\\u00e9\\ud83d\\ude00"}')
    check('json OK {' in log, 'json.decode / json.encode round trip')
    st, body, log = cmd('json ' + '[' * 200)
    check('REFUSED' in log and 'deeply' in log, 'json.decode: deep nesting is refused, not a crash')

    # long host calls are sliced: with the shell's 1 ms budget no poll runs long
    os.makedirs(os.path.join(games, 'many'))
    for i in range(3000):
        open(os.path.join(games, 'many', f'file-{i:04d}.nes'), 'wb').close()
    open(os.path.join(games, 'one-mib.bin'), 'wb').write(b'q' * (1 << 20))
    print('    longest single poll with a 1 ms script budget (this PC):')
    for q, want, what in (('bigjson 1500000', 'bigjson OK', 'json.decode of 1.5 MB (many small values)'),
                          ('bigstr 1900000', 'bigstr OK long', 'json.decode of one 1.9 MB string'),
                          ('biglist', 'biglist OK 3000', 'files.list of 3,000 entries'),
                          ('bigread', 'bigread OK 1048576', 'files.read of 1 MiB')):
        st, body, log = cmd(q, opts=U + ['--poll-ms', '1'])
        m = re.search(r'longest poll (\d+) us', log)
        us = int(m.group(1)) if m else -1
        print(f'      {what}: {us} us')
        check(want in log and 0 <= us < 12000, f'{what} is spread over polls (longest {us} us)' + ('' if want in log else f'  [{log.strip()[-200:]}]'))

    st, body, log = cmd('items')
    g = json.loads(body)['games'] if st == 200 else []
    check(len(g) == 1 and g[0]['id'] == 'bridged.probe.good', 'bad items are dropped (bad id, undeclared format, no title, not a table, metatable trap)')
    check(len(g) == 1 and g[0]['icon_url'] == 'http://127.0.0.1/a.png' and g[0]['card_url'] is None, 'art on an undeclared host is dropped from the answer')
    check(log.count('dropped') == 5, 'each dropped item is logged with a reason')

    def fetch(item):
        st, h, body, log = w.request(f'/api/v1/games/bridged.probe.{item}?prepare=1', options=U)
        return st, body, log

    for item, needle, what in (('elf', 'file names must be', 'pkg: adding game.elf is refused'),
                               ('manifest', 'file names must be', 'pkg: adding manifest.json is refused'),
                               ('trav', 'stay inside', 'pkg: a source path with ".." is refused'),
                               ('unapproved', 'not been approved', 'pkg: an unapproved folder is refused'),
                               ('undeclared', 'not in the bridge', 'pkg: an undeclared folder is refused'),
                               ('big', 'larger than', "pkg: a file over the bridge's item limit is refused"),
                               ('urlbig', 'larger than', "pkg: a download over the bridge's item limit is refused")):
        if item == 'urlbig':
            cmd(f'cacheput {port}')
            open(os.path.join(w.cache, 'kv', 'placeholder'), 'w').close()
            _put_port(w, port)
        st, body, log = fetch(item)
        check('add REFUSED' in log and needle in log and st == 200, what)
    st, body, log = fetch('none')
    check(st == 502 and b'no content file' in body, 'fetch() that adds nothing is an error')
    _put_port(w, port)
    st, body, log = fetch('url')
    d = json.loads(body) if st == 200 else {}
    ok = bool(d.get('full'))
    if ok:
        names, man, files = pinbridge.read_package(os.path.join(w.cache, 'pkg', os.path.basename(d['full']['url'])))
        ok = files.get('content/dl.nes') == b'NES\x1a' + bytes(range(256)) * 64
    check(ok, 'pkg:add_url streams a download into the package, byte for byte')
    srv.shutdown()

    print('3. the package template')
    st, body, log = fetch('good')
    d = json.loads(body) if st == 200 else {}
    if check(bool(d.get('full')), 'an item whose script tried to set entry / permissions / type still builds'):
        pkg = os.path.join(w.cache, 'pkg', os.path.basename(d['full']['url']))
        probs, man, names = pinbridge.verify_package(pkg, d['full']['sha256'], d['full']['size'])
        check(not probs, 'the package verifies (manifest first, sorted, sizes and hashes)' + (': ' + '; '.join(probs) if probs else ''))
        check('entry' not in man and 'permissions' not in man and man['type'] == 'game' and 'sdk_api' not in man,
              'its manifest has no entry and no permissions, and its type is "game"')
        check(man['id'] == 'bridged.probe.good' and man['bridge']['id'] == 'org.pinstant.test.bridge.probe', 'its id carries the bridge prefix and it names its bridge')
    licence_tests(w, U)


def licence_tests(w, U):
    print('3b. licence details and links')
    st, h, body, log = w.request('/api/v1/games/bridged.probe.good', options=U)
    d = json.loads(body) if st == 200 else {}
    check(d.get('license_note', 1) is None and d.get('copyright', 1) is None and d.get('third_party') == [] and d.get('links') == []
          and d.get('license_text_size') == 0 and 'license_text' not in d, 'an item without licence details: null / [] / 0 in the store detail')
    st, h, body, log = w.request('/api/v1/games/bridged.probe.lic', options=U)
    d = json.loads(body) if st == 200 else {}
    links = [(x['type'], x['url'], x.get('label')) for x in d.get('links', [])]
    check(links == [('website', 'https://example.org/lic', None), ('website', 'https://example.org/home', None),
                    ('source', 'https://example.org/src', 'Source code'), ('other', 'https://example.org/other', None)],
          'links: home first as "website", "homepage" becomes "website", unknown types "other"; plain http, over-long and repeated links left out' + ('' if links else f'  [{st} {body[:200]}]'))
    check(d.get('license') == 'CC-BY-NC-SA-4.0' and d.get('license_note') == 'The music is not covered.\nAsk the author.'
          and d.get('copyright') == '(c) 2026 Probe Author second line', 'license, license_note (lines kept) and copyright (one line) are passed on')
    tp = d.get('third_party', [])
    check(tp == [{'name': 'Lib', 'license': 'MIT', 'version': '1.2', 'copyright': '(c) Lib people', 'url': 'https://lib.example.org', 'note': 'n'},
                 {'name': 'Bare', 'license': None}], f'third_party: complete parts kept, a part without a name left out  [{tp}]')
    check(d.get('license_text_size') == len('Licence text\nline two') and 'license_text' not in d, 'the licence text is announced by size only')
    st, h, body, log = w.request('/api/v1/games/bridged.probe.lic?license_text=1', options=U)
    d = json.loads(body) if st == 200 else {}
    check(d.get('license_text') == 'Licence text\nline two', 'and sent with ?license_text=1')
    st, h, body, log = w.request('/api/v1/games/bridged.probe.lic?prepare=1', options=U)
    d = json.loads(body) if st == 200 else {}
    if check(bool(d.get('full')), 'an item with licence details builds'):
        pkg = os.path.join(w.cache, 'pkg', os.path.basename(d['full']['url']))
        probs, man, names = pinbridge.verify_package(pkg, d['full']['sha256'], d['full']['size'])
        check(not probs and man.get('license_note') and man.get('copyright') and len(man.get('third_party', [])) == 2
              and [x['type'] for x in man.get('links', [])] == ['website', 'website', 'source', 'other'] and 'license_text' not in man,
              'its manifest carries license_note, copyright, third_party and links (the text stays with the store)' + (': ' + '; '.join(probs) if probs else ''))


def _put_port(w, port):
    """The probe script reads the source's port from its cache (key "port")."""
    kv = os.path.join(w.cache, 'kv')
    os.makedirs(kv, exist_ok=True)
    open(os.path.join(kv, hashlib.sha256(b'port').hexdigest()[:32]), 'w').write(str(port))


# ------------------------------------------------------------- conformance
def make_games(tmp):
    games = os.path.join(tmp, 'folder-games')
    os.makedirs(games)
    open(os.path.join(games, 'Alpha Test.nes'), 'wb').write(b'NES\x1a\x01\x01' + bytes(10) + bytes(range(256)) * 96)
    open(os.path.join(games, 'beta_test.gb'), 'wb').write(bytes((i * 7) & 255 for i in range(32768)))
    open(os.path.join(games, 'Gamma (v2).gba'), 'wb').write(bytes((i * 13 + 5) & 255 for i in range(200000)))
    open(os.path.join(games, 'readme.txt'), 'w').write('not a game')
    return games


def conformance(tmp, games):
    print('4. store contract: the recorded client requests against the folder bridge')
    w = pinbridge.Work(os.path.join(SDK, 'apps', 'bridges', 'folder'), os.path.join(tmp, 'folder-card'), [f'games={games}'])
    spec = json.load(open(os.path.join(H, 'bridge', 'client_requests.json'), encoding='utf-8'))
    ctx = {}
    for rq in spec['requests']:
        path = rq['path']
        for k, v in ctx.items():
            path = path.replace('{' + k + '}', str(v))
        if '{' in path:
            check(False, f'{rq["path"]}: an earlier request did not provide what this one needs')
            continue
        rng = tuple(rq['range']) if 'range' in rq else None
        st, h, body, log = w.request(path, rng=rng, options=['--no-net'])
        ok = st == rq['status']
        js = None
        if ok and not rq.get('file'):
            try:
                js = json.loads(body)
                ok = all(k in js for k in rq.get('keys', []))
            except ValueError:
                ok = False
        if ok and rq.get('summary'):
            g = js['games']
            need = ('id', 'title', 'latest_version', 'version_name', 'category', 'creator', 'type', 'size', 'requires', 'icon_url', 'origin')
            ok = len(g) == 3 and all(all(k in x for k in need) for x in g) and all(x['type'] == 'game' and x['requires']['format'] for x in g)
            ctx['id'], ctx['v'] = g[0]['id'], g[0]['latest_version']
        if ok and rq.get('empty'):
            ok = js['games'] == []
        if ok and rq.get('detail'):
            ok = js['full'] is None and js['origin']['store_id'] and js['id'] == ctx['id']
        if ok and rq.get('full'):
            f = js['full']
            ok = bool(f) and all(k in f for k in ('version', 'url', 'size', 'sha256')) and f['url'].startswith('/files/') and len(f['sha256']) == 64
            if ok:
                ctx['full.url'], ctx['sha'], ctx['size'] = f['url'], f['sha256'], f['size']
        if ok and rq.get('latest_is_from'):
            ok = js['latest'] == ctx['v'] and js['deltas'] == []
        if ok and rq.get('manifest'):
            names, man, files = pinbridge.read_package(os.path.join(w.cache, 'pkg', os.path.basename(ctx['full.url'])))
            # the packaged manifest, plus where it came from (as the store answers)
            packed = json.loads(files['manifest.json'])
            ok = {k: v for k, v in js.items() if k != 'origin'} == packed and 'origin' not in packed and \
                bool(js['origin']['store_id']) and js['id'] == ctx['id']
        if ok and rq.get('versions'):
            vs = js['versions']
            ok = len(vs) == 1 and vs[0]['version'] == ctx['v'] and vs[0]['status'] == 'published' and vs[0]['channel'] == 'stable' and \
                js['full'] is None
        if ok and rq.get('file'):
            if rng:
                whole = open(os.path.join(w.cache, 'pkg', os.path.basename(ctx['full.url'])), 'rb').read()
                ok = body == whole[rng[0]:] and h.get('range-start') == str(rng[0]) and h.get('total-size') == str(ctx['size'])
            else:
                ok = len(body) == ctx['size'] and hashlib.sha256(body).hexdigest() == ctx['sha'] and h.get('etag') == f'"{ctx["sha"]}"'
        check(ok, f'{rq["path"]}{" (ranged)" if rng else ""} -> {st}   [{rq["from"]}]')
    cache_tests(tmp, games)
    return w


def cache_tests(tmp, games):
    print('   the package cache is trimmed (size cap, least recently used first)')
    w = pinbridge.Work(os.path.join(SDK, 'apps', 'bridges', 'folder'), os.path.join(tmp, 'cache-card'), [f'games={games}'])
    O = ['--no-net', '--cache-max', '240000']          # gamma is 200 KB, alpha 25 KB, beta 33 KB
    lst = json.loads(w.request('/api/v1/games?per_page=100&q=&category=&creator=', options=O)[2])['games']
    ids = {g['requires']['format']: g['id'] for g in lst}
    pkgdir = os.path.join(w.cache, 'pkg')

    def prep(fmt):
        st, h, body, log = w.request(f'/api/v1/games/{ids[fmt]}?prepare=1', options=O)
        return json.loads(body)['full']['url'] if st == 200 else None

    def have():
        return sorted(f.split('-')[0].split('.')[-1] for f in os.listdir(pkgdir) if f.endswith('.tar.zst'))

    prep('gba'); a = prep('nes')
    check(have() == ['alpha', 'gamma'], 'two packages fit under the cap')
    prep('gb')
    check(have() == ['alpha', 'beta'], 'a third goes over: the least recently used one (gamma) is dropped, with its record')
    check(sorted(f for f in os.listdir(pkgdir) if f.endswith('.json')) == sorted(f[:-8] + '.json' for f in os.listdir(pkgdir) if f.endswith('.tar.zst')),
          'every kept package has its record and no record is left behind')
    w.request(a, options=O)                              # alpha is downloaded: now the most recently used
    prep('gba')
    check(have() == ['alpha', 'gamma'], 'a download counts as use: beta goes, alpha stays')
    st, h, body, log = w.request(f'/api/v1/games/{ids["gb"]}/versions/{lst[0]["latest_version"]}/manifest', options=O)
    vb = next(g['latest_version'] for g in lst if g['id'] == ids['gb'])
    st, h, body, log = w.request(f'/api/v1/games/{ids["gb"]}/versions/{vb}/manifest', options=O)
    check(st == 200, 'the manifest of a dropped package is still answered (update checks)')
    open(os.path.join(w.cache, 'spool', 'left.part'), 'wb').write(b'x' * 100) if os.path.isdir(os.path.join(w.cache, 'spool')) else os.makedirs(os.path.join(w.cache, 'spool')) or open(os.path.join(w.cache, 'spool', 'left.part'), 'wb').write(b'x')
    open(os.path.join(pkgdir, 'half.tar.zst.pin-tmp'), 'wb').write(b'x' * 100)
    w.request('/api/v1/store', options=O)
    check(not os.listdir(os.path.join(w.cache, 'spool')) and not any(f.endswith('.pin-tmp') for f in os.listdir(pkgdir)),
          'leftovers of an interrupted run are removed when the bridge opens')


# ------------------------------------------------------------ real installer
def installer(tmp, games):
    print('5. the real installer (libpinsys) against `pin bridge serve`')
    exe = os.path.join(tmp, 'pinsys_test.exe')
    srcs = [os.path.join(H, 'host_abi.c'), os.path.join(H, 'test_pinsys.c'), os.path.join(H, 'bridge', 'host_time.c')] + \
        sorted(os.path.join(SDK, 'runtime', 'libpinsys', f) for f in os.listdir(os.path.join(SDK, 'runtime', 'libpinsys')) if f.endswith('.c'))
    r = subprocess.run(['clang', '-O1', '-g', '-w', '-D_CRT_SECURE_NO_WARNINGS', '-DZSTD_DISABLE_ASM', '-DZSTD_MULTITHREAD=0',
                        '-I', os.path.join(H, 'compat'), '-I', os.path.join(SDK, 'include'), '-I', os.path.join(SDK, 'runtime', 'libpinsys')]
                       + srcs + ['-lws2_32', '-o', exe], capture_output=True, text=True)
    if not check(r.returncode == 0, 'libpinsys host test program builds (unchanged client code)'):
        print(r.stderr[-800:])
        return
    port = free_port()
    url = f'http://127.0.0.1:{port}'
    reqlog = os.path.join(tmp, 'serve.log')
    srv = subprocess.Popen([sys.executable, os.path.join(SDK, 'tools', 'pin.py'), 'bridge', 'serve', os.path.join(SDK, 'apps', 'bridges', 'folder'),
                            '--work', os.path.join(tmp, 'serve-card'), '--folder', f'games={games}', '--port', str(port),
                            '--bind', '127.0.0.1', '--host', '127.0.0.1', '--no-net'],
                           stdout=subprocess.DEVNULL, stderr=open(reqlog, 'w'))
    try:
        for _ in range(100):
            try:
                socket.create_connection(('127.0.0.1', port), timeout=0.2).close()
                break
            except OSError:
                time.sleep(0.1)
        import urllib.request
        lst = json.loads(urllib.request.urlopen(url + '/api/v1/games?per_page=100&q=&category=&creator=').read())
        gid = next(g['id'] for g in lst['games'] if g['requires']['format'] == 'nes')
        store_id = json.loads(urllib.request.urlopen(url + '/api/v1/store').read())['store_id']
        card = os.path.join(tmp, 'console-card')
        os.makedirs(os.path.join(card, 'pinstant'))
        # The default store is an address nothing listens on: it must never be asked.
        dead = f'http://127.0.0.1:{free_port()}'
        r = subprocess.run([exe, card, 'stores', dead, 'ident', url, 'add', url, 'list', 'use', '1', 'get', gid,
                            'origin', gid, 'version', gid, 'update', gid, 'uninstall', gid, 'version', gid],
                           capture_output=True, text=True, timeout=120)
        out = r.stdout
        print('    ' + out.strip().replace('\n', '\n    '))
        check(f'ident 0|{store_id}|Game files folder' in out, 'the client reads the bridge\'s store identity')
        check('add -> 1 ' in out and f'url={url}' in out, 'Add a store accepts it (plain http address)')
        ver = lst['games'][[g['id'] for g in lst['games']].index(gid)]['latest_version']
        check(f'get -> {ver} ' in out, 'the client downloads, verifies and installs the bridge-built package')
        check(f'origin {gid} -> 1 recorded=1 store_id={store_id} url={url}' in out, 'the origin record names the bridge store')
        check(f'update -> {ver} ' in out or 'update -> 0 ' in out, 'an update check finds nothing newer')
        inst = os.path.join(card, 'pinstant', 'games', gid)
        if 'uninstall -> 0' in out:
            check(not os.path.exists(inst), 'uninstall removes it again')
        # install once more and look at the files on the card
        subprocess.run([exe, card, 'stores', dead, 'use', '1', 'get', gid], capture_output=True, text=True, timeout=120)
        man = json.load(open(os.path.join(inst, 'manifest.json'), encoding='utf-8')) if os.path.exists(os.path.join(inst, 'manifest.json')) else {}
        src = open(os.path.join(games, 'Alpha Test.nes'), 'rb').read()
        content = os.path.join(inst, *man.get('content', ['?'])[0].split('/'))
        check(os.path.exists(content) and open(content, 'rb').read() == src, 'the installed content file is the source file, byte for byte')
        check('entry' not in man and 'permissions' not in man and man.get('requires', {}).get('format') == 'nes', 'the installed manifest is an engine-run game with no entry and no permissions')
        orig = os.path.join(card, 'pinstant', 'games', gid + '.origin.json')
        o = json.load(open(orig)) if os.path.exists(orig) else {}
        check(o.get('store_id') == store_id and o.get('url') == url, f'{gid}.origin.json = {o}')
    finally:
        srv.terminate()
        srv.wait()
    seen = [ln.split('"')[1] for ln in open(reqlog).read().splitlines() if '"GET ' in ln or '"HEAD ' in ln]
    print('    requests the real client made:')
    for s in seen:
        print('      ' + s)
    spec = json.load(open(os.path.join(H, 'bridge', 'client_requests.json'), encoding='utf-8'))
    recorded = {r['path'].split('?')[0].replace('{id}', gid) for r in spec['requests']}
    client = {s.split(' ')[1].split('?')[0] for s in seen if not s.split(' ')[1].startswith('/files/') and 'per_page' not in s}
    check(client <= recorded, 'every request path the real client made is in the recorded set' + ('' if client <= recorded else f': {client - recorded}'))


def live(tmp):
    print('6. Homebrew Hub, live')
    r = subprocess.run([sys.executable, os.path.join(SDK, 'tools', 'pin.py'), 'bridge', 'test', os.path.join(SDK, 'apps', 'bridges', 'homebrew-hub'),
                        '--work', os.path.join(tmp, 'hh-card'), '--item', 'pocket-dragster', '--fetch'], capture_output=True, text=True)
    print('    ' + r.stdout.strip().replace('\n', '\n    '))
    check(r.returncode == 0, 'pin bridge test (catalogue, one GPL-3.0-only entry fetched and packaged; removed with the temporary folder)')
    print('7. PICO-8 carts on GitHub, live (GitHub allows 10 searches a minute without an account)')
    r = subprocess.run([sys.executable, os.path.join(SDK, 'tools', 'pin.py'), 'bridge', 'test', os.path.join(SDK, 'apps', 'bridges', 'pico8-github'),
                        '--work', os.path.join(tmp, 'p8gh-card'), '--item', 'lunardefense-p8-1208649621', '--fetch'], capture_output=True, text=True)
    print('    ' + r.stdout.strip().replace('\n', '\n    '))
    check(r.returncode == 0 and 'content/lunardefense-p8.p8' in r.stdout, 'pin bridge test (catalogue, one MIT cart fetched and packaged; removed with the temporary folder)')


def main():
    tmp = tempfile.mkdtemp(prefix='pinbridge-test-')
    try:
        print('1. guards (C unit tests)')
        exe = hostbuild.build(os.path.join(H, 'test_bridge.c'), 'test_bridge')
        r = subprocess.run([exe], capture_output=True, text=True)
        print(r.stdout.rstrip())
        check(r.returncode == 0, 'tests/host/test_bridge.c')
        probe_tests(tmp)
        games = make_games(tmp)
        conformance(tmp, games)
        installer(tmp, games)
        if '--live' in sys.argv:
            live(tmp)
    finally:
        for root, dirs, _ in os.walk(tmp):          # folder junctions first: remove the link, never what it points at
            for d in list(dirs):
                p = os.path.join(root, d)
                if os.path.islink(p) or (hasattr(os.path, 'isjunction') and os.path.isjunction(p)):
                    os.rmdir(p)
                    dirs.remove(d)
        shutil.rmtree(tmp, ignore_errors=True)
    print('bridge tests: ' + ('all passed' if not fails else f'{fails} FAILED'))
    return 1 if fails else 0


if __name__ == '__main__':
    sys.exit(main())
