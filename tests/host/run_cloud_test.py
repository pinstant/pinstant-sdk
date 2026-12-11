#!/usr/bin/env python3
"""Host test of libpinshell's cloud suspends (pin_shell_cloud.h, PROPOSED)
against a local fake of the store's /api/v1/me/suspends
(docs/marketplace-api.md "Cloud suspends"; same rules as the console
repo's server/app/suspends.py: resumable uploads, contiguous chunks with 416
+ received, commit with If-Match / If-None-Match: * and 412 + current,
claim, delete with If-Match, Range on data).

    python tests/host/run_cloud_test.py

Also a fake of /api/v1/me/saves (the save sync a download does first, the
same rules as the console repo's server/app/saves.py: per-file revisions,
If-Match / If-None-Match: * on PUT and DELETE, 412 when they don't hold).

Faults injected: the 2nd chunk of the first upload is dropped once (the
connection closes after the body), the first download closes halfway.
Every call must carry the account token. Needs host clang.
SPDX-License-Identifier: MIT
"""
import hashlib, json, os, re, struct, subprocess, sys, tempfile, threading, time, urllib.parse
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

SDK = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
TOKEN = 'test-account-token'
CHUNK = 4 << 20
KHASH = bytes([0xA5] + list(range(1, 32)))
OTHER = bytes(32)
P = '/api/v1/me/suspends'


