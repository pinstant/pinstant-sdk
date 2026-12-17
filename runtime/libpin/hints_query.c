/* hints_query.c - pin_hints_query(): the controller used last, for control
 * hints (pin_hints.h). The kernel's HNT1 side table (OS 7) when there is
 * one; on an older OS input_last_device, with a generation kept here.
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 The Pinstant SDK authors
 */
#include <stddef.h>
#include <string.h>
#include <pinstant/pin.h>
#include <pinstant/pin_input.h>
#include <pinstant/pin_hints.h>

static const struct pin_hints_api *hints_table(void)
{
    static const struct pin_hints_api *t;
    static int looked;
    if (looked) return t;
    looked = 1;
    const struct pin_boot *b = pin_boot_info();
    if (!b || b->size < offsetof(struct pin_boot, get_abi) + sizeof b->get_abi || !b->get_abi) return 0;
    const struct pin_hints_api *a = (const struct pin_hints_api *)b->get_abi(PIN_HINTS_ABI, sizeof *a);
    if (a && a->abi_major == PIN_HINTS_ABI && a->size >= sizeof *a && a->input_hint) t = a;
    return t;
}

int pin_hints_query(struct pin_input_hint *out)
{
    const struct pin_hints_api *t = hints_table();
    memset(out, 0, sizeof *out);
    if (t) {
        struct pin_input_hint k;
        memset(&k, 0, sizeof k);
        if (t->input_hint(&k) == 0) { *out = k; out->size = sizeof *out; return 0; }
    }
    /* Older OS: keyboard or pad, and the pad's kind; no mouse, no layout setting. */
    static uint32_t gen = 1, last_key = 0xFFFFFFFFu;
    int kind = 0, r = pin_input_last_device(&kind);
    out->size = sizeof *out;
    out->flags = PIN_HINT_F_FALLBACK;
    if (r < 0) { out->generation = gen; return r; }
    out->device = r == PIN_INPUT_PAD ? PIN_HINT_DEV_PAD : PIN_HINT_DEV_KEYBOARD;
    out->pad_kind = (uint16_t)kind;
    out->family = (uint8_t)pin_hints_family_of(kind);
    if (kind == PIN_PAD_KIND_SWITCH) out->flags |= PIN_HINT_F_SWAPPED;   /* its default layout */
    uint32_t key = (uint32_t)out->device | (uint32_t)kind << 8 | out->flags << 24;
    if (key != last_key) { last_key = key; gen++; }
    out->generation = gen;
    return 0;
}
