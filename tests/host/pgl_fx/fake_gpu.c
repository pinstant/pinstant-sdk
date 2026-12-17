// fake_gpu.c - host stand-in for pgl_gpu.h, for tests/host/pgl_fx: buffer
// objects are plain memory at made-up GPU addresses, and every submitted job
// is written to the dump (control lists in hex, a hash of every buffer), so a
// test can compare what two builds of the back-end would send to the GPU.
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The Pinstant SDK authors
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "pgl_gpu.h"

#define MAX_BO 4096
static struct { void *map; uint32_t offset, size; int live; } bos[MAX_BO];
static int n_bo;
static uint32_t next_va = 0x00100000;
FILE *fake_dump;
int fake_submits, fake_fail_at = -1, fake_nomem_over;     // test controls
int fake_presents;

int v3d_up(void) { return 1; }
uint32_t v3d_pool_used(void) { return 0; }
uint32_t v3d_pool_size(void) { return 454u << 20; }
int v3d_bo_create_flags(struct v3d_bo *bo, uint32_t size, uint32_t flags)
{
    (void)flags;
    memset(bo, 0, sizeof *bo);
    if (n_bo == MAX_BO || (fake_nomem_over && size > (uint32_t)fake_nomem_over)) return -1;
    size = (size + 4095u) & ~4095u;
    bo->map = calloc(1, size);
    bo->offset = next_va;
    bo->size = size;
    bo->handle = (uint32_t)(n_bo + 1);
    next_va += size + 4096;
    bos[n_bo].map = bo->map; bos[n_bo].offset = bo->offset; bos[n_bo].size = size; bos[n_bo].live = 1;
    n_bo++;
    return 0;
}
void v3d_bo_free(struct v3d_bo *bo)
{
    if (bo->handle) { bos[bo->handle - 1].live = 0; free(bos[bo->handle - 1].map); bos[bo->handle - 1].map = 0; }
    memset(bo, 0, sizeof *bo);
}
static const uint8_t *va_ptr(uint32_t va, uint32_t len)
{
    for (int i = 0; i < n_bo; i++)
        if (bos[i].live && va >= bos[i].offset && va + len <= bos[i].offset + bos[i].size)
            return (const uint8_t *)bos[i].map + (va - bos[i].offset);
    return 0;
}
static void hex(const char *tag, uint32_t a, uint32_t b)
{
    const uint8_t *p = va_ptr(a, b - a);
    fprintf(fake_dump, "%s %08x %u ", tag, a, b - a);
    if (!p) fprintf(fake_dump, "UNMAPPED");
    else for (uint32_t i = 0; i < b - a; i++) fprintf(fake_dump, "%02x", p[i]);
    fprintf(fake_dump, "\n");
}
int v3d_submit_cl(const struct v3d_submit_cl *s, uint32_t timeout_ms)
{
    (void)timeout_ms;
    int n = fake_submits++;
    if (fake_dump) {
        fprintf(fake_dump, "SUBMIT %d qma=%08x qms=%u qts=%08x\n", n, s->qma, s->qms, s->qts);
        hex("BCL", s->bcl_start, s->bcl_end);
        hex("RCL", s->rcl_start, s->rcl_end);
        for (int i = 0; i < n_bo; i++) {
            if (!bos[i].live) continue;
            uint64_t h = 1469598103934665603ull, hp = h;
            const uint8_t *p = bos[i].map;
            for (uint32_t k = 0; k < bos[i].size; k++) { h = (h ^ p[k]) * 1099511628211ull; if (k == 1023) hp = h; }
            fprintf(fake_dump, "BO %d %08x %u %016llx %016llx\n", i, bos[i].offset, bos[i].size,
                    (unsigned long long)h, (unsigned long long)hp);
        }
        fprintf(fake_dump, "END\n");
    }
    return n == fake_fail_at ? -5 : 0;
}
// raw bytes at a GPU address (for the test's own checks)
const void *fake_va(uint32_t va, uint32_t len) { return va_ptr(va, len); }
int fake_bo_dump(FILE *f)
{
    for (int i = 0; i < n_bo; i++) if (bos[i].live) fprintf(f, "LIVE %d %08x %u\n", i, bos[i].offset, bos[i].size);
    return n_bo;
}
void pgl_log(const char *s) { if (fake_dump) fprintf(fake_dump, "LOG %s", s); }
double pgl_time(void) { static double t; return t += 0.001; }
void pgl_present_bo(const struct v3d_bo *bo, int w, int h, int pitch) { (void)bo; (void)w; (void)h; (void)pitch; fake_presents++; }
int pgl_filter;
void (*pgl_present_hook)(void *pixels, int w, int h, int pitch);

// pgl_swap keeps the heartbeat on a skipped frame (pin.h)
void pin_yield(void) { }