def snapshot(gid, created, kernel, n, seed):
    h = bytearray(512)
    h[0:8] = b'PINSUSP1'
    h[8] = 1
    h[12] = 1
    h[16:24] = struct.pack('<q', created)
    h[48:80] = kernel
    h[144:144 + len(gid)] = gid.encode()
    x = seed
    body = bytearray()
    for _ in range(n // 4):
        x = (x * 1103515245 + 12345) & 0xffffffff
        body += struct.pack('<I', x)
    return bytes(h) + bytes(body)


class S:
    lock = threading.Lock()
    revs = {}
    cur = {}          # gid -> entry (with 'data')
    ups = {}          # upload_id -> {...}
    n_up = {}         # gid -> uploads opened
    dropped_put = False
    dropped_get = False
    slow = None
    slow_sent = None
    ranges = []
    claims = {}
    bad_auth = 0
    errors = []
    saves = {}        # gid -> {path: {'rev', 'data', 'modified', 'deleted'}}
    saves_fail = set()
    save_puts = {}    # gid -> PUT count
    save_gets = {}


SV = '/api/v1/me/saves/'


def save_entry(path, f):
    return {'path': path, 'rev': f['rev'], 'sha256': hashlib.sha256(f['data']).hexdigest(), 'size': len(f['data']),
            'modified': f['modified'], 'deleted': f['deleted']}


def save_split(path):
    rest = path[len(SV):].split('?')[0]
    gid, _, fp = rest.partition('/')
    return gid, urllib.parse.unquote(fp)


def new_rev(gid):                 # per game, never repeating
    S.revs[gid] = S.revs.get(gid, 0) + 1
    return S.revs[gid]


def entry(gid):
    c = S.cur[gid]
    m = c['meta']
    return {'game_id': gid, 'rev': c['rev'], 'kind': m.get('kind'), 'size': len(c['data']),
            'sha256': hashlib.sha256(c['data']).hexdigest(), 'created': m.get('created'),
            'device': m.get('device'), 'game_version': m.get('game_version'), 'engine': m.get('engine'),
            'abi': m.get('abi'), 'meta': m, 'claimed': c.get('claimed'),
            'data_url': '%s/%s/data' % (P, gid), 'thumb_url': None, 'previous': None}


def seed():
    for gid, kern, dev, n, sd in (('org.test.beta', KHASH, 'Bedroom', 6 << 20, 7), ('org.test.gamma', OTHER, 'Bedroom', 4096, 9)):
        data = snapshot(gid, 1200, kern, n, sd)
        S.cur[gid] = {'rev': 5 if gid.endswith('beta') else 6, 'data': data, 'meta': {
            'kind': 'image', 'created': 1200, 'device': {'id': 'b3d700m', 'name': dev}, 'game_version': 1,
            'engine': None, 'abi': 1, 'kernel': kern.hex(), 'title': gid.split('.')[-1].title()}}


class H(BaseHTTPRequestHandler):
    protocol_version = 'HTTP/1.1'

    def log_message(self, *a):
        pass

    def send(self, code, obj=None, body=None, headers=()):
        b = body if body is not None else (b'' if obj is None else json.dumps(obj).encode())
        self.send_response(code)
        self.send_header('Content-Type', 'application/json' if body is None else 'application/octet-stream')
        self.send_header('Content-Length', str(len(b)))
        for k, v in headers:
            self.send_header(k, v)
        self.end_headers()
        self.wfile.write(b)

    def err(self, code, msg, cd, **extra):
        d = {'error': msg, 'code': cd}
        d.update(extra)
        self.send(code, d)

    def body(self):
        n = int(self.headers.get('Content-Length') or 0)
        return self.rfile.read(n) if n else b''

    def authed(self):
        if not (self.path.startswith('/api/v1/me/') or self.path.startswith('/test/')):
            self.err(404, 'not here', 'not_found')     # the shell's own store browsing: not this test
            return False
        if self.headers.get('Authorization') != 'Bearer ' + TOKEN:
            S.bad_auth += 1
            S.errors.append('no token: %s %s (%s)' % (self.command, self.path, self.headers.get('Authorization')))
            self.err(401, 'sign in required', 'auth_required')
            return False
        return True

    def do_GET(self):
        if not self.authed():
            return
        with S.lock:
            if self.path.startswith(SV):
                gid, fp = save_split(self.path)
                if gid in S.saves_fail:
                    return self.err(500, 'saves are down', 'internal')
                files = S.saves.get(gid, {})
                if not fp:
                    return self.send(200, [save_entry(p, f) for p, f in sorted(files.items())])
                f = files.get(fp)
                if not f or f['deleted']:
                    return self.err(404, 'no such save', 'not_found')
                S.save_gets[gid] = S.save_gets.get(gid, 0) + 1
                return self.send(200, body=f['data'])
            if self.path == P:
                return self.send(200, {'suspends': [entry(g) for g in sorted(S.cur)], 'max_bytes': 64 << 20})
            m = re.match(r'^%s/([a-z0-9.-]+)/uploads/(\w+)$' % P, self.path)
            if m:
                u = S.ups.get(m.group(2))
                if not u:
                    return self.err(404, 'no such upload', 'not_found')
                return self.send(200, {'upload_id': m.group(2), 'size': u['size'], 'received': len(u['data']),
                                       'chunk_size': CHUNK})
            m = re.match(r'^%s/([a-z0-9.-]+)/data$' % P, self.path)
            if m and m.group(1) in S.cur:
                data = S.cur[m.group(1)]['data']
                rng = self.headers.get('Range')
                if rng:
                    a = int(re.match(r'bytes=(\d+)-', rng).group(1))
                    S.ranges.append(a)
                    part = data[a:]
                    return self.send(206, body=part, headers=[('Content-Range', 'bytes %d-%d/%d' % (a, len(data) - 1, len(data)))])
                if m.group(1) == 'org.test.beta' and not S.dropped_get:
                    S.dropped_get = True                     # half, then the connection goes
                    self.send_response(200)
                    self.send_header('Content-Type', 'application/octet-stream')
                    self.send_header('Content-Length', str(len(data)))
                    self.end_headers()
                    self.wfile.write(data[:len(data) // 2])
                    self.wfile.flush()
                    self.close_connection = True
                    self.connection.close()
                    return
                if S.slow:                                   # slowly, so the console can stop it halfway
                    S.slow = False
                    self.send_response(200)
                    self.send_header('Content-Type', 'application/octet-stream')
                    self.send_header('Content-Length', str(len(data)))
                    self.end_headers()
            if S.slow is False and m and m.group(1) == 'org.test.beta' and not rng and S.slow_sent is None:
                S.slow_sent = 0
                try:
                    for k in range(0, len(data), 64 << 10):
                        self.wfile.write(data[k:k + (64 << 10)])
                        self.wfile.flush()
                        S.slow_sent = k
                        time.sleep(0.01)
                except OSError:
                    pass
                self.close_connection = True
                return
            if m and m.group(1) in S.cur:
                return self.send(200, body=S.cur[m.group(1)]['data'])
        self.err(404, 'not found', 'not_found')

    def do_PUT(self):
        if not self.authed():
            return
        data = self.body()
        with S.lock:
            if self.path.startswith(SV):
                gid, fp = save_split(self.path)
                files = S.saves.setdefault(gid, {})
                f = files.get(fp)
                im, inm = self.headers.get('If-Match'), self.headers.get('If-None-Match')
                if (inm == '*' and f and not f['deleted']) or (im is not None and (not f or str(f['rev']) != im.strip('"'))):
                    return self.err(412, 'changed meanwhile', 'conflict')
                files[fp] = {'rev': (f['rev'] if f else 0) + 1, 'data': data, 'deleted': False,
                             'modified': self.headers.get('X-Modified') or '2026-12-06T12:00:00Z'}
                S.save_puts[gid] = S.save_puts.get(gid, 0) + 1
                return self.send(200, {'rev': files[fp]['rev'], 'sha256': hashlib.sha256(data).hexdigest()})
            m = re.match(r'^%s/([a-z0-9.-]+)/uploads/(\w+)$' % P, self.path)
            u = S.ups.get(m.group(2)) if m else None
            if not u:
                return self.err(404, 'no such upload', 'not_found')
            cr = re.match(r'bytes (\d+)-(\d+)/(\d+)', self.headers.get('Content-Range') or '')
            if not cr:
                return self.err(400, 'send Content-Range', 'bad_header')
            a, b, tot = map(int, cr.groups())
            if tot != u['size'] or b - a + 1 != len(data) or len(data) > CHUNK:
                S.errors.append('bad range %s' % cr.group(0))
                return self.err(400, 'bad range', 'bad_range')
            if a > len(u['data']):
                return self.err(416, 'chunks must be contiguous', 'bad_range', received=len(u['data']))
            u['data'] = u['data'][:a] + data
            if a > 0 and not S.dropped_put:
                S.dropped_put = True                         # stored, but the reply never comes
                self.close_connection = True
                self.connection.close()
                return
            return self.send(200, {'upload_id': m.group(2), 'size': u['size'], 'received': len(u['data'])})

    def do_POST(self):
        if not self.authed():
            return
        raw = self.body()
        try:
            b = json.loads(raw or b'{}')
        except ValueError:
            return self.err(400, 'bad json', 'bad_json')
        with S.lock:
            if self.path.startswith('/test/'):
                return self.test_hook(self.path[6:])
            m = re.match(r'^%s/([a-z0-9.-]+)/uploads$' % P, self.path)
            if m:
                gid = m.group(1)
                meta = b.get('meta') or {}
                for k in ('kind', 'created', 'device', 'game_version', 'abi', 'kernel', 'elf_sha256', 'title'):
                    if k not in meta:
                        S.errors.append('meta without %s' % k)
                uid = 'u%d' % (len(S.ups) + 1)
                S.ups[uid] = {'gid': gid, 'size': b['size'], 'sha256': b['sha256'], 'meta': meta, 'data': b''}
                S.n_up[gid] = S.n_up.get(gid, 0) + 1
                return self.send(201, {'upload_id': uid, 'chunk_size': CHUNK, 'received': 0, 'size': b['size'],
                                       'expires_in': 86400})
            m = re.match(r'^%s/([a-z0-9.-]+)/uploads/(\w+)/commit$' % P, self.path)
            if m:
                gid, u = m.group(1), S.ups.get(m.group(2))
                if not u:
                    return self.err(404, 'no such upload', 'not_found')
                if len(u['data']) != u['size']:
                    return self.err(409, 'incomplete', 'incomplete', received=len(u['data']))
                if hashlib.sha256(u['data']).hexdigest() != u['sha256']:
                    return self.err(422, 'sha256 mismatch', 'sha256_mismatch')
                cur = S.cur.get(gid)
                im, inm = self.headers.get('If-Match'), self.headers.get('If-None-Match')
                ok = (im is not None and cur is not None and (im.strip('"') == '*' or int(im.strip('"')) == cur['rev'])) or \
                     (im is None and inm == '*' and cur is None)
                if im is None and inm is None:
                    return self.err(428, 'precondition required', 'precondition_required')
                if not ok:
                    return self.err(412, 'conflict', 'conflict', current=entry(gid) if cur else None)
                S.cur[gid] = {'rev': new_rev(gid), 'data': u['data'], 'meta': u['meta']}
                del S.ups[m.group(2)]
                return self.send(200, entry(gid), headers=[('ETag', '"%d"' % S.cur[gid]['rev'])])
            m = re.match(r'^%s/([a-z0-9.-]+)/claim$' % P, self.path)
            if m:
                cur = S.cur.get(m.group(1))
                if not cur or cur['rev'] != b.get('rev'):
                    return self.err(412, 'conflict', 'conflict', current=entry(m.group(1)) if cur else None)
                cur['claimed'] = {'device': b['device'], 'at': '2026-12-06T12:00:00Z'}
                S.claims[m.group(1)] = b['device']
                return self.send(200, entry(m.group(1)))
        self.err(404, 'not found', 'not_found')

    def do_DELETE(self):
        if not self.authed():
            return
        with S.lock:
            if self.path.startswith(SV):
                gid, fp = save_split(self.path)
                f = S.saves.get(gid, {}).get(fp)
                if not f or str(f['rev']) != (self.headers.get('If-Match') or '').strip('"'):
                    return self.err(412, 'changed meanwhile', 'conflict')
                f.update(rev=f['rev'] + 1, deleted=True, data=b'')
                return self.send(200, {'rev': f['rev']})
            m = re.match(r'^%s/([a-z0-9.-]+)$' % P, self.path)
            cur = S.cur.get(m.group(1)) if m else None
            if not cur:
                return self.err(404, 'not found', 'not_found')
            im = (self.headers.get('If-Match') or '').strip('"')
            if im != str(cur['rev']):
                return self.err(412, 'conflict', 'conflict', current=entry(m.group(1)))
            del S.cur[m.group(1)]
            return self.send(204)

    def test_hook(self, what):
        if what == 'check-saves-beta':
            sv, d = S.saves['org.test.beta'], os.path.join(CARD, 'pinstant', 'saves', 'org.test.beta')
            rd = lambda n: open(os.path.join(d, n), 'rb').read()
            conf = [n for n in os.listdir(d) if n.startswith('both.sav.conflict-')]
            res = {'slot1 up': 'slot1.sav' in sv and sv['slot1.sav']['data'] == rd('slot1.sav'),
                   'slot2 down': rd('slot2.sav') == b'server slot 2',
                   'both: newer (here) won': sv['both.sav']['data'] == rd('both.sav') == b'both, newer here',
                   'both: the loser kept': len(conf) == 1 and rd(conf[0]) == b'both, old on the server',
                   'base state': os.path.exists(os.path.join(d, '.sync.json')),
                   'puts': S.save_puts.get('org.test.beta'), 'gets': S.save_gets.get('org.test.beta')}
            ok = all(v for k, v in res.items() if k not in ('puts', 'gets')) and res['puts'] == 2 and res['gets'] == 2
            return self.send(200 if ok else 409, {k: str(v) for k, v in res.items()})
        if what == 'saves-quiet-beta':        # a second sync with nothing changed: no transfers
            ok = S.save_puts.get('org.test.beta') == 2 and S.save_gets.get('org.test.beta') == 2
            return self.send(200 if ok else 409, {'puts': S.save_puts.get('org.test.beta'), 'gets': S.save_gets.get('org.test.beta')})
        if what == 'saves-fail-alpha':
            S.saves_fail.add('org.test.alpha')
            return self.send(200, {})
        if what == 'saves-ok-alpha':
            S.saves_fail.discard('org.test.alpha')
            return self.send(200, {})
        if what == 'check-saves-alpha':       # the blocking pinsys_sync_saves, same rules
            f = S.saves.get('org.test.alpha', {}).get('progress.sav')
            return self.send(200 if f and f['data'] == b'alpha progress' else 409, {})
        if what == 'check-alpha':
            c = S.cur.get('org.test.alpha')
            f = open(os.path.join(CARD, 'pinstant', 'suspend', 'org.test.alpha', 'suspend.pss'), 'rb').read()
            m = c['meta'] if c else {}
            ok = c and c['data'] == f and m.get('kernel') == KHASH.hex() and m.get('device', {}).get('name') == 'Living room' \
                and m.get('created') == 1000 and m.get('title') == 'Alpha' and m.get('game_version') == 3 and m.get('engine') is None
            return self.send(200 if ok else 409, {})
        if what == 'bump-alpha':
            c = S.cur['org.test.alpha']
            S.cur['org.test.alpha'] = {'rev': new_rev('org.test.alpha'), 'data': c['data'][:1000], 'meta': {
                'kind': 'image', 'created': 1500, 'device': {'id': 'b3d700m', 'name': 'Bedroom'}, 'kernel': KHASH.hex()}}
            return self.send(200, {})
        if what == 'bump-beta':
            S.cur['org.test.beta'] = {'rev': 7, 'data': snapshot('org.test.beta', 1300, KHASH, 6 << 20, 11), 'meta': dict(
                S.cur['org.test.beta']['meta'], created=1300)}
            S.slow = True
            return self.send(200, {})
        if what == 'check-beta2':
            f = open(os.path.join(CARD, 'pinstant', 'suspend', 'org.test.beta', 'suspend.pss'), 'rb').read()
            ok = f == S.cur['org.test.beta']['data'] and len(S.ranges) >= 1 and S.ranges[-1] > 0
            return self.send(200 if ok else 409, {'ranges': S.ranges})
        if what.startswith('uploads-alpha-') and what != 'uploads-alpha-2':
            want = int(what.rsplit('-', 1)[1])
            return self.send(200 if S.n_up.get('org.test.alpha') == want else 409, {'n': S.n_up.get('org.test.alpha')})
        if what == 'uploads-alpha-2':
            return self.send(200 if S.n_up.get('org.test.alpha') == 2 else 409, {'n': S.n_up.get('org.test.alpha')})
        if what == 'check-beta':
            f = open(os.path.join(CARD, 'pinstant', 'suspend', 'org.test.beta', 'suspend.pss'), 'rb').read()
            ok = f == S.cur['org.test.beta']['data'] and S.claims.get('org.test.beta', {}).get('name') == 'Living room' \
                and len(S.ranges) <= 1
            return self.send(200 if ok else 409, {'ranges': S.ranges})
        return self.send(404, {})


class Srv(ThreadingHTTPServer):
    daemon_threads = True

    def handle_error(self, request, client_address):
        pass


CARD = ''


def main():
    global CARD
    seed()
    srv = Srv(('127.0.0.1', 0), H)
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    url = 'http://127.0.0.1:%d' % srv.server_address[1]
    w = tempfile.mkdtemp(prefix='pincloud-')
    exe = os.path.join(w, 'test_cloud.exe')
    S_ = os.path.join(SDK, 'tests', 'host')
    subprocess.check_call(['clang', '-O1', '-g', '-w', '-D_CRT_SECURE_NO_WARNINGS', '-DPIN_SHELL_PROPOSE_05', '-DPIN_SHELL_PROPOSE_06',
                           '-DPIN_SHELL_PROPOSE_08', '-DZSTD_DISABLE_ASM', '-DZSTD_MULTITHREAD=0',
                           '-I', os.path.join(S_, 'compat'), '-I', os.path.join(SDK, 'include'),
                           '-I', os.path.join(SDK, 'runtime', 'libpinsys'), '-I', os.path.join(SDK, 'runtime', 'libpinshell'),
                           os.path.join(S_, 'host_abi.c'), os.path.join(S_, 'host_shell_abi.c'), os.path.join(S_, 'test_cloud.c')] +
                          [os.path.join(SDK, 'runtime', 'libpinsys', f) for f in os.listdir(os.path.join(SDK, 'runtime', 'libpinsys')) if f.endswith('.c')] +
                          [os.path.join(SDK, 'runtime', 'libpinshell', f) for f in os.listdir(os.path.join(SDK, 'runtime', 'libpinshell')) if f.endswith('.c')] +
                          ['-lws2_32', '-o', exe])
    CARD = os.path.join(w, 'card')
    for gid in ('org.test.alpha', 'org.test.beta', 'org.test.gamma'):
        os.makedirs(os.path.join(CARD, 'pinstant', 'games', gid))
        json.dump({'store_id': '', 'url': url}, open(os.path.join(CARD, 'pinstant', 'games', gid + '.origin.json'), 'w'))
    os.makedirs(os.path.join(CARD, 'pinstant', 'suspend', 'org.test.alpha'))
    # saves: beta has one file only here, one only on the store, one changed on both (newer here)
    sd = os.path.join(CARD, 'pinstant', 'saves', 'org.test.beta')
    os.makedirs(sd)
    open(os.path.join(sd, 'slot1.sav'), 'wb').write(b'slot 1, only here')
    open(os.path.join(sd, 'both.sav'), 'wb').write(b'both, newer here')
    S.saves['org.test.beta'] = {
        'slot2.sav': {'rev': 1, 'data': b'server slot 2', 'modified': '2026-01-01T00:00:00Z', 'deleted': False},
        'both.sav': {'rev': 3, 'data': b'both, old on the server', 'modified': '2020-01-01T00:00:00Z', 'deleted': False}}
    os.makedirs(os.path.join(CARD, 'pinstant', 'saves', 'org.test.alpha'))
    json.dump({'server': url, 'token': TOKEN, 'username': 'tester', 'display': 'Tester'},
              open(os.path.join(CARD, 'pinstant', 'account.json'), 'w'))
    r = subprocess.run([exe, CARD], capture_output=True, text=True, timeout=300)
    print(r.stdout.rstrip())
    fails = r.returncode != 0
    if fails:
        print(r.stderr.strip()[-3000:])
    for e in S.errors:
        print('FAIL (store):', e)
        fails = True
    if S.bad_auth:
        print('FAIL: %d calls without the account token' % S.bad_auth)
        fails = True
    srv.shutdown()
    print('cloud test:', 'FAILED' if fails else 'passed')
    sys.exit(1 if fails else 0)


if __name__ == '__main__':
    main()
