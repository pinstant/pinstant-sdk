#!/usr/bin/env python3
"""Isolated store config and boot command parity; never touches a physical disk. MIT."""
import json, os, shutil, subprocess, sys, tempfile, threading
from pathlib import Path
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
ROOT=Path(__file__).resolve().parents[3]
NATIVE=[os.environ.get('PIN_TEST_BINARY',str(ROOT/'rust/pin-cli/target/debug/pin.exe'))]
PYTHON=[sys.executable,str(ROOT/'tools/pin.py')]
class Handler(BaseHTTPRequestHandler):
    def log_message(self,*args):pass
    def do_GET(self):
        data=json.dumps({'name':'Fixture store','store_id':'parity','url':'http://fixture.invalid','features':['libs']}).encode()
        self.send_response(200);self.send_header('Content-Length',str(len(data)));self.end_headers();self.wfile.write(data)
def result(command,args,env):
    r=subprocess.run(command+args,env=env,capture_output=True,timeout=45)
    return r.returncode,r.stdout.replace(b'\r\n',b'\n'),r.stderr.replace(b'\r\n',b'\n')
def main():
    server=ThreadingHTTPServer(('127.0.0.1',0),Handler);threading.Thread(target=server.serve_forever,daemon=True).start()
    with tempfile.TemporaryDirectory(prefix='store-boot-parity-') as tmp:
        base=Path(tmp);env=dict(os.environ,PINSTANT_SDK=str(ROOT),APPDATA=str(base/'config'),XDG_CONFIG_HOME=str(base/'config'),PIN_REQUIRE_NATIVE='1')
        url=f'http://127.0.0.1:{server.server_port}'
        cases=[['stores','list'],['stores','add','fixture',url],['stores','login','fixture','--token','fake-parity-only'],['stores','default','fixture'],['stores','list'],['stores','info','fixture'],['stores','logout','fixture'],['stores','remove','fixture'],['stores','remove','pinstant'],['stores','default','absent']]
        observed=[]
        for command in [PYTHON,NATIVE]:
            shutil.rmtree(base/'config',ignore_errors=True)
            runs=[]
            for args in cases:
                r=result(command,args,env);path=base/'config/pinstant/stores.json';runs.append((r,json.loads(path.read_text()) if path.exists() else None))
            observed.append(runs)
        for args,a,b in zip(cases,*observed):assert a==b,(args,a,b)
        print('10 store config/identity/error parity cases passed')
        pyboot=[sys.executable,str(ROOT/'tools/mkbootdrive/mkbootdrive.py')]
        for cmd,extra in [('format-cmd',[]),('sd-format-cmd',[]),('sd-format-cmd',['--size-sys','1G'])]:
            args=[cmd,'22','--name','Fixture device','--size',str(64<<30)]+extra
            a=result(pyboot,args,env);b=result(NATIVE,['bootdrive']+args,env);assert a==b,(args,a,b)
        print('3 format script output parity cases passed')
        kernel=base/'kernel8.img';kernel.write_bytes(b'fake kernel fixture')
        stage=base/'stage';art=base/'art';observed=[]
        for command,prefix in [(pyboot,[]),(NATIVE,['bootdrive'])]:
            args=prefix+['os-package',str(stage),'--kernel',str(kernel),'--version','77','--abi','1.12','--notes','Parity OS','--art',str(art),'--dist',str(base/'dist')]
            r=result(command,args,env);assert r[0]==0,r
            data={}
            for path in stage.rglob('*'):
                if path.is_file() and path.suffix!='.png':
                    item=path.read_bytes()
                    if path.suffix=='.json':
                        item=json.loads(item);item.pop('built',None);item.pop('files',None)
                    data[path.relative_to(stage).as_posix()]=item
            observed.append(data)
        assert observed[0]==observed[1],[(k,observed[0].get(k),observed[1].get(k)) for k in observed[0] if observed[0].get(k)!=observed[1].get(k)]
        print('OS package manifest/kernel/certificate/license staging parity passed')
    server.shutdown()
if __name__=='__main__':main()
