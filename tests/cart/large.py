"""Build a signed large-cart fixture with the existing local test key."""
import json
from pathlib import Path
import sys
import struct
import subprocess
import tempfile

sdk = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(sdk/'tools'))
from cartkit import publish, store_package, LIMIT

out = Path(sys.argv[1]).resolve()
with tempfile.TemporaryDirectory() as tmp:
    src = Path(tmp)
    (src/'cart.json').write_text(json.dumps(dict(
        id='org.pinstant.large', version=1, engine='2.0', title='Large cart test',
        creator='Pinstant', category='Arcade', release='1.0', art='font',
        description='Check the last byte of shared artwork before drawing.')))
    (src/'assets').mkdir()
    (src/'assets/atlas.bin').write_bytes(bytes(1024*1024)+b'Z')
    (src/'game.c').write_text("""
#include "cart_assets.h"
int32_t CART_CALL cart_main(const struct cart_api *a){
    const struct cart_level2 *g=(const void*)a;
    uint32_t n;
    if(cart_asset(g,"missing",0))return 1;
    const uint8_t *p=cart_asset(g,"atlas.bin",&n);
    if(!p||n!=1048577||p[n-1]!=90)return 2;
    while(!(a->buttons()&32)){
        a->rect(0,0,320,240,0x168050ff);
        a->present();
    }
    return 0;
}
""")
    publish(src,out)
    cart=out/'org.pinstant.large-1.pcart'
    assert (1<<20)<cart.stat().st_size<=LIMIT
    assert json.loads(cart.with_suffix('.json').read_text())['format_api']==3
    store_package(cart,out,'pinstant','MIT',3)
    payload=cart.read_bytes()[384:-256]
    (src/'payload.bin').write_bytes(payload)
    art,arm=struct.unpack_from('<II',payload,12)
    x64,a64=struct.unpack_from('<II',payload,len(payload)-8)
    pos=32+art
    for name,length,flags,runner in [
        ('x64',x64,[],[]),
        ('arm',arm,['--target=armv7a-none-eabi','-marm','-mfpu=neon-vfpv4','-mfloat-abi=hard'],['qemu-arm','-cpu','cortex-a7']),
        ('a64',a64,['--target=aarch64-none-elf'],['qemu-aarch64'])]:
        start={'x64':pos+arm,'arm':pos,'a64':pos+arm+x64}[name]
        (src/f'{name}.bin').write_bytes(payload[start+48:start+length])
        if runner:flags.extend(['-ffreestanding','-nostdlib','-fuse-ld=lld'])
        subprocess.run(['clang','-O2',*flags,f'-DIMAGE="{name}.bin"','-I',sdk/'runtime/cart',
                        sdk/'tests/cart/large.c','-o',name],cwd=src,check=True)
        subprocess.run([*runner,'./'+name],cwd=src,check=True,timeout=15)
        print('PASS selected image and shared assets on',name)
    # A second named entry costs 64 directory bytes in addition to its data.
    space=LIMIT-cart.stat().st_size-64
    (src/'assets/pad.bin').write_bytes(bytes(space))
    publish(src,out/'boundary')
    assert (out/'boundary'/cart.name).stat().st_size==LIMIT
    (src/'assets/atlas.bin').write_bytes(bytes(LIMIT))
    try:
        publish(src,out)
    except ValueError as exc:
        assert 'oversized' in str(exc)
    else:
        raise AssertionError('oversized file accepted')
