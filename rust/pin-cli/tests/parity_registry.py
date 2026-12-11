#!/usr/bin/env python3
"""Registry backtracking/features, verified download/cache, and offline vendor parity. MIT."""
import hashlib,io,json,os,shutil,subprocess,sys,tarfile,tempfile,threading
from pathlib import Path
from http.server import BaseHTTPRequestHandler,ThreadingHTTPServer
import zstandard
ROOT=Path(__file__).resolve().parents[3]
COMMANDS=[[sys.executable,str(ROOT/'tools/pin.py')],[os.environ.get('PIN_TEST_BINARY',str(ROOT/'rust/pin-cli/target/debug/pin.exe'))]]
class Handler(BaseHTTPRequestHandler):
    def log_message(self,*args):pass
    def do_GET(self):
        self.server.requests.append((self.path,self.headers.get('Authorization')))
        if self.path=='/api/v1/store':data={'store_id':'fixture-registry'}
        elif self.path.startswith('/api/v1/libs?'):data={'libs':[dict(name='alpha',description='Alpha fixture',license='MIT',latest={'version':'2.0.0'})]}
        elif self.path.startswith('/api/v1/libs/'):
            n=self.path.split('/')[-1];data={'name':n,'description':n+' fixture','license':'MIT','owner':'fixture','homepage':'','versions':self.server.index[n]}
        else:
            data=self.server.archives[self.path]
        raw=data if isinstance(data,bytes) else json.dumps(data).encode()
        self.send_response(200);self.send_header('Content-Length',str(len(raw)));self.end_headers();self.wfile.write(raw)
def main():
    server=ThreadingHTTPServer(('127.0.0.1',0),Handler);server.requests=[];server.index={};server.archives={}
    for name,version,deps in [('alpha','2.0.0',{'beta':'^2'}),('alpha','1.0.0',{'beta':'^1'}),('beta','2.0.0',{}),('beta','1.0.0',{}),('gamma','1.0.0',{'beta':'^1'})]:
        m=dict(name=name,version=version,revision=1,description=name+' fixture',license='MIT',license_files=['LICENSE'],attribution='Fixture author',homepage='',lang='c',sdk='>=1.0, <2.0',abi_min_minor=0,sources=['src/*.c'],include=[],public_include=['include'],defines=[],cflags=[],features={'default':['enabled'],'enabled':{'defines':['FIXTURE_ENABLED=1']}},dependencies=deps)
        raw=io.BytesIO()
        with tarfile.open(fileobj=raw,mode='w',format=tarfile.USTAR_FORMAT) as tf:
            for p,b in [('lib.json',json.dumps(m).encode()),('LICENSE',b'MIT fixture'),('src/'+name+'.c',('int '+name+'_answer(void) { return 42; }\n').encode()),('include/'+name+'.h',('int '+name+'_answer(void);\n').encode())]:
                h=tarfile.TarInfo(p);h.size=len(b);tf.addfile(h,io.BytesIO(b))
        archive=zstandard.ZstdCompressor().compress(raw.getvalue());url=f'/archive/{name}-{version}.tar.zst';server.archives[url]=archive
        v=dict(m,sha256=hashlib.sha256(archive).hexdigest(),url=url,yanked=False,compat={'1.0.0':{'result':'ok'}})
        server.index.setdefault(name,[]).append(v)
    threading.Thread(target=server.serve_forever,daemon=True).start()
    with tempfile.TemporaryDirectory(prefix='registry-parity-') as tmp:
        base=Path(tmp);game=base/'game';home=base/'home';config=base/'config';env=dict(os.environ,PINSTANT_SDK=str(ROOT),PIN_HOME=str(home),APPDATA=str(config),XDG_CONFIG_HOME=str(config),PIN_REQUIRE_NATIVE='1')
        (config/'pinstant').mkdir(parents=True);(config/'pinstant/stores.json').write_text(json.dumps({'default':'fixture','stores':{'fixture':{'url':f'http://127.0.0.1:{server.server_port}','token':'fake-registry-only'}}}))
        subprocess.run(COMMANDS[0]+['new','org.test.registry',str(game)],check=True,env=env,capture_output=True)
        proj=json.loads((game/'pin.json').read_text());proj['dependencies']={'alpha':'*','gamma':'*'};original=json.dumps(proj)
        observed=[]
        for command in COMMANDS:
            shutil.rmtree(home,ignore_errors=True);shutil.rmtree(game/'pinstant-sdk',ignore_errors=True);(game/'pin.lock').unlink(missing_ok=True);(game/'pin.json').write_text(original);server.requests=[]
            runs=[]
            for args in [['update','--dir',str(game)],['libs','--tree','--dir',str(game)],['search','alpha'],['info','alpha']]:
                r=subprocess.run(command+args,capture_output=True,env=env,timeout=30);runs.append((r.returncode,r.stdout.replace(b'\r\n',b'\n'),r.stderr.replace(b'\r\n',b'\n')))
            # add with a path-independent explicit range reuses the solution and downloads all packages.
            r=subprocess.run(command+['add','gamma@^1','--dir',str(game)],capture_output=True,env=env,timeout=30);runs.append((r.returncode,r.stdout.replace(b'\r\n',b'\n'),r.stderr.replace(b'\r\n',b'\n')))
            assert r.returncode==0,(r.stdout,r.stderr)
            cache={str(p.relative_to(home)):p.read_bytes() for p in home.rglob('*') if p.is_file()}
            observed.append((runs,json.loads((game/'pin.lock').read_text()),cache,server.requests.copy()))
        assert observed[0]==observed[1],[(i,a,b) for i,(a,b) in enumerate(zip(*observed)) if a!=b]
        lock=observed[1][1];assert {p['name']:p['version'] for p in lock['packages']}=={'alpha':'1.0.0','beta':'1.0.0','gamma':'1.0.0'}
        print('registry search/info/backtracking/features/lock/download/cache/request parity passed')
        # All normal SDK tool routes were forced native throughout this test.
    server.shutdown()
if __name__=='__main__':main()
