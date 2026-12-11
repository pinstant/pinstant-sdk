#!/usr/bin/env python3
"""Real Artshow HTTP/verified HTTPS/offline integration fixture. MIT."""
from pathlib import Path
import http.server, json, os, ssl, struct, subprocess, threading, zlib, shutil, sys
from build_host import HERE, SDK, build
OUT=HERE/'build'/sys.platform/'evidence'
def png():
    def chunk(k,b): return struct.pack('>I',len(b))+k+b+struct.pack('>I',zlib.crc32(k+b))
    raw=b''.join(b'\x00'+bytes((40+y//3,80,160))*320 for y in range(180))
    return b'\x89PNG\r\n\x1a\n'+chunk(b'IHDR',struct.pack('>IIBBBBB',320,180,8,2,0,0,0))+chunk(b'IDAT',zlib.compress(raw))+chunk(b'IEND',b'')
IMAGE=png()
class Handler(http.server.BaseHTTPRequestHandler):
    def log_message(self,*args): pass
    def do_GET(self):
        self.server.paths.append(self.path)
        mode=getattr(self.server,'mode','good')
        if mode=='404': self.send_error(404); return
        if self.path.startswith('/api/v1/games?'):
            data=json.dumps({'games':[{'id':'fixture','title':'Fixture Art','system':{'name':'Host'},'creator':{'name':'Pinstant'}}]}).encode()
        elif self.path=='/api/v1/games/fixture':
            data=json.dumps({'media':{'hero':{'1920':'/image.png'}}}).encode()
        elif self.path=='/image.png': data=IMAGE
        else: self.send_error(404); return
        if self.path.startswith('/api/v1/games?'):
            if mode=='malformed': data=b'{broken'
            if mode in ('exact-limit','over-limit'):
                data=data+b' '*(2*1024*1024-len(data)+(mode=='over-limit'))
        self.send_response(200); self.send_header('Content-Length',str(len(data))); self.end_headers(); self.wfile.write(data)
def server(cert=None):
    s=http.server.ThreadingHTTPServer(('127.0.0.1',0),Handler); s.paths=[]
    if cert:
        c=ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER); c.load_cert_chain(CERTS/(cert+'.pem'),CERTS/(cert+'.key')); s.socket=c.wrap_socket(s.socket,server_side=True)
    threading.Thread(target=s.serve_forever,daemon=True).start(); return s
def run(exe,name,url='',realtime=True,frames='360',cache=None):
    out=cache or OUT/name; out.mkdir(parents=True,exist_ok=True)
    env=dict(os.environ,SS_OUT=str(out),SS_REALTIME=str(int(realtime)),SS_FRAMES=frames,SS_ARGS='tz=Europe/London store='+url,SS_TEST_CA=str(CERTS/'root.pem'),SS_UTC='1796515200')
    r=subprocess.run([str(exe)],env=env,capture_output=True,text=True,timeout=25)
    (OUT/(name+'.log')).write_text(r.stdout+r.stderr)
    assert r.returncode==0,(name,r.returncode,r.stderr)
    assert 'runtime error:' not in r.stderr and 'Sanitizer' not in r.stderr,(name,r.stderr)
    assert list(out.glob('frame_*.ppm')),name
    return r.stderr,out
CERTS=SDK/'tests/host/https/certs'
def main():
    assert OUT.resolve().is_relative_to((HERE/"build").resolve())
    if OUT.exists(): shutil.rmtree(OUT)
    OUT.mkdir(parents=True,exist_ok=True)
    exe=build('artshow')
    for protocol,cert in [('http',None),('https','good')]:
        s=server(cert)
        try:
            log,out=run(exe,protocol,f'{protocol}://localhost:{s.server_port}')
            assert '/image.png' in s.paths,s.paths
            assert 'ready in' in log,log
            assert (out/'save_art_index.json').exists(),log
            offline,_=run(exe,protocol+'-offline',realtime=False,frames='0,120',cache=out)
            assert 'ready in' in offline,offline
        finally: s.shutdown(); s.server_close()
    for cert,error in [('wronghost','-112'),('untrusted','-111')]:
        s=server(cert)
        try:
            log,_=run(exe,cert,f'https://localhost:{s.server_port}',frames='180')
            assert error in log,log
            assert not s.paths,s.paths
        finally: s.shutdown(); s.server_close()
    for mode in ['exact-limit','over-limit','404','malformed']:
        s=server(); s.mode=mode
        try:
            log,_=run(exe,mode,f'http://localhost:{s.server_port}',frames='360' if mode=='exact-limit' else '180')
            if mode=='exact-limit': assert 'ready in' in log,log
            elif mode=='over-limit': assert '-122' in log,log
            elif mode=='404': assert '-404' in log,log
            else: assert '0 games' in log,log
            if mode!='exact-limit': assert '/image.png' not in s.paths,s.paths
        finally: s.shutdown(); s.server_close()
    run(exe,'empty-offline',realtime=False,frames='120')
    for name in ['clock','pipes']:
        run(build(name),name,realtime=False,frames='0,60,3600')
    print('PASS: HTTP, verified HTTPS, wrong-host/untrusted rejection, disk-cache offline restart, empty placeholder, exact/over size limits, 404/malformed catalog, clock/pipes 60-second frames')
if __name__=='__main__': main()
