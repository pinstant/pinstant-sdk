"""Install and play signed PCT2 packages using paired Pinstant transports."""
import os
import re
import time
from pathlib import Path

LIMIT=8<<20
LEGACY_LIMIT=32<<10

def read_cart(path):
    """Read a raw cart or a Store archive without unpacking files to disk."""
    if not path.name.endswith('.tar.zst'):
        if path.stat().st_size>LIMIT:raise SystemExit('cart exceeds 8 MiB')
        return path.read_bytes()
    import hashlib,io,json,struct,tarfile
    try:
        import zstandard
    except ImportError:
        raise SystemExit('Install the zstandard Python module for Store packages')
    try:
        with path.open('rb') as f,zstandard.ZstdDecompressor(max_window_size=64<<20).stream_reader(f) as z:
            raw=z.read((128<<20)+1)
        if len(raw)>128<<20:raise ValueError('archive too large')
        with tarfile.open(fileobj=io.BytesIO(raw),mode='r:') as t:
            def read(name,limit):
                items=[m for m in t if m.name.removeprefix('./')==name]
                if len(items)!=1 or not items[0].isfile() or not 0<items[0].size<=limit:
                    raise ValueError('bad archive member')
                return t.extractfile(items[0]).read()
            m=json.loads(read('manifest.json',1<<20))
            if m.get("requires",{}).get("format_api")==4:
                raise SystemExit("Use sdk/tools/stage_embedded.py to install full SDK assets on removable media")
            name,=m['content']
            data=read(name,LIMIT)
            item,=[f for f in m['files'] if f['path']==name]
            if (m['requires']['format']!='pinstant' or len(data)<672 or data[:4]!=b'PCT2' or
                m['requires'].get('format_api',1)!=(3 if len(data)>LEGACY_LIMIT else data[14]) or
                m['id'].encode()!=data[16:48].split(b'\0')[0] or
                m['version']!=struct.unpack_from('<I',data,8)[0] or
                len(data)!=item['size'] or hashlib.sha256(data).hexdigest()!=item['sha256']):
                raise ValueError('manifest does not match cart')
            return data
    except (AttributeError,ValueError,TypeError,KeyError,tarfile.TarError,zstandard.ZstdError) as exc:
        raise SystemExit(f'invalid Store cartridge: {exc}') from exc

def run(a,console):
    if bool(a.target)!=(a.action in ('launch','install','uninstall','run')):
        raise SystemExit('expected a file for install/run or game ID for launch/uninstall')
    if a.pc:
        import pc64
        key=Path(a.key or os.getenv('PINCTL_PC_KEY') or Path.home()/'.config/pinstant/pc64.key').read_bytes()
        host=a.host or os.getenv('PINCTL_PC_HOST') or os.getenv('PINCTL_HOST') or pc64.discover(key)
        if not host or len(key)!=32:raise SystemExit('check PC address and pairing')
        def request(payload):
            try:
                return pc64.exchange((host,pc64.PORT),key,pc64.CART_COMMAND,payload,timeout=a.timeout)
            except ValueError as exc:raise SystemExit(str(exc))
    else:
        c=console(a)
        def request(payload):
            return c.json('POST','/v1/carts',payload,ctype='application/octet-stream')['result']
    def expect(data,result):
        reply=request(data)
        if reply!=result:raise SystemExit(f'cart request failed: {reply}')
        print(reply)
    if a.action=='list':
        for i in range(8):
            item=request(f'list{i}'.encode())
            if item=='-':break
            print(item)
        return
    if a.action=='audio':
        if not a.pc:raise SystemExit('use cart --pc audio for PC64 output diagnostics')
        for i in range(10):
            line=request(f'aud{i}'.encode())
            if line=='BAD_REQUEST':raise SystemExit('PC64 dashboard lacks audio diagnostics')
            if line!='-':print(line)
        return
    if a.action=='gpu':
        if not a.pc:raise SystemExit('use cart --pc gpu for PC64 display diagnostics')
        device=request(b'gpu0')
        if device=='BAD_REQUEST':raise SystemExit('PC64 dashboard lacks display diagnostics')
        print('CPU', (request(b'gpu3')+request(b'gpu4')).strip())
        print(device)
        for i in (1,6,7,8,9,2,5):
            line=request(f'gpu{i}'.encode())
            if line not in ('-','BAD_REQUEST'):print(line)
        print(request(b'pgl'))
        return
    if a.action=='status':
        backend=request(b'pgl')
        print(request(b'active'),request(b'frames'),'frames',backend if backend!='BAD_REQUEST' else '')
        return
    if a.action=='home':return expect(b'home','HOME')
    if a.action=='reload':return expect(b'reload','RELOADED')
    name=a.target
    if a.action in ('install','run'):
        data=read_cart(Path(name))
        if len(data)>LIMIT or len(data)<672 or data[:4]!=b'PCT2':
            raise SystemExit('expected signed PCT2 file (max 8 MiB)')
        if len(data)>LEGACY_LIMIT:
            response=request(b'limit')
            available=int(response) if response.isdecimal() else LEGACY_LIMIT
            if len(data)>available:
                raise SystemExit(f'cart needs {len(data)} bytes, player accepts {available}. Update the dashboard first.')
        name=data[16:48].split(b'\0')[0].decode('ascii')
        expect(data,'INSTALLED')
        if a.action=='install':return
    if not re.fullmatch('[a-z0-9.-]{1,32}',name):raise SystemExit('invalid game ID')
    if a.action=='uninstall':return expect(b'-'+name.encode(),'REMOVED')
    expect(b'+'+name.encode(),'STARTING')
    deadline=time.monotonic()+a.timeout
    while time.monotonic()<deadline:
        time.sleep(.25)
        if request(b'active')==name and int(request(b'frames'))>0:
            print('Playing',name)
            return
    raise SystemExit('no rendered frame confirmed')
