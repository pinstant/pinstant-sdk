/* SPDX-License-Identifier: MIT
 * A single cart for both hosts. Exercise .data, a pointer relocation, .bss,
 * input and floating-point calls through the engine table. */
#include "arm32.h"
static float x = 1.25f;
static float *volatile position = &x;
static volatile unsigned frames;

int32_t CART_CALL cart_main(const struct cart_api *api) {
    if (frames || position != &x) return -1;
    for (; frames < 3; ++frames) {
        if (api->buttons() & CART_RIGHT) *position += 0.5f;
        api->rect(*position, 2.5f, 3.75f, 4.0f, 0x102030ff);
        api->present();
    }
    return 0;
}
