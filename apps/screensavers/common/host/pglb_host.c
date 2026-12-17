/*
 * pglb_host.c - a small software back-end for pgl (runtime/pgl/pgl.c) so
 * the screensavers run on a PC: perspective-correct triangles, depth test,
 * bilinear textures (MODULATE), blending, culling. Slow and simple; it only
 * renders the frames the harness dumps (host.c sets host_draw_enabled).
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 The Pinstant SDK authors
 */
#include <GL/gl.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "pgl_backend.h"

int host_draw_enabled = 1;
uint32_t *host_color;                 /* RGBA8, byte 0 = R, row 0 = top */
int host_w, host_h;
void host_frame_done(void);           /* host.c */

static float *depth;
static struct pgl_vtx *vbuf;
static int vused, vcap = 1 << 20;

char pgl_hud[160];
void (*pgl_present_hook)(void *pixels, int w, int h, int pitch);
int pgl_filter;
void (*pgl_present_override)(const void *buf, int w, int h, int pitch);

int pglb_init(int w, int h)
{
    host_w = w; host_h = h;
    host_color = calloc((size_t)w * h, 4);
    depth = calloc((size_t)w * h, 4);
    if (!vbuf) vbuf = malloc((size_t)vcap * sizeof *vbuf);
    return 0;
}
void pglb_begin_frame(void) { vused = 0; }
struct pgl_vtx *pglb_alloc(int n)
{
    if (vused + n > vcap) return 0;
    struct pgl_vtx *v = vbuf + vused;
    vused += n;
    return v;
}
void pglb_clear(unsigned mask, const float c[4], float d)
{
    if (!host_draw_enabled) return;
    if (mask & GL_COLOR_BUFFER_BIT) {
        uint32_t px = (uint32_t)(c[0] * 255 + .5f) | (uint32_t)(c[1] * 255 + .5f) << 8 |
                      (uint32_t)(c[2] * 255 + .5f) << 16 | (uint32_t)(c[3] * 255 + .5f) << 24;
        for (int i = 0; i < host_w * host_h; i++) host_color[i] = px;
    }
    if (mask & GL_DEPTH_BUFFER_BIT) for (int i = 0; i < host_w * host_h; i++) depth[i] = d;
}
int pglb_live_texture(struct pgl_tex *t, const struct pin_live_surface_api *api, unsigned radius, uint64_t *serial)
{
    (void)t; (void)api; (void)radius; (void)serial;
    return -1;
}
void pglb_tex_update(struct pgl_tex *t, int l, int x, int y, int w, int h) { (void)t; (void)l; (void)x; (void)y; (void)w; (void)h; }
void pglb_tex_delete(struct pgl_tex *t) { (void)t; }
void pglb_end_frame(void) { host_frame_done(); pglb_presented = 1; }
void pglb_finish(void) {}
void pglb_shutdown(void) { free(host_color); free(depth); host_color = 0; depth = 0; }

static void texel(const struct pgl_tex *t, int x, int y, float o[4])
{
    int w = t->w[0], h = t->h[0];
    if (t->wrap_s == GL_REPEAT) x = ((x % w) + w) % w; else x = x < 0 ? 0 : x >= w ? w - 1 : x;
    if (t->wrap_t == GL_REPEAT) y = ((y % h) + h) % h; else y = y < 0 ? 0 : y >= h ? h - 1 : y;
    uint32_t p = t->data[0][y * w + x];
    o[0] = (p & 255) / 255.f; o[1] = (p >> 8 & 255) / 255.f; o[2] = (p >> 16 & 255) / 255.f; o[3] = (p >> 24) / 255.f;
}
static void sample(const struct pgl_tex *t, float s, float u, float o[4])
{
    if (!t || !t->data[0]) { o[0] = o[1] = o[2] = o[3] = 1; return; }
    float x = s * t->w[0] - .5f, y = u * t->h[0] - .5f;
    if (t->mag_filter == GL_NEAREST) { texel(t, (int)floorf(x + .5f), (int)floorf(y + .5f), o); return; }
    int x0 = (int)floorf(x), y0 = (int)floorf(y);
    float fx = x - x0, fy = y - y0, a[4], b[4], c[4], d[4];
    texel(t, x0, y0, a); texel(t, x0 + 1, y0, b); texel(t, x0, y0 + 1, c); texel(t, x0 + 1, y0 + 1, d);
    for (int i = 0; i < 4; i++) o[i] = (a[i] * (1 - fx) + b[i] * fx) * (1 - fy) + (c[i] * (1 - fx) + d[i] * fx) * fy;
}
static float factor(unsigned f, int ch, const float s[4], const float d[4])
{
    switch (f) {
    case GL_ZERO: return 0;
    case GL_ONE: return 1;
    case GL_SRC_ALPHA: return s[3];
    case GL_ONE_MINUS_SRC_ALPHA: return 1 - s[3];
    case GL_DST_ALPHA: return d[3];
    case GL_ONE_MINUS_DST_ALPHA: return 1 - d[3];
    case GL_SRC_COLOR: return s[ch];
    case GL_ONE_MINUS_SRC_COLOR: return 1 - s[ch];
    case GL_DST_COLOR: return d[ch];
    case GL_ONE_MINUS_DST_COLOR: return 1 - d[ch];
    default: return 1;
    }
}
static int dtest(unsigned f, float z, float d)
{
    switch (f) {
    case GL_NEVER: return 0;
    case GL_LESS: return z < d;
    case GL_LEQUAL: return z <= d;
    case GL_EQUAL: return z == d;
    case GL_GREATER: return z > d;
    case GL_GEQUAL: return z >= d;
    case GL_NOTEQUAL: return z != d;
    default: return 1;
    }
}

