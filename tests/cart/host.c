/* SPDX-License-Identifier: MIT
 * Linux user-mode QEMU fixture only. No board MMIO or real firmware.
 * The special test slot has execute permission only inside this test ELF. */
#include "arm32.h"
__asm__(".pushsection .slot,\"awx\",%progbits\n"
        ".balign 16\n"
        "slot: .space 4096\n"
        ".popsection\n"
        ".pushsection .data\n"
        ".balign 4\n"
        "slice: .incbin \"game.pnc\"\n"
        "end_slice:\n"
        ".popsection\n");
extern uint8_t slot[],slice[],end_slice[];
static unsigned frames, draws, failed;
static uint32_t CART_CALL buttons(void) { return frames == 1 ? 0 : CART_RIGHT; }
static void CART_CALL rect(float x,float y,float w,float h,uint32_t rgba) {
    if (draws != frames || x != (frames == 2 ? 2.25f : 1.75f) ||
        y != 2.5f || w != 3.75f || h != 4.0f || rgba != 0x102030ff) failed = 1;
    draws++;
}
static void CART_CALL present(void) { frames++; }

static int run(void) {
    struct cart_api api = {sizeof(api),1,1,CART_DRAW,buttons,rect,present};
    struct cart_header *h = (void*)slice;
    uint32_t size = (uintptr_t)end_slice - (uintptr_t)slice;
    if ((uintptr_t)slot != SLOT || h->fixups != 1) return 1;
    slot[0]=0xa5;
#define LOAD(n) cart_load(slice,n,slot,4096,&api)
#define REJECT(field,bad,n) do { uint32_t saved = field; field = bad; \
    if (LOAD(size) || slot[0] != 0xa5) return n; field = saved; } while (0)
    REJECT(h->target,2,2);
    REJECT(h->level,2,3);
    REJECT(api.size,16,4);
    REJECT(api.features,0,5);
    REJECT(h->memory,4097,6);
    REJECT(h->entry,h->image,7);
    uint32_t *fixup = (void*)(slice + size - 4);
    REJECT(*fixup,h->image,8);
    REJECT(h->fixups,0xffffffff,9);
    REJECT(h->major,2,10);
    REJECT(h->layout,2,14);
    REJECT(h->magic,0,15);
    REJECT(h->level,0,16);
    REJECT(h->reserved[0],1,17);
    REJECT(h->features,0x80000000u,18);
    uint32_t *addend = (void*)(slice + sizeof(*h) + *fixup);
    REJECT(*addend,h->memory,19);
    REJECT(h->entry,1,20);
    REJECT(h->image,0xffffffffu,21);
    if (LOAD(size-1) || LOAD(4) || slot[0] != 0xa5) return 11;
    for (unsigned i=0;i<2;i++) {
        frames=draws=0;
        api.level=1+i;
        cart_entry entry=LOAD(size);
        if (!entry || entry(&api) || failed || draws != 3 || frames != 3) return 12+i;
    }
    return 0;
}
void _start(void) {
    register int status __asm__("r0") = run();
    register int exit_nr __asm__("r7") = 1;
    __asm__ volatile("svc 0" :: "r"(status),"r"(exit_nr) : "memory");
    __builtin_unreachable();
}
