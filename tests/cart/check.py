"""Build one trusted test slice and run it at both board addresses under qemu-arm.
SPDX-License-Identifier: MIT
"""
from hashlib import sha256
from pathlib import Path
from struct import pack, unpack_from
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
COMMON = ['clang','--target=armv7a-none-eabi','-march=armv7-a','-marm','-mfpu=vfpv3-d16',
          '-O2','-ffreestanding','-fno-strict-aliasing','-fno-stack-protector','-nostdlib',
          '-fuse-ld=lld','-Wall','-Wextra','-Werror','-I',HERE.parents[1]/'runtime/cart']


def fixture(elf):
    """Only accepts the test linker's ARM32 layout. Not a general ELF loader."""
    if elf[:6] != b'\x7fELF\x01\x01' or unpack_from('<HH',elf,16) != (3,40):
        raise ValueError('expected a little-endian ARM32 PIE')
    entry,_,shoff = unpack_from('<III',elf,24)
    stride,count,strings = unpack_from('<HHH',elf,46)
    sections = [unpack_from('<10I',elf,shoff+i*stride) for i in range(count)]
    names = sections[strings][4]
    data = bytearray(4096)
    image = memory = 0
    fixups = []
    for idx,kind,flags,addr,off,n,*_ in sections:
        name = elf[names+idx:].split(b'\0',1)[0]
        if kind in (4,9):
            if name != b'.rel.dyn' or kind != 9 or n % 8:
                raise ValueError('unexpected relocation section')
            for pos in range(off,off+n,8):
                location,info = unpack_from('<II',elf,pos)
                if info != 23:  # R_ARM_RELATIVE, no symbol
                    raise ValueError('unsupported relocation')
                fixups.append(location)
        elif name in (b'.text',b'.rodata',b'.data',b'.bss'):
            if addr+n > len(data):
                raise ValueError('fixture exceeds slot')
            memory = max(memory,addr+n)
            if kind != 8:
                data[addr:addr+n] = elf[off:off+n]
                image = max(image,addr+n)
        elif flags & 2 and n and name not in (b'.dynamic',b'.dynsym',b'.dynstr',b'.hash',b'.gnu.hash'):
            raise ValueError(f'unexpected allocated section {name}')
    header = pack('<4s11I',b'PNC1',1,1,1,1,1,image,memory,entry,len(fixups),0,0)
    return header + data[:image] + b''.join(pack('<I',r) for r in sorted(fixups))


def main():
    with tempfile.TemporaryDirectory() as tmp:
        def run(*args):
            subprocess.run(args,cwd=tmp,check=True,timeout=20)
        run(*COMMON,'-mfloat-abi=softfp','-fpie','-Wl,-pie,--no-dynamic-linker,-z,text',
            '-Wl,-T,'+str(HERE/'cart.ld'),HERE/'game.c','-o','game.elf')
        blob = fixture((Path(tmp)/'game.elf').read_bytes())
        (Path(tmp)/'game.pnc').write_bytes(blob)
        print('One ARM32 cart',len(blob),'bytes',sha256(blob).hexdigest(),flush=True)
        for board,addr,abi in [('R40','0x42100000','softfp'),('PS101','0x8a000000','hard')]:
            run(*COMMON,'-mfloat-abi='+abi,'-DSLOT='+addr,'-Wl,--section-start=.slot='+addr,
                HERE/'host.c','-o',board)
            if (Path(tmp)/board).read_bytes().count(blob) != 1:
                raise ValueError('host did not embed exactly one unchanged slice')
            attributes = subprocess.check_output(['readelf','-A',board],cwd=tmp, text=True)
            if ('Tag_ABI_VFP_args: VFP registers' in attributes) != (abi == 'hard'):
                raise ValueError('unexpected host float ABI')
            run('qemu-arm','-cpu','cortex-a7',str(Path(tmp)/board))
            print('PASS',board,addr,abi,'validation, relocation, draw calls and relaunch')


if __name__ == '__main__':
    main()
