/* SPDX-License-Identifier: MIT
 * Run only the local Tidepool fixture built by mix-cart.sh. */
#include "dual.h"
__asm__(".pushsection .text.cart,\"ax\",%progbits\n"
        ".balign 4096\n.space " CART_PAD "\n"
        "game: .incbin \"game.pcart\"\n"
        "game_end:\n.popsection\n");
extern const uint8_t game[],game_end[];
static unsigned frame,opened,closed,signal_count,accepted,allocated;
static unsigned digest=2166136261u;
static uint32_t pool[16384];
static uint32_t CART_CALL buttons(void){
    return frame>=120?32:(frame==4||frame==30)?16:0;
}
static void CART_CALL rect(float x,float y,float w,float h,uint32_t c){}
static void CART_CALL present(void){frame++;}
static uint32_t CART_CALL clock_us(void){return frame*33333;}
static void *CART_CALL alloc(uint32_t n){
    if(allocated||n>sizeof pool)return NULL;
    allocated=1;return pool;
}
static void CART_CALL release(void *p){if(p==pool)allocated=0;}
static int CART_CALL start(uint32_t rate,uint32_t channels){
    if(rate!=48000||channels!=2)return -1;
    opened++;return rate;
}
static int CART_CALL push(const void *p,uint32_t count){
    const uint16_t *s=p;
    for(unsigned i=0;i<2*count;i++){
        digest=(digest^s[i])*16777619u;
        signal_count+=s[i]!=0;
    }
    accepted+=count;
    return count;
}
static int CART_CALL stop(void){closed++;return 0;}
static struct cart_engine2 host={
    .pgl.surface.base.v1={sizeof host,1,5,CART_CORE2|CART_AUDIO,buttons,rect,present},
    .clock_us=clock_us,.alloc=alloc,.release=release,
    .audio_open=start,.audio_write=push,.audio_close=stop
};
static int test(void){
    struct cart_level2 *api=&host.pgl.surface.base;
    cart_entry entry=cart_select(game,(uintptr_t)game_end-(uintptr_t)game,api);
    return !entry||entry(&api->v1)||frame!=120||opened!=1||closed!=1||
           allocated||signal_count<30000||accepted!=2048+119*33333*48/1000;
}
#if defined(__x86_64__)
#include <stdio.h>
int main(void){
    if(test())return 1;
    return fwrite(&digest,1,4,stdout)!=4;
}
#else
void _start(void){
    int rc=test();
#ifdef __arm__
    register int fd __asm__("r0")=1,bytes __asm__("r2")=4,nr __asm__("r7")=4;
    register void *p __asm__("r1")=&digest;
    __asm__ volatile("svc 0":"+r"(fd):"r"(p),"r"(bytes),"r"(nr):"memory");
    fd=rc;nr=1;
#else
    register long fd __asm__("x0")=1,bytes __asm__("x2")=4,nr __asm__("x8")=64;
    register void *p __asm__("x1")=&digest;
    __asm__ volatile("svc 0":"+r"(fd):"r"(p),"r"(bytes),"r"(nr):"memory");
    fd=rc;nr=93;
#endif
    __asm__ volatile("svc 0"::"r"(fd),"r"(nr):"memory");
    __builtin_unreachable();
}
#endif
