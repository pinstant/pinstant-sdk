#!/usr/bin/env python3
"""Host test of libpinshell's send to console (PLATFORM_PLAN 7c, the
proposed pin_shell.h 0.8 calls in pinshell_int.h) against a local fake of
the store's console upload API (docs/marketplace-api.md "Send to console").

    python tests/host/run_send_test.py

Sessions, in the order test_pinshell.c's "send" command opens them:
  1 uploaded on the second (held) poll; the file is a 4x2 PNG
  2 cancelled by the console (the fake checks the cancel arrives)
  3 expired
  4 uploaded, but the file does not match its X-Sha256
  5 POST answers 429 rate_limited
Every console call must carry the device token. Needs host clang.
SPDX-License-Identifier: MIT
"""
import hashlib, json, os, struct, subprocess, sys, tempfile, threading, time, zlib
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

SDK = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
TOKEN = 'test-device-token'


def png(w, h, px):
    raw = b''.join(b'\x00' + b''.join(bytes(px[y * w + x]) for x in range(w)) for y in range(h))
    def chunk(t, d):
        return struct.pack('>I', len(d)) + t + d + struct.pack('>I', zlib.crc32(t + d) & 0xffffffff)
    return (b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 2, 0, 0, 0)) +
            chunk(b'IDAT', zlib.compress(raw)) + chunk(b'IEND', b''))


IMG = png(4, 2, [(255, 0, 0)] + [(0, 255, 0)] * 6 + [(0, 0, 255)])


class State:
    lock = threading.Lock()
    n = 0
    polls = {}
    cancelled = set()
    bad_auth = 0


class H(BaseHTTPRequestHandler):
    protocol_version = 'HTTP/1.1'

    def log_message(self, *a):
        pass

    def send(self, code, obj=None, body=None, headers=()):
        b = body if body is not None else json.dumps(obj).encode()
        self.send_response(code)
        self.send_header('Content-Type', 'application/json' if body is None else 'image/png')
        self.send_header('Content-Length', str(len(b)))
        for k, v in headers:
            self.send_header(k, v)
        self.end_headers()
        self.wfile.write(b)

    def authed(self):
        if os.environ.get('SEND_TRACE'):
            print('req', self.command, self.path, flush=True)
        if not (self.path.startswith('/api/v1/console/') or self.path.startswith('/api/v1/me/files/')):
            self.send(404, {'error': 'not_found'})
            return False
        if self.headers.get('Authorization') != 'Bearer ' + TOKEN:
            State.bad_auth += 1
            self.send(403, {'error': 'device_only'})
            return False
        return True

    def item(self, sid):
        data = IMG
        sha = hashlib.sha256(data).hexdigest()
        if sid == '4':
            sha = '0' * 64
        return {'id': 'f%s' % sid, 'kind': 'background', 'name': 'beach.jpg', 'mime': 'image/png', 'size': len(data),
                'width': 4, 'height': 2, 'sha256': sha, 'fit': 'cover', 'url': '/api/v1/me/files/f%s' % sid}

    def do_POST(self):
        n = int(self.headers.get('Content-Length') or 0)
        body = self.rfile.read(n) if n else b''
        if not self.authed():
            return
        if self.path == '/api/v1/console/uploads':
            if json.loads(body or b'{}').get('kind') != 'background':
                return self.send(400, {'error': 'bad_kind'})
            with State.lock:
                State.n += 1
                sid = str(State.n)
            if sid == '5':
                return self.send(429, {'error': 'rate_limited'})
            port = self.server.server_address[1]
            return self.send(201, {'session': sid, 'kind': 'background', 'status': 'waiting', 'code': 'ABC123',
                                   'url': 'http://127.0.0.1:%d/u/ABC123' % port, 'expires': 0, 'expires_in': 600})
        if self.path.startswith('/api/v1/console/uploads/') and self.path.endswith('/cancel'):
            State.cancelled.add(self.path.split('/')[5])
            return self.send(200, {'ok': True})
        self.send(404, {'error': 'not_found'})

    def do_GET(self):
        if not self.authed():
            return
        p = self.path.split('?')[0]
        if p.startswith('/api/v1/console/uploads/'):
            sid = p.split('/')[5]
            k = State.polls[sid] = State.polls.get(sid, 0) + 1
            if sid == '3':
                return self.send(200, {'session': sid, 'status': 'expired', 'expires_in': 0, 'item': None})
            if sid in ('1', '4') and k >= 2:
                return self.send(200, {'session': sid, 'status': 'uploaded', 'expires_in': 500, 'item': self.item(sid)})
            for _ in range(10):                      # hold, like the long-poll
                if sid in State.cancelled:
                    break
                time.sleep(0.1)
            st = 'cancelled' if sid in State.cancelled else 'waiting'
            return self.send(200, {'session': sid, 'status': st, 'expires_in': 590, 'item': None})
        if p.startswith('/api/v1/me/files/'):
            return self.send(200, body=IMG, headers=[('X-Sha256', hashlib.sha256(IMG).hexdigest())])
        self.send(404, {'error': 'not_found'})


class Srv(ThreadingHTTPServer):
    def handle_error(self, request, client_address):
        pass                                         # the console drops held polls on cancel: expected resets


def main():
    srv = Srv(('127.0.0.1', 0), H)
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    url = 'http://127.0.0.1:%d' % srv.server_address[1]
    w = tempfile.mkdtemp(prefix='pinsend-')
    exe = os.path.join(w, 'pinshell_test.exe')
    subprocess.check_call(['sh', os.path.join(SDK, 'tests', 'host', 'build_pinshell.sh'), exe])
    card = os.path.join(w, 'card')
    os.makedirs(os.path.join(card, 'pinstant', 'games'))
    json.dump({'server': url, 'token': TOKEN, 'username': 'tester', 'display': 'Tester'},
              open(os.path.join(card, 'pinstant', 'account.json'), 'w'))
    r = subprocess.run([exe, card, 'send'], capture_output=True, text=True, timeout=120)
    print(r.stdout.rstrip())
    fails = r.returncode != 0
    if fails:
        print(r.stderr.strip()[-2000:])
    if '2' not in State.cancelled:
        print('FAIL: the cancel of session 2 never reached the store')
        fails = True
    if State.bad_auth:
        print('FAIL: %d calls without the device token' % State.bad_auth)
        fails = True
    srv.shutdown()
    print('send test:', 'FAILED' if fails else 'passed')
    sys.exit(1 if fails else 0)


if __name__ == '__main__':
    main()
