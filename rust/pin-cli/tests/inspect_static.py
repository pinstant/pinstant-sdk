#!/usr/bin/env python3
"""Inspect static release dependencies without running or installing a binary. MIT."""
import argparse,hashlib,json,struct
from pathlib import Path
def inspect(path):
    d=path.read_bytes();dependencies=[]
    if d.startswith(b'\x7fELF'):
        assert d[4:6]==b'\x02\x01','not ELF64 little-endian'
        assert struct.unpack_from('<H',d,18)[0]==62,'not x86-64'
        off=struct.unpack_from('<Q',d,32)[0];size,count=struct.unpack_from('<HH',d,54)
        for i in range(count):
            p=off+i*size;kind=struct.unpack_from('<I',d,p)[0]
            assert kind!=3,'dynamic interpreter present'
            if kind==2:
                start=struct.unpack_from('<Q',d,p+8)[0];length=struct.unpack_from('<Q',d,p+32)[0]
                assert all(struct.unpack_from('<Q',d,j)[0]!=1 for j in range(start,start+length,16)),'DT_NEEDED present'
        platform='linux-x86_64-musl'
    else:
        assert d[:2]==b'MZ','not PE/ELF'
        pe=struct.unpack_from('<I',d,60)[0];assert d[pe:pe+4]==b'PE\0\0'
        machine,count=struct.unpack_from('<HH',d,pe+4);assert machine==0x8664
        opt=pe+24;assert struct.unpack_from('<H',d,opt)[0]==0x20b
        import_rva=struct.unpack_from('<I',d,opt+120)[0];optional_size=struct.unpack_from('<H',d,pe+20)[0];sections=opt+optional_size
        def rva(r):
            for i in range(count):
                p=sections+i*40;virtual_size,virtual,raw_size,raw=struct.unpack_from('<IIII',d,p+8)
                if virtual<=r<virtual+max(virtual_size,raw_size):return raw+r-virtual
            raise AssertionError('unmapped PE RVA')
        p=rva(import_rva)
        while any(d[p:p+20]):
            name=rva(struct.unpack_from('<I',d,p+12)[0]);dependencies.append(d[name:d.index(0,name)].decode());p+=20
        forbidden=('vcruntime','msvcp','ucrtbase','libgcc','libstdc++','libwinpthread','zstd','ssl','crypto')
        assert not any(any(n in dep.lower() for n in forbidden) for dep in dependencies),dependencies
        platform='windows-x86_64'
    return dict(file=path.name,platform=platform,size=len(d),sha256=hashlib.sha256(d).hexdigest(),dependencies=dependencies)
def main():
    ap=argparse.ArgumentParser(__doc__);ap.add_argument('directory',type=Path);a=ap.parse_args();results=[]
    for name in ['pin','pinctl','pinpub']:
        p=a.directory/name
        if not p.is_file():p=p.with_suffix('.exe')
        results.append(inspect(p))
    print(json.dumps(results,indent=2))
if __name__=='__main__':main()
