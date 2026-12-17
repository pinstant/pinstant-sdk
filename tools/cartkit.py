"""Build signed, native Pinstant dashboard cartridges. SPDX-License-Identifier: MIT"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import struct
import subprocess
import sys
import tempfile

from pcart import package

KEY=Path(os.getenv('PIN_CART_KEY',str(Path.home()/'.config/pinstant/cart-signing.pem')))
FIELDS={'id':32,'title':64,'creator':48,'category':24,'release':24,'description':176}
LIMIT=8<<20
LEGACY_LIMIT=32<<10

def format_api(size,major):
    return 3 if size>LEGACY_LIMIT else major

LEVELS={'1.2':2,'1.3':3,'1.4':4,'2.0':5}
CAPS={'save':32,'audio':64,'udp':128}

def pack_assets(folder,base):
    """Retain the original art at offset zero and append one shared file table."""
    if not folder.is_dir():
        return base
    if len(base)%16:
        raise ValueError("base art must be 16-byte aligned")
    entries=bytearray()
    payload=bytearray(base)
    for path in sorted(folder.rglob('*')):
        if path.is_symlink():
            raise ValueError("asset links are not supported")
        if not path.is_file():continue
        name=path.relative_to(folder).as_posix()
        if not re.fullmatch(r'[a-zA-Z0-9_.-]+(/[a-zA-Z0-9_.-]+)*',name) or len(name)>55:
            raise ValueError("invalid asset path: "+name)
        size=path.stat().st_size
        if not size or len(payload)+size+len(entries)+80>LIMIT:
            raise ValueError("empty or oversized asset: "+name)
        entries.extend(struct.pack('<56sII',name.encode(),len(payload),size))
        payload.extend(path.read_bytes())
        payload.extend(bytes(-len(payload)%16))
    if not entries:return base
    return bytes(payload+entries+struct.pack('<4sIII',b'PAS1',len(entries)//64,len(payload),len(base)))

def public():
    text=subprocess.check_output(['openssl','rsa','-in',KEY,'-noout','-modulus'])
    n=int(text.split(b'=')[1],16)
    if n.bit_length()!=2048:
        raise ValueError('expected RSA-2048')
    return n

def header(meta,size):
    if set(meta)!=set(FIELDS)|{'version','engine'} or meta['engine'] not in LEVELS:
        raise ValueError('expected engine 1.2, 1.3, 1.4 or 2.0 and all manifest fields')
    if not re.fullmatch(r'[a-z][a-z0-9-]*(\.[a-z0-9][a-z0-9-]*)+',meta['id']):
        raise ValueError('invalid reverse DNS id')
    if type(meta['version']) is not int or not 0<meta['version']<2**31: raise ValueError('invalid version')
    major,minor=map(int,meta['engine'].split('.'))
    data=struct.pack('<4sIII',b'PCT2',size,meta['version'],major<<16|minor)
    for name,width in FIELDS.items():
        raw=meta[name].encode('ascii')
        if not raw or len(raw)>=width or min(raw)<32 or max(raw)>126:
            raise ValueError('invalid '+name)
        data+=raw.ljust(width,b'\0')
    assert len(data)==384
    return data

def build(folder,out,universal=True):
    meta=json.loads((folder/'cart.json').read_text())
    art=meta.pop('art','binary')
    caps=meta.pop('requires',[])
    if not isinstance(caps,list) or any(not isinstance(c,str) or c not in CAPS for c in caps) or len(set(caps))!=len(caps):
        raise ValueError('requires must list unique save, audio or udp capabilities')
    if art=='binary':
        assets=(folder/'assets.bin').read_bytes()
    elif art in ('font','sheet'):
        # Both the original examples and new starters can use the SDK font.
        import sys
        sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'samples'))
        from cart_art import sheet
        assets=sheet() if art=='sheet' else sheet(True)[:448]
    else:
        raise ValueError('expected binary, font or sheet artwork')
    assets=pack_assets(folder/'assets',assets)
    with tempfile.TemporaryDirectory() as d:
        p=Path(d)/'payload.pcart'
        header(meta,0)
        package(folder/'game.c',assets,p,LEVELS[meta['engine']],universal,sum(CAPS[c] for c in caps))
        raw=p.read_bytes()
    size=len(raw)+640
    if size>LIMIT: raise ValueError(f'cart uses {size} bytes, maximum {LIMIT}')
    if size>LEGACY_LIMIT and (not universal or meta['engine']!='2.0'):
        raise ValueError('large carts require universal Engine 2.0')
    data=header(meta,size)+raw
    public()
    sig=subprocess.check_output(['openssl','dgst','-sha256','-sign',KEY],input=data)
    assert len(sig)==256
    out.parent.mkdir(parents=True,exist_ok=True)
    out.write_bytes(data+sig)
    print(meta['id'],size,hashlib.sha256(data+sig).hexdigest(),out)

def publish(folder,directory,universal=True):
    """Publish one immutable version into a local distribution directory."""
    directory.mkdir(parents=True,exist_ok=True)
    with tempfile.TemporaryDirectory() as d:
        p=Path(d)/'game.pcart'
        build(folder,p,universal)
        raw=p.read_bytes()
    name=raw[16:48].split(b'\0')[0].decode('ascii')
    version=struct.unpack_from('<I',raw,8)[0]
    dest=directory/f'{name}-{version}.pcart'
    if dest.exists() and dest.read_bytes()!=raw:
        raise ValueError('different bytes already published for this version, bump version')
    if not dest.exists():
        with dest.open('xb') as f:f.write(raw)
    manifest={'file':dest.name,'bytes':len(raw),'sha256':hashlib.sha256(raw).hexdigest(),
              'version':version,'engine':f'{raw[14]}.{raw[12]}','targets':['armv7','x86_64']}
    if raw[14]==2:
        assets=struct.unpack_from('<I',raw,396)[0]
        flags=struct.unpack_from('<I',raw,416+assets+20)[0]
        manifest.update(format_api=format_api(len(raw),2),requires=[c for c,b in CAPS.items() if flags&b])
    offset=16
    if universal:manifest['targets'].append('aarch64')
    if raw[14]==2:
        import profiles
        manifest['profiles']=[]
        for name,p in profiles.registry().items():
            host=p.get('native_cart')
            if (host and host['target'] in manifest['targets'] and
                LEVELS[host['engine']]>=LEVELS[manifest['engine']] and
                set(manifest['requires'])<=set(host['capabilities'])):
                manifest['profiles'].append(name)
    for key,width in FIELDS.items():
        manifest[key]=raw[offset:offset+width].split(b'\0')[0].decode('ascii')
        offset+=width
    dest.with_suffix('.json').write_text(json.dumps(manifest,indent=2)+'\n')
    print('Local release',dest)

def store_package(cart,directory,creator,license_id,pegi,source=None):
    """Wrap a signed universal cart for the Store without changing its bytes."""
    data=cart.read_bytes()
    if not 896<=len(data)<=LIMIT or data[:4]!=b'PCT2' or data[-272:-268]!=b'P64X':
        raise ValueError('expected a universal Pinstant cart')
    size,version,api=struct.unpack_from('<III',data,4)
    if size!=len(data) or api not in (0x10002,0x10003,0x10004,0x20000):
        raise ValueError('invalid size or engine')
    if size>LEGACY_LIMIT and api!=0x20000:
        raise ValueError("large carts require Engine 2.0")
    if api==0x20000:
        start=416+struct.unpack_from('<I',data,396)[0]
        if start+48>len(data)-272 or struct.unpack_from('<I',data,start+20)[0] & CAPS['udp']:
            raise ValueError('expected a Store-compatible Engine 2.0 cart without mandatory UDP')
    def field(a,b):return data[a:b].split(b'\0')[0].decode('ascii')
    name=field(16,48)
    if not re.fullmatch(r'[a-z][a-z0-9-]*(\.[a-z0-9][a-z0-9-]*)+',name):
        raise ValueError('invalid game ID')
    manifest=dict(id=name,type='game',title=field(48,112),version=version,version_name=field(184,208),
                  creator=dict(id=creator,name=field(112,160)),category=field(160,184),
                  description=field(208,384),license=license_id,media={},age_rating=dict(system='PEGI',value=pegi),
                  links=[dict(type='source',url=source)] if source else [],
                  requires=dict(format='pinstant',format_api=format_api(size,api>>16)),content=['content/game.pcart'])
    project=dict(sdk_min='1.0.0-rc15',sdk='1.0.0',manifest=manifest,
                 build=dict(data=[{'from':'content','to':'content'}]))
    with tempfile.TemporaryDirectory() as tmp:
        folder=Path(tmp)/name
        (folder/'content').mkdir(parents=True)
        (folder/'content/game.pcart').write_bytes(data)
        (folder/'pin.json').write_text(json.dumps(project,indent=2))
        for action in ('art','package'):
            subprocess.run([sys.executable,'-B',Path(__file__).with_name('pin.py'),action,folder],check=True)
        archive,=(folder/'dist').rglob('*.tar.zst')
        directory.mkdir(parents=True,exist_ok=True)
        dest=directory/archive.name
        if dest.exists() and dest.read_bytes()!=archive.read_bytes():
            raise ValueError('different package already staged, use a new release directory or version')
        if not dest.exists():
            with dest.open('xb') as f:f.write(archive.read_bytes())
        print('Store package',dest)

def main(argv=None):
    p=argparse.ArgumentParser(description=__doc__)
    sub=p.add_subparsers(dest='action',required=True)
    sub.add_parser('init')
    sub.add_parser('public').add_argument('output',type=Path)
    b=sub.add_parser('build')
    b.add_argument('folder',type=Path)
    b.add_argument('output',type=Path)
    pub=sub.add_parser('publish',help='build and stage a versioned local release')
    pub.add_argument('folder',type=Path)
    pub.add_argument('directory',type=Path)
    pkg=sub.add_parser('package',help='wrap a signed universal game in a local Store archive')
    pkg.add_argument('cart',type=Path)
    pkg.add_argument('directory',type=Path)
    pkg.add_argument('--creator',required=True,help='Store creator ID')
    pkg.add_argument('--license',required=True,help='SPDX license identifier')
    pkg.add_argument('--pegi',required=True,type=int,choices=[3,7,12,16,18])
    pkg.add_argument('--source',help='URL for corresponding source')
    for cmd in (b,pub):
        cmd.add_argument('--dual',action='store_true',help='reproduce earlier ARM32/x64 releases')
    a=p.parse_args(argv)
    if a.action=='init':
        KEY.parent.mkdir(mode=0o700,parents=True,exist_ok=True)
        key=subprocess.check_output(['openssl','genrsa','2048'])
        with os.fdopen(os.open(KEY,os.O_CREAT|os.O_EXCL|os.O_WRONLY,0o600),'wb') as f:
            f.write(key)
    elif a.action=='public':
        n=public()
        a.output.write_text(','.join(hex((n>>(32*i))&0xffffffff)+'u' for i in range(64))+'\n')
    elif a.action=='publish':publish(a.folder,a.directory,not a.dual)
    elif a.action=='package':store_package(a.cart,a.directory,a.creator,a.license,a.pegi,a.source)
    else: build(a.folder,a.output,not a.dual)

if __name__=='__main__': main()
