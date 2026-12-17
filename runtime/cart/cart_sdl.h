/* SPDX-License-Identifier: MIT
 * Small freestanding SDL timing and allocation subset for Engine 2.0.
 * Bind once at cart entry. No heap or OS imports in the game binary. */
#pragma once
#include "dual.h"
static const struct cart_engine2 *cart_sdl_host;
static uint32_t cart_last_us,cart_ticks,cart_frac;
static inline int cart_sdl_init(const struct cart_api *a){
    cart_sdl_host=cart_engine(a);
    if(!cart_sdl_host)return -1;
    cart_last_us=cart_sdl_host->clock_us();
    cart_ticks=cart_frac=0;
    return 0;
}
static inline uint32_t SDL_GetTicks(void){
    uint32_t now=cart_sdl_host->clock_us(),elapsed=now-cart_last_us;
    cart_last_us=now;
    cart_frac+=elapsed%1000;
    cart_ticks+=elapsed/1000+cart_frac/1000;
    cart_frac%=1000;
    return cart_ticks;
}
static inline void *SDL_malloc(size_t bytes){
    return bytes>UINT32_MAX?NULL:cart_sdl_host->alloc((uint32_t)bytes);
}
static inline void SDL_free(void *p){cart_sdl_host->release(p);}
