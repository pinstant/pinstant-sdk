// Compare packed 4x4 transfers against independent single pixel updates.
// SPDX-License-Identifier: MIT
#include <assert.h>
#include "../../../runtime/pgl/pgl_v3d.c"

static void compare(int xor_mode, int x, int y, int w, int h)
{
    enum { stride=976, height=768, bytes=stride*height*4+65536 };
    static uint32_t src[stride*height];
    static uint32_t tiles[bytes/4], single[bytes/4];
    memset(tiles,0x42,sizeof tiles);
    memset(single,0x42,sizeof single);
    for (unsigned i=0;i<stride*height;i++) src[i]=i*54991u;
    struct vtex t={0};
    t.padded_h[0]=height;
    t.tiling[0]=xor_mode ? T_UIF_XOR : T_UIF_NO_XOR;
    t.offset[0]=4096;
    t.bo.map=tiles;
    store_level(&t,0,src,stride,x,y,w,h);
    t.bo.map=single;
    for (int j=y;j<y+h;++j)
        for (int i=x;i<x+w;++i) store_level(&t,0,src,stride,i,j,1,1);
    assert(!memcmp(tiles,single,bytes));
}

static uint32_t last_handle;
static int resolve(uint32_t handle, uint32_t offset, uint32_t w, uint32_t h, uint32_t radius, uint64_t *serial)
{
    assert(handle && offset && !(offset&4095));
    assert(w==960 && h==540 && radius==20);
    last_handle=handle;
    if (*serial==42) return 1;
    *serial=42;
    return 0;
}

static void live(void)
{
    struct pin_live_surface_api api = {.abi_major=PIN_LIVE_SURFACE_ABI, .resolve_uif=resolve};
    pgl_init(1920,1080);
    GLuint names[2];
    glGenTextures(2,names);
    uint64_t serial=0;
    assert(pgl_live_texture(names[0],&api,960,540,20,&serial)<0 && !serial);
    api.size=sizeof api;
    assert(pgl_live_texture(names[0],&api,960,540,20,&serial)==0 && serial==42);
    uint32_t a=last_handle;
    assert(pgl_live_texture(names[1],&api,960,540,20,&serial)==1 && last_handle!=a);
    uint32_t b=last_handle;
    serial=0;
    assert(pgl_live_texture(names[1],&api,960,540,20,&serial)==0 && last_handle==b);
    assert(pgl_live_texture(names[1],&api,480,270,20,&serial)<0);
    assert(pgl_live_texture(names[0],&api,960,540,271,&serial)<0);
    assert(pgl_live_texture(0,&api,960,540,20,&serial)<0);
    assert(pgl_live_texture(names[0],&api,960,540,20,NULL)<0);
    glDeleteTextures(2,names);
    pgl_shutdown();
}

int main(void)
{
    live();
    for (int mode=0;mode<2;++mode) {
        compare(mode,0,0,960,540);
        compare(mode,12,28,480,272);
        compare(mode,7,13,480,270);
    }
    puts("PGL streaming texture uploads match individual pixels");
    return 0;
}
