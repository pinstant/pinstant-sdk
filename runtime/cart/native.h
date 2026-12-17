/* SPDX-License-Identifier: MIT
 * Native developer cart interface for Pinstant dashboards and reference hosts. */
#pragma once
#include <stdint.h>
#include <stddef.h>

#define CART_ARM32 1u
#define CART_ARM64 2u
#define CART_X64 3u
#if __BYTE_ORDER__ != __ORDER_LITTLE_ENDIAN__
#error "Only little-endian test hosts are implemented"
#elif defined(__aarch64__)
#define CART_CALL
#define CART_TARGET CART_ARM64
#elif defined(__arm__)
#define CART_CALL __attribute__((pcs("aapcs")))
#define CART_TARGET CART_ARM32
#elif defined(__x86_64__)
#define CART_CALL __attribute__((sysv_abi))
#define CART_TARGET CART_X64
#else
#error "Unknown cart ABI"
#endif
#define CART_DRAW 1u
#define CART_RIGHT 8u

struct cart_api {
    uint32_t size, major, level, features;
    uint32_t (CART_CALL *buttons)(void);
    void (CART_CALL *rect)(float x, float y, float w, float h, uint32_t rgba);
    void (CART_CALL *present)(void);
};
typedef int32_t (CART_CALL *cart_entry)(const struct cart_api *);
_Static_assert(sizeof(struct cart_api)==16+3*sizeof(void*) && offsetof(struct cart_api,rect)==16+sizeof(void*),
               "cart ABI pointer layout");

struct cart_header {
    uint32_t magic, layout, target, major, level, features;
    uint32_t image, memory, entry, fixups, reserved[2];
};
_Static_assert(sizeof(struct cart_header)==48, "cart header");
#define CART_MAGIC 0x31434e50u /* PNC1, little-endian */
