"""Compile trusted full SDK framebuffer projects for the embedded dashboards."""
import json
import struct
import subprocess as sp
from pathlib import Path

SDK=Path(__file__).resolve().parents[1]
RT=SDK/"runtime"


def compile_game(project,target,elf):
    cfg=json.loads((project/"pin.json").read_text())["build"]
    if cfg.get("libs"):
        raise ValueError("Only framebuffer SDK projects supported")
    sources=[str(p) for pattern in cfg["sources"] for p in sorted(project.glob(pattern))]
    sources.append(str(RT/"cart/jump.S"))
    sources += [str(RT/(name+".c")) for name in (
        "cart/full","libpin/input","libpin/audio","libpin/gfx","libc/string","libc/file",
        "libc/stdlib","libc/stdio","libc/libc2","libm/math","libm/math2")]
    arch={1:["arm-none-eabi-gcc","-mcpu=cortex-a7","-marm","-mfpu=neon-vfpv4","-mfloat-abi=hard","-fno-short-enums"],
          3:["gcc","-m64","-mno-red-zone","-U__linux__"]}[target]
    sp.run(arch+["-std=gnu11","-fpie","-ffreestanding","-fno-stack-protector","-fno-builtin",
        "-ffunction-sections","-fdata-sections","-fno-asynchronous-unwind-tables","-fno-unwind-tables",
        "-fno-strict-aliasing","-fwrapv","-fno-math-errno","-fvisibility=hidden","-nostdlib",
        "-I"+str(RT/"libc/include"),"-I"+str(SDK/"include")]+
        ["-I"+str(project/d) for d in cfg["include"]]+["-D"+d for d in cfg["defines"]]+
        cfg["cflags"]+sources+["-Wl,-pie,--no-dynamic-linker,-Bsymbolic,--gc-sections,-e,full_main",
        "-lgcc","-o",str(elf)],check=True)

def slice_bytes(elf,target):
    data=elf.read_bytes()
    arm=target==1
    if data[:6]!=b"\x7fELF"+bytes([1 if arm else 2,1]) or struct.unpack_from("<HH",data,16)!=(3,40 if arm else 62):
        raise ValueError("Wrong target or executable type")
    entry,ph,sh=struct.unpack_from("<III" if arm else "<QQQ",data,24)
    stride,num,step,count=struct.unpack_from("<4H",data,42 if arm else 54)
    image=bytearray()
    memory=0
    origin=None
    for i in range(num):
        fields=struct.unpack_from("<8I" if arm else "<II6Q",data,ph+i*stride)
        if fields[0]!=1:continue
        pos,addr,_,size,mem=fields[1:6] if arm else fields[2:7]
        if origin is None and fields[6 if arm else 1]&1:origin=addr
        memory=max(memory,addr+mem)
        if memory>64<<20 or size>mem or pos+size>len(data):raise ValueError("Invalid segment")
        if size:
            image.extend(bytes(max(0,addr+size-len(image))))
            image[addr:addr+size]=data[pos:pos+size]
    rel=bytearray()
    for i in range(count):
        _,kind,flags,_,pos,size,_,_,_,width=struct.unpack_from("<10I" if arm else "<II4QII2Q",data,sh+i*step)
        if not flags&2 or kind not in (4,9,19):continue
        if (kind,width)!=((9,8) if arm else (4,24)):raise ValueError("Unsupported relocation type")
        for r in struct.iter_unpack("<II" if arm else "<QQq",data[pos:pos+size]):
            offset,info=r[:2]
            value=struct.unpack_from("<I",image,offset)[0] if arm else r[2]
            if info!=(23 if arm else 8) or offset+(4 if arm else 8)>memory or not 0<=value<=memory:
                raise ValueError(f"Bad relative relocation {r}")
            if origin is None or min(offset,value)<origin:raise ValueError("Reference into ELF headers")
            rel.extend(struct.pack("<II",offset-origin,value-origin))
    if entry>=len(image) or not rel:raise ValueError("Invalid SDK entry")
    # x86-64 linkers put a second copy of the relocation table before .text.
    image=image[origin:]
    return struct.pack("<5I",target,entry-origin,len(image),memory-origin,len(rel)//8)+rel+image


def bundle(game,stage,elves):
    import hashlib,os
    files=bytearray()
    assets=bytearray()
    for f in sorted(stage.rglob("*")):
        name=f.relative_to(stage).as_posix()
        if not f.is_file() or name.startswith(("licenses/","media/")) or name in ("game.elf","manifest.json"):continue
        if len(name.encode())>=88:raise ValueError(name)
        data=f.read_bytes()
        files.extend(struct.pack("<88sII",name.encode(),len(assets),len(data)))
        assets.extend(data)
    if not 0<len(files)<=32*96 or not 0<len(assets)<=64<<20:raise ValueError("Invalid asset budget")
    arm,pc=[slice_bytes(elves[t],t) for t in (1,3)]
    header=struct.pack("<4I32s",len(assets),len(files)//96,len(arm),len(pc),hashlib.sha256(assets).digest())
    total=416+len(header)+len(files)+len(arm)+len(pc)+256
    if total>8<<20:raise ValueError("Embedded code budget exceeded")
    fields=[game["id"],game["title"],game["creator"]["name"],game["category"],game["version_name"],game["description"]]
    widths=[64,64,48,24,24,176]
    if len(fields[0].encode())>32:raise ValueError("Embedded dashboard IDs must fit the 32-byte reply")
    meta=struct.pack("<4sIII",b"PCE1",total,game["version"],4)
    for field,n in zip(fields,widths):
        meta+=field.encode()[:n-1].decode(errors="ignore").encode().ljust(n,b"\0")
    body=meta+header+files+arm+pc
    sig=sp.check_output(["openssl","dgst","-sha256","-sign",os.environ["PIN_CART_KEY"]],input=body)
    if len(sig)!=256:raise ValueError("Expected RSA-2048")
    return body+sig
