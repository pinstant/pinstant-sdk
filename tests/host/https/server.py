#!/usr/bin/env python3
"""Local HTTP(S) fixture server for tests/host/https (Python ssl / OpenSSL).

    python tests/host/https/server.py BASEPORT     # prints "ready" when listening

Ports (all 127.0.0.1):
  BASE+0 good (ECDSA leaf, TLS 1.2-1.3)   BASE+1 wronghost   BASE+2 expired
  BASE+3 future (not yet valid)          BASE+4 untrusted   BASE+5 RSA leaf
  BASE+6 plain HTTP                      BASE+7 good, a second origin
  BASE+8 accepts TCP and never answers (timeouts, cancel mid-handshake)

Paths:
  /json                      small JSON document
  /form       (POST)         echoes the urlencoded form back as JSON
  /big?n=N                   N bytes of the pattern (i*31+7) % 251, Content-Length,
                             Accept-Ranges, ETag; Range -> 206 / 416
  /chunked?n=N               the same pattern, chunked
  /redirect?to=URL&code=302  redirect (relative or absolute Location)
  /loop                      redirects to itself forever
  /echo-auth                 {"authorization": ..., "cookie": ...} as received
  /status?code=N             an empty response with that status
  /bigheader                 a response with a 6000-byte header line
SPDX-License-Identifier: MIT
"""
import json, os, re, socket, ssl, sys, threading
from http.server import ThreadingHTTPServer, BaseHTTPRequestHandler
from urllib.parse import urlparse, parse_qs

HERE = os.path.dirname(os.path.abspath(__file__))
CERTS = os.path.join(HERE, 'certs')


def pattern(start, n):
    return bytes(((i * 31 + 7) % 251) for i in range(start, start + n))


class H(BaseHTTPRequestHandler):
    protocol_version = 'HTTP/1.1'

    def log_message(self, *a):
        pass

    def send(self, code, body=b'', ctype='application/json', extra=()):
        self.send_response(code)
        self.send_header('Content-Type', ctype)
        self.send_header('Content-Length', str(len(body)))
        for k, v in extra:
            self.send_header(k, v)
        self.end_headers()
        if self.command != 'HEAD':
            self.wfile.write(body)

    def do_HEAD(self):
        self.do_GET()

    def do_GET(self):
        u = urlparse(self.path)
        q = {k: v[0] for k, v in parse_qs(u.query).items()}
        if u.path == '/json':
            return self.send(200, json.dumps({'hello': 'pinstant', 'n': 42, 'list': [1, 2, 3]}).encode())
        if u.path == '/big':
            n = int(q.get('n', '100000'))
            rng = self.headers.get('Range')
            etag = f'"big-{n}"'
            if rng:
                m = re.match(r'bytes=(\d+)-(\d*)$', rng)
                a = int(m.group(1))
                b = int(m.group(2)) if m.group(2) else n - 1
                if a >= n:
                    return self.send(416, b'', 'text/plain', [('Content-Range', f'bytes */{n}')])
                b = min(b, n - 1)
                ir = self.headers.get('If-Range')
                if ir is None or ir == etag:
                    self.send_response(206)
                    self.send_header('Content-Type', 'application/octet-stream')
                    self.send_header('Content-Length', str(b - a + 1))
                    self.send_header('Content-Range', f'bytes {a}-{b}/{n}')
                    self.send_header('Accept-Ranges', 'bytes')
                    self.send_header('ETag', etag)
                    self.end_headers()
                    return self.stream(a, b - a + 1)
            self.send_response(200)
            self.send_header('Content-Type', 'application/octet-stream')
            self.send_header('Content-Length', str(n))
            self.send_header('Accept-Ranges', 'bytes')
            self.send_header('ETag', etag)
            self.end_headers()
            if self.command != 'HEAD':
                self.stream(0, n)
            return
        if u.path == '/chunked':
            n = int(q.get('n', '100000'))
            self.send_response(200)
            self.send_header('Content-Type', 'application/octet-stream')
            self.send_header('Transfer-Encoding', 'chunked')
            self.end_headers()
            i = 0
            try:
                while i < n:
                    k = min(5000 + (i % 3000), n - i)
                    self.wfile.write(b'%x\r\n' % k + pattern(i, k) + b'\r\n')
                    i += k
                self.wfile.write(b'0\r\n\r\n')
            except (ConnectionError, OSError):
                pass
            return
        if u.path == '/redirect':
            return self.send(int(q.get('code', '302')), b'', 'text/plain', [('Location', q.get('to', '/json'))])
        if u.path == '/loop':
            return self.send(302, b'', 'text/plain', [('Location', '/loop')])
        if u.path == '/echo-auth':
            return self.send(200, json.dumps({'authorization': self.headers.get('Authorization', 'none'),
                                              'cookie': self.headers.get('Cookie', 'none'),
                                              'method': self.command}).encode())
        if u.path == '/bigheader':                      # a 6 KB header line (like big CSP headers)
            return self.send(200, b'{"ok": 1}', extra=[('X-Huge', 'x' * 6000)])
        if u.path == '/status':
            return self.send(int(q.get('code', '404')), b'')
        self.send(404, b'{"error": "not found"}')

    def stream(self, start, n):
        try:
            i = 0
            while i < n:
                k = min(16384, n - i)
                self.wfile.write(pattern(start + i, k))
                i += k
        except (ConnectionError, OSError):
            pass

    def do_POST(self):
        u = urlparse(self.path)
        n = int(self.headers.get('Content-Length', '0'))
        body = self.rfile.read(n)
        if u.path == '/form':
            f = {k: v[0] for k, v in parse_qs(body.decode()).items()}
            return self.send(200, json.dumps({'form': f, 'ctype': self.headers.get('Content-Type')}).encode())
        if u.path == '/redirect':
            q = {k: v[0] for k, v in parse_qs(u.query).items()}
            return self.send(int(q.get('code', '302')), b'', 'text/plain', [('Location', q.get('to', '/json'))])
        if u.path == '/echo-auth':
            return self.do_GET()
        self.send(404, b'')


