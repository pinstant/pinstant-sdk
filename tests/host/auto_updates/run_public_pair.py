#!/usr/bin/env python3
"""Offline replay of captured public detail/plan/manifests + installed files.

Usage: run_public_pair.py FIXTURE_DIRECTORY
Fixtures: detail.json,plan.json,origin.json,target-manifest.json,target.tar.zst,
games/<id>/* (actual installed package tree). No live mutation or credentials.
"""
import hashlib,json,os,shutil,subprocess,sys,tempfile,threading
from pathlib import Path
from http.server import BaseHTTPRequestHandler,ThreadingHTTPServer
from urllib.parse import urlparse
from run_stage import ROOT

def main():
 fixture=Path(sys.argv[1]);plan=json.loads((fixture/'plan.json').read_text());gid=plan['id'];to=plan['latest'];sid=plan['origin']['store_id']
 package=(fixture/'target.tar.zst').read_bytes();assert len(package)==plan['full']['size'] and hashlib.sha256(package).hexdigest()==plan['full']['sha256']
 with tempfile.TemporaryDirectory(prefix='pin-auto-public-') as tmp:
  work=Path(tmp);binary=work/'controller';card=work/'card';cache=card/'pinstant/cache';cache.mkdir(parents=True)
  shutil.copytree(fixture/'games'/gid,card/'pinstant/games'/gid);shutil.copy2(fixture/'origin.json',cache/'origin.json')
  save=card/'pinstant/saves'/gid;save.mkdir(parents=True);(save/'save.txt').write_bytes(b'KEEP SAVE')
  cmd=[os.environ.get('CC','gcc'),'-O1','-g','-Wall','-Wextra','-Werror','-Wno-format-truncation','-Wno-misleading-indentation','-Wno-unused-function','-fsanitize=address,undefined','-ffunction-sections','-fdata-sections','-I'+str(ROOT/'include'),'-I'+str(ROOT/'runtime/libpinsys'),'-I'+str(ROOT/'runtime/libpinshell'),str(ROOT/'tests/host/auto_updates/test_controller.c')]
  cmd += [str(ROOT/'runtime/libpinsys'/n)for n in ('json.c','sha256.c','tar.c','zstddeclib.c','http.c','clock.c')]
  subprocess.run(cmd+['-fno-pie','-no-pie','-Wl,--gc-sections','-o',str(binary)],check=True)
  records={f'/api/v1/games/{gid}':(fixture/'detail.json').read_bytes(),f'/api/v1/games/{gid}/versions/{plan["from"]}/manifest':(fixture/'origin.json').read_bytes(),f'/api/v1/games/{gid}/update':(fixture/'plan.json').read_bytes(),plan['full']['url']:package}
  requests=[]
  class Store(BaseHTTPRequestHandler):
   def log_message(self,*args):pass
   def do_GET(self):
    route=urlparse(self.path).path;requests.append(route)
    if route not in records:self.send_error(404);return
    raw=records[route];self.send_response(200);self.send_header('Content-Length',str(len(raw)));self.end_headers()
    try:self.wfile.write(raw)
    except (BrokenPipeError,ConnectionResetError):pass
  server=ThreadingHTTPServer(('127.0.0.1',0),Store);thread=threading.Thread(target=server.serve_forever,daemon=True);thread.start()
  origin=json.loads((fixture/'origin.json').read_text());kind=origin.get('type','game');fmt=(origin['provides'][0]['format'] if kind=='engine' else origin['requires']['format'])
  env=os.environ.copy();env.update(PIN_TEST_APP_ID=gid,PIN_TEST_STORE_ID=sid,PIN_TEST_FORMAT=fmt,PIN_TEST_TYPE=kind)
  try:subprocess.run([str(binary),str(card),'public-pair',f'http://127.0.0.1:{server.server_port}',str(to)],env=env,check=True)
  finally:server.shutdown();server.server_close();thread.join()
  current=card/'pinstant/games'/gid;target=json.loads((fixture/'target-manifest.json').read_text());target.pop('origin',None)
  assert json.loads((current/'manifest.json').read_text())==target
  for f in target['files']:
   data=(current/f['path']).read_bytes();assert len(data)==f['size'] and hashlib.sha256(data).hexdigest()==f['sha256']
  assert (save/'save.txt').read_bytes()==b'KEEP SAVE'
  assert plan['full']['url'] in requests
  print(f'{gid}: exact public v{plan["from"]} -> v{to}, all persisted payload hashes, unchanged saves PASS')
if __name__=='__main__':main()