struct sv { float x, y, z, iw, s, t, c[4]; };

static void tri(const struct pgl_state *st, const struct pgl_vtx *v0, const struct pgl_vtx *v1, const struct pgl_vtx *v2)
{
    const struct pgl_vtx *in[3] = { v0, v1, v2 };
    struct sv p[3];
    for (int i = 0; i < 3; i++) {
        const struct pgl_vtx *v = in[i];
        if (v->w <= 1e-6f) return;                   /* no near clipping: drop */
        float iw = 1 / v->w;
        p[i].x = st->vp_x + (v->x * iw + 1) * .5f * st->vp_w;
        p[i].y = host_h - (st->vp_y + (v->y * iw + 1) * .5f * st->vp_h);
        p[i].z = st->depth_n + (v->z * iw + 1) * .5f * (st->depth_f - st->depth_n);
        p[i].iw = iw;
        p[i].s = v->s * iw; p[i].t = v->t * iw;
        p[i].c[0] = v->r * iw; p[i].c[1] = v->g * iw; p[i].c[2] = v->b * iw; p[i].c[3] = v->a * iw;
    }
    float area = (p[1].x - p[0].x) * (p[2].y - p[0].y) - (p[2].x - p[0].x) * (p[1].y - p[0].y);
    if (fabsf(area) < 1e-8f) return;
    /* screen y points down: counter-clockwise in GL = negative area here */
    if (st->cull) {
        int front = area < 0;
        if (st->cull == 3 || (st->cull == 2 && !front) || (st->cull == 1 && front)) return;   /* 1 front, 2 back, 3 both */
    }
    int x0 = (int)floorf(fminf(p[0].x, fminf(p[1].x, p[2].x))), x1 = (int)ceilf(fmaxf(p[0].x, fmaxf(p[1].x, p[2].x)));
    int y0 = (int)floorf(fminf(p[0].y, fminf(p[1].y, p[2].y))), y1 = (int)ceilf(fmaxf(p[0].y, fmaxf(p[1].y, p[2].y)));
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > host_w) x1 = host_w;
    if (y1 > host_h) y1 = host_h;
    float ia = 1 / area;
    int tex = st->variant != PGL_V_COLOR;
    for (int y = y0; y < y1; y++)
        for (int x = x0; x < x1; x++) {
            float px = x + .5f, py = y + .5f;
            float w0 = ((p[1].x - px) * (p[2].y - py) - (p[2].x - px) * (p[1].y - py)) * ia;
            float w1 = ((p[2].x - px) * (p[0].y - py) - (p[0].x - px) * (p[2].y - py)) * ia;
            float w2 = 1 - w0 - w1;
            if (w0 < 0 || w1 < 0 || w2 < 0) continue;
            float z = w0 * p[0].z + w1 * p[1].z + w2 * p[2].z;
            int i = y * host_w + x;
            if (st->depth_test && !dtest(st->depth_func, z, depth[i])) continue;
            float iw = w0 * p[0].iw + w1 * p[1].iw + w2 * p[2].iw, w = 1 / iw;
            float s[4], tc[4];
            for (int k = 0; k < 4; k++) s[k] = (w0 * p[0].c[k] + w1 * p[1].c[k] + w2 * p[2].c[k]) * w;
            if (tex) {
                sample(st->tex, (w0 * p[0].s + w1 * p[1].s + w2 * p[2].s) * w, (w0 * p[0].t + w1 * p[1].t + w2 * p[2].t) * w, tc);
                for (int k = 0; k < 4; k++) s[k] *= tc[k];
                if (st->variant == PGL_V_TEX_ATEST && s[3] < .5f) continue;
            }
            uint32_t dp = host_color[i];
            float d[4] = { (dp & 255) / 255.f, (dp >> 8 & 255) / 255.f, (dp >> 16 & 255) / 255.f, (dp >> 24) / 255.f }, o[4];
            for (int k = 0; k < 4; k++) {
                o[k] = st->blend ? s[k] * factor(st->blend_src, k, s, d) + d[k] * factor(st->blend_dst, k, s, d) : s[k];
                if (!(st->color_mask >> k & 1)) o[k] = d[k];
                o[k] = o[k] < 0 ? 0 : o[k] > 1 ? 1 : o[k];
            }
            host_color[i] = (uint32_t)(o[0] * 255 + .5f) | (uint32_t)(o[1] * 255 + .5f) << 8 |
                            (uint32_t)(o[2] * 255 + .5f) << 16 | (uint32_t)(o[3] * 255 + .5f) << 24;
            if (st->depth_test && st->depth_write) depth[i] = z;
        }
}

void pglb_draw(const struct pgl_state *st, struct pgl_vtx *v, int count)
{
    if (!host_draw_enabled) return;
    for (int i = 0; i + 2 < count; i += 3) tri(st, &v[i], &v[i + 1], &v[i + 2]);
}

// the host draws at the full size
int pglb_render_size(int w, int h) { (void)w; (void)h; return 0; }
