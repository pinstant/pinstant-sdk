#!/usr/bin/env python3
"""Actual scheduler/HTTP/stager with synthetic store and disposable files."""
import hashlib,json,os,subprocess,tempfile,threading,shutil,sys
from pathlib import Path
from http.server import BaseHTTPRequestHandler,ThreadingHTTPServer
from urllib.parse import urlparse
from run_stage import ROOT,fixture

def main():
 with tempfile.TemporaryDirectory(prefix='pin-auto-controller-') as tmp:
  work=Path(tmp);binary=work/'controller'
  cmd=[os.environ.get('CC','gcc'),'-O1','-g','-Wall','-Wextra','-Werror','-Wno-format-truncation','-Wno-misleading-indentation','-Wno-unused-function','-fsanitize=address,undefined','-ffunction-sections','-fdata-sections','-I'+str(ROOT/'include'),'-I'+str(ROOT/'runtime/libpinsys'),'-I'+str(ROOT/'runtime/libpinshell'),str(ROOT/'tests/host/auto_updates/test_controller.c')]
  cmd += [str(ROOT/'runtime/libpinsys'/n)for n in ('json.c','sha256.c','tar.c','zstddeclib.c','http.c','clock.c')]
  subprocess.run(cmd+['-fno-pie','-no-pie','-Wl,--gc-sections','-o',str(binary)],check=True)
  modes=sys.argv[1:] or ('success','launch-check','launch-download','launch-stage','manual','no-newer','other-channel','withdrawn','dirty','extra','changed-origin','bad-package-hash','failed-response','disabled','not-idle','suspended-self','suspended-unrelated','disk-suspended','suspend-at-commit','incompatible','next-candidate','origin-mid','disable-mid','app-success','app-modal','app-micro','app-fullscreen','app-background-old','app-background-new','app-background-malformed','app-saver','app-saver-alias','app-saver-mixed','app-saver-new','app-unknown')
  for mode in modes:
   folder=work/mode;fixture(folder,mode)
   if mode=='next-candidate':
    dirty=folder/'pinstant/games/test.dirty';shutil.copytree(folder/'pinstant/games/test.auto',dirty)
    manifest=json.loads((dirty/'manifest.json').read_text());manifest['id']='test.dirty'
    (dirty/'manifest.json').write_text(json.dumps(manifest));(folder/'pinstant/cache/dirty-origin.json').write_text(json.dumps(manifest));(dirty/'data.bin').write_bytes(b'DIRTY')
   package=(folder/'pinstant/cache/package.zst').read_bytes();sha=hashlib.sha256(package).hexdigest();requests=[]
   class Store(BaseHTTPRequestHandler):
    def log_message(self,*args):pass
    def do_GET(self):
     requests.append((self.path,self.headers.get('X-Pinstant-Channel')))
     route=urlparse(self.path).path;gid=route.split('/')[4] if route.startswith('/api/v1/games/') else 'test.auto';origin={'store_id':'test-store','url':'https://moved.example'}
     latest=1 if mode=='no-newer' else 2
     if route in ('/api/v1/games/test.auto','/api/v1/games/test.dirty'):
      value={'id':gid,'origin':origin,'versions':[{'version':1,'channel':'stable','status':'withdrawn' if mode=='withdrawn' else 'published','size':123,'sha256':'0'*64},{'version':latest,'channel':'dev' if mode=='other-channel' else 'stable','status':'published','size':len(package),'sha256':sha,'sdk_min':('9.0.0' if mode=='incompatible' else '1.0.0-rc15')}]}
      if mode=='no-newer':value['versions']=value['versions'][:1]
     elif route.endswith('/manifest'):
      value=json.loads((folder/('pinstant/cache/dirty-origin.json' if gid=='test.dirty' else 'pinstant/cache/origin.json')).read_text());value['origin']=origin
     elif route.endswith('/update'):
      value={'id':'test.auto','latest':2,'channel':'stable','withdrawn_from':False,'origin':origin,'full':{'version':2,'size':len(package),'sha256':('0'*64 if mode=='bad-package-hash' else sha),'url':'/package'}}
     elif route=='/package':value=package
     else:self.send_error(404);return
     if mode=='failed-response':self.send_error(503);return
     raw=value if isinstance(value,bytes)else json.dumps(value).encode()
     self.send_response(200);self.send_header('Content-Length',str(len(raw)));self.end_headers()
     try:self.wfile.write(raw)
     except (BrokenPipeError,ConnectionResetError):pass
   server=ThreadingHTTPServer(('127.0.0.1',0),Store);thread=threading.Thread(target=server.serve_forever,daemon=True);thread.start()
   if mode=='changed-origin':pass # C fixture selects another stable store ID below.
   expected=2 if mode in ('success','launch-check','launch-download','launch-stage','manual','suspended-unrelated','next-candidate','app-success','app-modal','app-micro','app-fullscreen')else 1
   try:subprocess.run([str(binary),str(folder),mode,f'http://127.0.0.1:{server.server_port}',str(expected)],check=True)
   finally:server.shutdown();server.server_close();thread.join()
   if expected==2:assert any(p.startswith('/api/v1/games/test.auto/update?from=1&channel=stable')and c=='stable'for p,c in requests)
   if mode in ('other-channel','withdrawn','changed-origin'):assert not any(p=='/package'for p,c in requests)
if __name__=='__main__':main()
