#!/usr/bin/env python3
"""Native project publish against loopback only; no production mutations. MIT."""
import json,os,subprocess,sys,tempfile,threading,io,tarfile
from pathlib import Path
from http.server import ThreadingHTTPServer
import zstandard
from parity_pub import Store
ROOT=Path(__file__).resolve().parents[3]
def main():
    server=ThreadingHTTPServer(('127.0.0.1',0),Store);server.error=None;server.missing=False;server.requests=[]
    threading.Thread(target=server.serve_forever,daemon=True).start()
    with tempfile.TemporaryDirectory(prefix='publish-smoke-') as tmp:
        base=Path(tmp);game=base/'game';config=base/'config';env=dict(os.environ,PINSTANT_SDK=str(ROOT),APPDATA=str(config),XDG_CONFIG_HOME=str(config),PIN_REQUIRE_NATIVE='1')
        (config/'pinstant').mkdir(parents=True);(config/'pinstant/stores.json').write_text(json.dumps({'default':'fixture','stores':{'fixture':{'url':f'http://127.0.0.1:{server.server_port}','token':'fake-publish-smoke-only'}}}))
        binary=os.environ.get('PIN_TEST_BINARY',str(ROOT/'rust/pin-cli/target/debug/pin.exe'))
        subprocess.run([binary,'new','org.test.game',str(game),'--kind','engine-game','--format','nes'],env=env,check=True,capture_output=True)
        (game/'store/screenshots').mkdir(parents=True);(game/'store/screenshots/one.jpg').write_bytes(b'fixture screenshot');(game/'store/video.mp4').write_bytes(b'fixture video')
        r=subprocess.run([binary,'publish',str(game)],env=env,capture_output=True,timeout=60);assert r.returncode==0,(r.stdout,r.stderr)
        requests=server.requests
        assert requests and all(auth=='Bearer fake-publish-smoke-only' for _,_,_,auth in requests),requests
        assert any('/versions?channel=dev' in path for _,path,_,_ in requests)
        assert not any('channel=release' in path for _,path,_,_ in requests)
        assert any(path.endswith('/screenshots') and method=='DELETE' for method,path,_,_ in requests)
        assert sum('kind=screenshot' in path or 'kind=video' in path for _,path,_,_ in requests)==2,requests
        body=next(body for _,path,body,_ in requests if '/versions?channel=' in path)
        compressed=bytes.fromhex(body['bytes']);raw=zstandard.ZstdDecompressor().stream_reader(io.BytesIO(compressed)).read()
        with tarfile.open(fileobj=io.BytesIO(raw)) as tf:assert json.load(tf.extractfile('manifest.json'))['id']=='org.test.game'
        print('native high-level dev publish metadata/package/screenshots/video/auth smoke passed')
    server.shutdown()
if __name__=='__main__':main()
