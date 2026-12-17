"""Build one trusted C game for Pinstant cart ABIs. SPDX-License-Identifier: MIT"""
from pathlib import Path
from struct import pack, unpack_from
import argparse
import hashlib
import subprocess as sp

SDK=Path(__file__).resolve().parents[1]

def build(target,out,source,level=2,required=0):
    flags=(['--target=armv7a-none-eabi','-marm','-mfpu=vfpv3-d16','-mfloat-abi=softfp']
           if target==1 else ['--target=aarch64-none-elf','-march=armv8-a','-mno-outline-atomics']
           if target==2 else ['--target=x86_64-none-elf','-mno-red-zone','-march=x86-64'])
    obj=out/f'{target}.o'
    elf=out/f'{target}.elf'
    sp.run(['clang',*flags,'-O2','-ffreestanding','-fpie','-fno-stack-protector',
            '-ffunction-sections','-Wall','-Werror','-I',SDK/'runtime/cart','-c',source,'-o',obj],check=True)
    script='surface.ld' if level>=3 else 'slice.ld'
    sp.run(['ld.lld','-pie','--no-dynamic-linker','-z','text','-T',SDK/'runtime/cart'/script,obj,'-o',elf],check=True)
    data=elf.read_bytes()
    entry=unpack_from('<I' if target==1 else '<Q',data,24)[0]
    # Extract by ELF section name. No architecture-specific objcopy required.
    word='I' if target==1 else 'Q'
    pos=unpack_from('<'+word,data,32 if target==1 else 40)[0]
    step,n,strings=unpack_from('<HHH',data,46 if target==1 else 58)
    headers=[unpack_from('<II'+word*4,data,pos+step*i) for i in range(n)]
    names=headers[strings][4]
    for name,kind,flags,addr,start,size in headers:
        if data[names+name:].split(b'\0',1)[0]==b'.game':
            entry-=addr
            if target==2 and addr%4096:raise ValueError('unaligned AArch64 link address')
            if entry<0 or entry>=size or entry%4 or size%16:raise ValueError('invalid code layout')
            return pack('<4s11I',b'PNC1',1,target,1,level,((1<<level)-1)|required,size,size,entry,0,0,0)+data[start:start+size]
    raise ValueError('missing code')

def package(source,art,dest,level=2,universal=False,required=0):
    if level not in (2,3,4,5) or (level==5 and not universal) or required & ~224 or (required and level!=5):
        raise ValueError('Engine 2.0 requires universal slices and known capabilities')
    if not art or len(art)%16:
        raise ValueError('Provide a non-empty 16-byte aligned asset sheet')
    out=dest.parent/(dest.stem+'-obj')
    out.mkdir(parents=True,exist_ok=True)
    arm,pc=[build(t,out,source,level,required) for t in (1,3)]
    if universal:
        # PCRT v1 hosts already copy the full final image. A signed trailer
        # leaves both original entry points and shared asset offsets intact.
        a64=build(2,out,source,level,required)
        footer=pack('<4sIII',b'P64X',1,len(pc),len(a64))
        size=len(pc)+len(a64)+16-48
        pc=pc[:24]+pack('<II',size,size)+pc[32:]+a64+footer
        print('ARM64',len(a64))
    cart=pack('<4s7I',b'PCRT',1,32+len(art)+len(arm)+len(pc),len(art),len(arm),len(pc),0,0)+art+arm+pc
    dest.write_bytes(cart)
    print(dest.name,'ARM32',len(arm),'x64',len(pc),'art',len(art),'total',len(cart),hashlib.sha256(cart).hexdigest())

if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('source',type=Path)
    parser.add_argument('assets',type=Path)
    parser.add_argument('output',type=Path)
    args=parser.parse_args()
    package(args.source,args.assets.read_bytes(),args.output)
