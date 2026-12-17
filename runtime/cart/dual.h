/* SPDX-License-Identifier: MIT
 * The host verifies the cart and publishes its executable
 * memory. Position-independent slices are copied fresh per launch. */
#pragma once
#include "native.h"
#define CART_ASSETS 2u
struct cart_level2 {
    struct cart_api v1;
    const uint8_t *assets;
    uint32_t bytes;
};
#define CART_SURFACE 4u
struct cart_level3 {
    struct cart_level2 base;
    uint32_t *pixels; /* 0x00RRGGBB, retained until the next launch */
    uint32_t width,height,stride;
    uint32_t held,pressed,released,delta_us;
};
#define CART_PGL 8u
#define CART_DEPTH 1u
#define CART_BLEND 2u
#define CART_CULL_BACK 4u
/* Clip-space coordinates, normalized UV and float RGBA. */
struct cart_vertex { float x,y,z,w,s,t,r,g,b,a; };
struct cart_level4 {
    struct cart_level3 surface;
    int (CART_CALL *begin)(uint32_t rgba);
    int (CART_CALL *texture)(unsigned id,unsigned w,unsigned h,const uint32_t *rgba);
    int (CART_CALL *draw)(const struct cart_vertex *,unsigned count,unsigned texture,unsigned flags);
    int (CART_CALL *finish)(void);
};
/* Engine 2.0 retains the ABI 1 prefix. Level 5 is the first 2.x level. */
#define CART_SERVICES 16u
#define CART_SAVE 32u
#define CART_AUDIO 64u
#define CART_UDP 128u
#define CART_CORE2 31u
struct cart_engine2 {
    struct cart_level4 pgl;
    uint32_t (CART_CALL *clock_us)(void);
    void *(CART_CALL *alloc)(uint32_t);
    void (CART_CALL *release)(void *);
    int (CART_CALL *save_read)(const char *,void *,uint32_t);
    int (CART_CALL *save_write)(const char *,const void *,uint32_t);
    int (CART_CALL *audio_open)(uint32_t rate,uint32_t channels);
    int (CART_CALL *audio_write)(const void *,uint32_t frames);
    int (CART_CALL *audio_close)(void);
    int (CART_CALL *udp_open)(uint16_t port);
    int (CART_CALL *udp_send)(int,uint32_t,uint16_t,const void *,uint32_t);
    int (CART_CALL *udp_recv)(int,void *,uint32_t,uint32_t *,uint16_t *);
    int (CART_CALL *udp_close)(int);
};
static inline const struct cart_engine2 *cart_engine(const struct cart_api *a){
    return a && a->major==1 && a->level>=5 && a->size>=sizeof(struct cart_engine2) &&
           (a->features&CART_CORE2)==CART_CORE2 ? (const struct cart_engine2 *)a : NULL;
}
struct cart_bundle {
    uint32_t magic, version, size, asset_bytes, arm_bytes, x64_bytes, reserved[2];
};
struct cart_slice {const uint8_t *image; uint32_t bytes,entry;};
static inline cart_entry cart_parse(const uint8_t *raw,uint32_t len,struct cart_level2 *api,
                                    struct cart_slice *slice){
    if(!raw || (uintptr_t)raw%16 || len<32 || !api || api->v1.size<sizeof *api ||
       api->v1.major!=1 || api->v1.level<2 || !api->v1.buttons || !api->v1.rect ||
       !api->v1.present) return 0;
    const struct cart_bundle *b=(const void*)raw;
    if(b->magic!=0x54524350 || b->version!=1 || b->size!=len ||
       b->reserved[0] || b->reserved[1] || !b->asset_bytes ||
       (b->asset_bytes|b->arm_bytes|b->x64_bytes)%16 ||
       b->asset_bytes>len-32 || b->arm_bytes>len-32-b->asset_bytes ||
       b->x64_bytes!=len-32-b->asset_bytes-b->arm_bytes) return 0;
    const uint8_t *p=raw+32+b->asset_bytes;
    const uint32_t *tail=(const void*)(raw+len-16);
    int extended=tail[0]==0x58343650u; /* P64X */
    if(extended && (tail[1]!=1 || tail[2]<64 || tail[3]<64 ||
       (tail[2]|tail[3])%16 || tail[2]>b->x64_bytes ||
       b->x64_bytes-tail[2]<16 || tail[3]!=b->x64_bytes-tail[2]-16))return 0;
    cart_entry selected=0;
    for(unsigned i=0;i<(extended?3u:2u);i++){
        uint32_t target=i==2?CART_ARM64:i?CART_X64:CART_ARM32;
        uint32_t n=i==2?tail[3]:i?b->x64_bytes:b->arm_bytes;
        uint32_t extent=(i==1&&extended)?tail[2]:n;
        const struct cart_header *h=(const void*)p;
        if(n<=sizeof *h || h->magic!=CART_MAGIC || h->layout!=1 || h->target!=target ||
           h->major!=1 || h->level<2 || h->level>5 || h->level>api->v1.level ||
           (i && h->level!=((const struct cart_header*)(raw+32+b->asset_bytes))->level) ||
           (h->level==3 && api->v1.size<sizeof(struct cart_level3)) ||
           (h->level==4 && api->v1.size<sizeof(struct cart_level4)) ||
           (h->level==5 && (!extended || !cart_engine(&api->v1) ||
             (h->features&CART_CORE2)!=CART_CORE2 || (h->features&~255u))) ||
           (h->level<5 && h->features!=((1u<<h->level)-1)) ||
           (i && h->features!=((const struct cart_header*)(raw+32+b->asset_bytes))->features) ||
           (h->features & ~api->v1.features) || h->fixups || h->reserved[0] || h->reserved[1] ||
           h->image!=n-sizeof *h || h->memory!=h->image || h->entry%4 ||
           h->entry>extent-sizeof *h-4) return 0;
        if(target==CART_TARGET){
            if(slice)*slice=(struct cart_slice){p+sizeof *h,extent-sizeof *h,h->entry};
            else if(target==CART_ARM64 && (uintptr_t)(h+1)%4096)return 0;
            selected=(cart_entry)(p+sizeof *h+h->entry);
        }
        p+=extent;
    }
    api->assets=raw+32;api->bytes=b->asset_bytes;
    return selected;
}
static inline cart_entry cart_select(const uint8_t *raw,uint32_t len,struct cart_level2 *api){
    return cart_parse(raw,len,api,NULL);
}