class TLSServer(ThreadingHTTPServer):
    daemon_threads = True

    def __init__(self, addr, ctx):
        self.ctx = ctx
        super().__init__(addr, H)

    def get_request(self):
        s, a = self.socket.accept()
        if self.ctx:
            s.settimeout(10)
            try:
                s = self.ctx.wrap_socket(s, server_side=True)
            except (ssl.SSLError, OSError):
                s.close()
                raise OSError('handshake failed')     # the client rejected us: expected in tests
            s.settimeout(None)
        return s, a

    def handle_error(self, request, client_address):
        pass


def ctx_for(name, tls12_only=False):
    c = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    c.minimum_version = ssl.TLSVersion.TLSv1_2
    c.options &= ~ssl.OP_CIPHER_SERVER_PREFERENCE          # follow the client's order (it prefers ChaCha20)
    if tls12_only:
        c.maximum_version = ssl.TLSVersion.TLSv1_2
    c.load_cert_chain(os.path.join(CERTS, name + '.pem'), os.path.join(CERTS, name + '.key'))
    return c


def blackhole(port):
    s = socket.socket()
    s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    s.bind(('127.0.0.1', port))
    s.listen(64)
    held = []
    while True:
        c, _ = s.accept()
        held.append(c)                                  # never read, never answer


def main():
    base = int(sys.argv[1])
    servers = [(0, ctx_for('good')), (1, ctx_for('wronghost')), (2, ctx_for('expired')),
               (3, ctx_for('future')), (4, ctx_for('untrusted')), (5, ctx_for('rsa')),
               (6, None), (7, ctx_for('good'))]
    for off, ctx in servers:
        srv = TLSServer(('127.0.0.1', base + off), ctx)
        threading.Thread(target=srv.serve_forever, daemon=True).start()
    threading.Thread(target=blackhole, args=(base + 8,), daemon=True).start()
    print('ready', flush=True)
    sys.stdin.read()                                     # until the test runner closes stdin


if __name__ == '__main__':
    main()
