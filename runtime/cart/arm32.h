#pragma once
#include "native.h"
#if CART_TARGET != CART_ARM32
#error "Requires ARM32"
#endif

/* Input is an aligned, immutable, trusted ARM32 slice, separate from slot.
 * Validate the entire relocation list before modifying the destination.
 * The engine is responsible for trust, page permissions and cache sync. */
static inline cart_entry cart_load(const void *src, uint32_t bytes,
                                   uint8_t *slot, uint32_t limit,
                                   const struct cart_api *api) {
    if (!src || !slot || !api || (uintptr_t)src % 4 || (uintptr_t)slot % 16 ||
        bytes < sizeof(struct cart_header)) return 0;
    const struct cart_header *h = src;
    if (h->magic != CART_MAGIC || h->layout != 1 || h->target != CART_ARM32 ||
        h->reserved[0] || h->reserved[1] ||
        api->size < sizeof(*api) || h->major != 1 || api->major != 1 ||
        !h->level || h->level > api->level || (h->features & ~api->features) ||
        !api->buttons || !api->present || ((h->features & CART_DRAW) && !api->rect))
        return 0;
    uint32_t payload = bytes - sizeof(*h);
    if (h->image < 4 || h->image % 4 || h->image > payload ||
        h->memory < h->image || h->memory > limit ||
        h->memory > UINTPTR_MAX - (uintptr_t)slot ||
        h->entry % 4 || h->entry > h->image - 4 ||
        payload % 4 || h->fixups != (payload - h->image) / 4) return 0;
    const uint32_t *image = (const uint32_t *)(h + 1);
    const uint32_t *offsets = image + h->image / 4;
    for (uint32_t i = 0; i < h->fixups; ++i) {
        uint32_t o = offsets[i];
        if (o % 4 || o > h->image - 4 || (i && o <= offsets[i-1]) ||
            image[o/4] >= h->memory) return 0;
    }
    for (uint32_t i = 0; i < h->image; ++i) slot[i] = ((const uint8_t *)image)[i];
    for (uint32_t i = h->image; i < h->memory; ++i) slot[i] = 0;
    for (uint32_t i = 0; i < h->fixups; ++i) {
        uint32_t n = offsets[i]/4;
        ((uint32_t *)slot)[n] = (uintptr_t)slot + image[n];
    }
    return (cart_entry)(slot + h->entry);
}
