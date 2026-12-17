"""Prepare full SDK Store archives for the root of a PS101 card or PC64 USB."""
import argparse
import hashlib
import json
from pathlib import Path
import struct
import subprocess
import tarfile
import tempfile
import zstandard


def stage(package,root,key,slot):
    if not 0<=slot<8:
        raise ValueError("Choose an unused slot from 0 to 7")
    with tempfile.TemporaryDirectory() as tmp:
        with package.open("rb") as src,zstandard.ZstdDecompressor(max_window_size=64<<20).stream_reader(src) as z:
            with tarfile.open(fileobj=z,mode="r|") as tar:
                files={}
                total=0
                for member in tar:
                    name=member.name.removeprefix("./")
                    total+=member.size
                    if not member.isfile() or name in files or total>128<<20:
                        raise ValueError("Invalid or oversized package")
                    files[name]=tar.extractfile(member).read()
        m=json.loads(files["manifest.json"])
        if m["requires"]!={"format":"pinstant","format_api":4}:
            raise ValueError("Expected a full SDK game")
        p=files["content/embedded.pce"]
        sig=Path(tmp)/"signature"
        sig.write_bytes(p[-256:])
        subprocess.run(["openssl","dgst","-sha256","-verify",key,"-signature",sig],
                       input=p[:-256],check=True)
        magic,n,version,api,game=struct.unpack_from("<4sIII64s",p)
        if (magic,n,version,api,game.rstrip(b"\0"))!=(b"PCE1",len(p),m["version"],4,m["id"].encode()):
            raise ValueError("Wrong embedded game")
        size,count,arm,pc,digest=struct.unpack_from("<4I32s",p,416)
        if not 0<count<=32 or 464+96*count+arm+pc+256!=n or size>64<<20:
            raise ValueError("Invalid directory")
        assets=bytearray()
        for name,pos,length in struct.iter_unpack("<88sII",p[464:464+96*count]):
            b=files[name.rstrip(b"\0").decode()]
            if pos!=len(assets) or length!=len(b):raise ValueError("Invalid file extent")
            assets.extend(b)
        if len(assets)!=size or hashlib.sha256(assets).digest()!=digest:
            raise ValueError("Invalid assets")
    root.mkdir(parents=True,exist_ok=True)
    asset=root/("F"+digest.hex()[:7].upper()+".DAT")
    bank=root/f"PCT0{slot}A.DAT"
    existing={x.name.upper():x for x in root.iterdir()}
    if bank.name in existing or f"PCT0{slot}B.DAT" in existing:
        raise FileExistsError("Slot occupied. Choose a free slot.")
    if asset.name in existing:
        if existing[asset.name].read_bytes()!=assets:raise ValueError("Asset name collision")
    else:
        with asset.open("xb") as f:f.write(assets)
    body=struct.pack("<4sIII",b"PCB2",1,slot,len(p))+p
    with bank.open("xb") as f:f.write(hashlib.sha256(body).digest()+body)
    print(m["id"],bank.name,asset.name,len(assets))
    return bank,asset


if __name__=="__main__":
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument("package",type=Path)
    ap.add_argument("root",type=Path)
    ap.add_argument("--key",type=Path,required=True)
    ap.add_argument("--slot",type=int,required=True)
    a=ap.parse_args()
    stage(a.package,a.root,a.key,a.slot)
