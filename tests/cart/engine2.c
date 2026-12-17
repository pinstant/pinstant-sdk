/* SPDX-License-Identifier: MIT
 * clang -O2 -ffunction-sections -fdata-sections -Isdk/include -Isdk/runtime/cart
 *   sdk/tests/cart/engine2.c -Wl,--gc-sections -o /tmp/engine2 */
#include <assert.h>
#include <stdio.h>
#include "cart_sdl.h"
#include "cart_save.h"
#include "../../runtime/libpinsys/pinsys_engines.c"
static unsigned fake_clock;
static uint32_t tick(void){return fake_clock;}
static unsigned buttons(void){return 0;}
static void rect(float x,float y,float w,float h,uint32_t color){}
static void present(void){}
int main(int argc,char **argv){
    assert(argc==2);
    struct eng providers[2]={
        {.id="old",.n_prov=1,.prov={{.format="pinstant",.api=1}}},
        {.id="new",.n_prov=1,.prov={{.format="pinstant",.api=2}}}};
    engs=providers;n_engs=2;
    struct game g={.format="pinstant",.override="old",.min_api=2};
    assert(select_provider(&g,"old")==1);
    g.min_api=3;assert(select_provider(&g,"new")==-1);
    providers[1].prov[0].api=3;assert(select_provider(&g,"old")==1);
    g.min_api=1;assert(select_provider(&g,"new")==0);
    struct cart_engine2 e={.clock_us=tick};
    struct cart_level2 *host=&e.pgl.surface.base;
    host->v1=(struct cart_api){sizeof e,1,5,CART_CORE2,buttons,rect,present};
    fake_clock=UINT32_MAX-499;
    assert(!cart_sdl_init(&host->v1));
    fake_clock=0;assert(SDL_GetTicks()==0);
    fake_clock=500;assert(SDL_GetTicks()==1);
    static _Alignas(16) unsigned char file[8<<20];
    FILE *f=fopen(argv[1],"rb");assert(f);
    size_t n=fread(file,1,sizeof file,f);assert(fgetc(f)==EOF);fclose(f);
    assert(n>=896);
    unsigned char *raw=file+384;
    n-=640;
    assert(cart_select(raw,n,host));
    host->v1.level=4;assert(!cart_select(raw,n,host));host->v1.level=5;
    host->v1.size=sizeof(struct cart_level4);assert(!cart_select(raw,n,host));host->v1.size=sizeof e;
    struct cart_bundle *b=(void*)raw;
    struct cart_header *arm=(void*)(raw+32+b->asset_bytes);
    struct cart_header *pc=(void*)((unsigned char*)arm+b->arm_bytes);
    uint32_t *tail=(void*)(raw+n-16);
    struct cart_header *pi=(void*)((unsigned char*)pc+tail[2]);
    assert(!cart_has_saves(&host->v1));
    assert(cart_save_key("player-1.dat")&&!cart_save_key("../escape"));
    assert(!cart_save_key("01234567890123456789012345678901"));
    arm->features=pc->features=pi->features=CART_CORE2|CART_SAVE;
    assert(!cart_select(raw,n,host));
    host->v1.features|=CART_SAVE;
    assert(cart_select(raw,n,host));
    assert(!cart_has_saves(&host->v1)); /* missing callbacks */
    pc->features|=CART_AUDIO;
    host->v1.features|=CART_AUDIO;
    assert(!cart_select(raw,n,host));
    arm->features=pi->features=pc->features;
    assert(cart_select(raw,n,host));
    host->v1.features=CART_CORE2;
    assert(!cart_select(raw,n,host));
    puts("PASS provider preference, clock rollover, minimum API, slice and capability checks");
}
