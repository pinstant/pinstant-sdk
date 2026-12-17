/* SPDX-License-Identifier: MIT
 * large.py supplies the payload and an independent executable section. */
#include "dual.h"
__asm__(".pushsection .rodata.bundle,\"a\",%progbits\n.balign 16\n"
        "bundle: .incbin \"payload.bin\"\nbundle_end:\n.popsection\n"
        ".pushsection .text.slice,\"ax\",%progbits\n.balign 4096\n"
        "image: .incbin \"" IMAGE "\"\nimage_end:\n.popsection\n");
extern const uint8_t bundle[],bundle_end[],image[],image_end[];
static unsigned frames;
static uint32_t CART_CALL input(void){return frames>=8?32:0;}
static void CART_CALL draw(float x,float y,float w,float h,uint32_t color){}
static void CART_CALL flip(void){frames++;}
static struct cart_engine2 host={
    .pgl.surface.base.v1={sizeof host,1,5,CART_CORE2,input,draw,flip}
};
static int run(void){
    struct cart_slice slice;
    struct cart_level2 *api=&host.pgl.surface.base;
    if(!cart_parse(bundle,(uintptr_t)bundle_end-(uintptr_t)bundle,api,&slice))return 1;
    if(slice.bytes!=(uintptr_t)image_end-(uintptr_t)image)return 2;
    for(unsigned i=0;i<slice.bytes;i++)if(slice.image[i]!=image[i])return 3;
    cart_entry call=(cart_entry)(image+slice.entry);
    return call(&api->v1)||frames!=8;
}
#if defined(__x86_64__)
int main(void){return run();}
#else
void _start(void){
    int rc=run();
#ifdef __arm__
    register int status __asm__("r0")=rc,nr __asm__("r7")=1;
#else
    register long status __asm__("x0")=rc,nr __asm__("x8")=93;
#endif
    __asm__ volatile("svc 0"::"r"(status),"r"(nr):"memory");
    __builtin_unreachable();
}
#endif
