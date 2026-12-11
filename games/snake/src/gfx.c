/*
 * gfx.c - the 2D layer over a backend: builds the texture (font atlas +
 * anti-aliased discs + a soft glow + a white texel) and turns rectangles,
 * rounded rectangles and text into quads.
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 The Pinstant SDK authors
 */
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "gfx.h"
#include "font_atlas.h"

#define TW FONT_ATLAS_W
#define TH FONT_ATLAS_H

/* shapes live below the glyphs (the font uses y < 640) */
#define SHAPES_Y 640
static const int disc_r[5]  = { 8, 16, 32, 64, 128 };
static const int disc_x[5]  = { 776, 728, 648, 512, 0 };   /* regions of 2R+4 px */
#define GLOW_X 264
#define GLOW_S 240
#define WHITE_X 800

rgba_t col_alpha(rgba_t c, float a)
{
    float al = (float)(c >> 24) * a;
    if (al < 0) al = 0;
    if (al > 255) al = 255;
    return (c & 0xFFFFFFu) | ((uint32_t)(al + 0.5f) << 24);
}

rgba_t col_mix(rgba_t a, rgba_t b, float t)
{
    if (t <= 0) return a;
    if (t >= 1) return b;
    rgba_t o = 0;
    for (int s = 0; s < 32; s += 8) {
        float x = (float)((a >> s) & 255), y = (float)((b >> s) & 255);
        o |= (uint32_t)(x + (y - x) * t + 0.5f) << s;
    }
    return o;
}

void gfx_init(void)
{
    uint8_t *t = calloc((size_t)TW * TH, 4);
    for (int i = 0; i < TW * TH; i++) {
        t[i * 4 + 0] = t[i * 4 + 1] = t[i * 4 + 2] = 255;
        t[i * 4 + 3] = font_atlas[i];
    }
    for (int d = 0; d < 5; d++) {
        int R = disc_r[d], S = 2 * R + 4;
        for (int y = 0; y < S; y++)
            for (int x = 0; x < S; x++) {
                float dx = x + 0.5f - (R + 2), dy = y + 0.5f - (R + 2);
                float a = R - sqrtf(dx * dx + dy * dy) + 0.5f;
                a = a < 0 ? 0 : a > 1 ? 1 : a;
                t[((SHAPES_Y + y) * TW + disc_x[d] + x) * 4 + 3] = (uint8_t)(a * 255);
            }
    }
    for (int y = 0; y < GLOW_S; y++)
        for (int x = 0; x < GLOW_S; x++) {
            float dx = (x + 0.5f) / GLOW_S * 2 - 1, dy = (y + 0.5f) / GLOW_S * 2 - 1;
            float r2 = dx * dx + dy * dy;
            float a = r2 >= 1 ? 0 : (float)exp(-r2 * 4.0) * (1 - r2);
            t[((SHAPES_Y + y) * TW + GLOW_X + x) * 4 + 3] = (uint8_t)(a * 255);
        }
    for (int y = 0; y < 16; y++)
        for (int x = 0; x < 16; x++)
            t[((SHAPES_Y + y) * TW + WHITE_X + x) * 4 + 3] = 255;
    gfxb_init(t, TW, TH);
    free(t);
}

void gfx_begin(rgba_t clear) { gfxb_begin(clear); }
void gfx_end(void) { gfxb_end(); }
void gfx_shutdown(void) { gfxb_shutdown(); }

#define WU ((WHITE_X + 8) / (float)TW)
#define WV ((SHAPES_Y + 8) / (float)TH)

void gfx_rect(float x, float y, float w, float h, rgba_t c)
{
    if (w <= 0 || h <= 0) return;
    gfxb_quad(x, y, x + w, y + h, WU, WV, WU, WV, c, c);
}

void gfx_vgrad(float x, float y, float w, float h, rgba_t top, rgba_t bottom)
{
    if (w <= 0 || h <= 0) return;
    gfxb_quad(x, y, x + w, y + h, WU, WV, WU, WV, top, bottom);
}

static void disc_uv(float r, int *R, float *u0, float *v0, float *uc, float *vc, float *u1, float *v1)
{
    int d = 0;
    while (d < 4 && disc_r[d] < r * 0.75f) d++;
    *R = disc_r[d];
    float px = (float)disc_x[d], py = (float)SHAPES_Y, S = 2.0f * *R + 4;
    *u0 = (px + 2) / TW;  *v0 = (py + 2) / TH;
    *uc = (px + S / 2) / TW; *vc = (py + S / 2) / TH;
    *u1 = (px + S - 2) / TW; *v1 = (py + S - 2) / TH;
}

void gfx_rrect(float x, float y, float w, float h, float r, rgba_t c)
{
    if (w <= 0 || h <= 0) return;
    if (r > w / 2) r = w / 2;
    if (r > h / 2) r = h / 2;
    if (r < 1) { gfx_rect(x, y, w, h, c); return; }
    int R;
    float u0, v0, uc, vc, u1, v1;
    disc_uv(r, &R, &u0, &v0, &uc, &vc, &u1, &v1);
    float xs[4] = { x, x + r, x + w - r, x + w }, ys[4] = { y, y + r, y + h - r, y + h };
    float us[4] = { u0, uc, uc, u1 }, vs[4] = { v0, vc, vc, v1 };
    for (int j = 0; j < 3; j++)
        for (int i = 0; i < 3; i++)
            if (xs[i + 1] > xs[i] && ys[j + 1] > ys[j])
                gfxb_quad(xs[i], ys[j], xs[i + 1], ys[j + 1], us[i], vs[j], us[i + 1], vs[j + 1], c, c);
}

void gfx_disc(float cx, float cy, float radius, rgba_t c)
{
    gfx_rrect(cx - radius, cy - radius, radius * 2, radius * 2, radius, c);
}

void gfx_glow(float cx, float cy, float radius, rgba_t c)
{
    float u0 = (float)GLOW_X / TW, v0 = (float)SHAPES_Y / TH;
    float u1 = (float)(GLOW_X + GLOW_S) / TW, v1 = (float)(SHAPES_Y + GLOW_S) / TH;
    gfxb_quad(cx - radius, cy - radius, cx + radius, cy + radius, u0, v0, u1, v1, c, c);
}

static const struct face *face_of(int font) { return font == FONT_BIG ? &font_big : &font_ui; }

float gfx_text_width(int font, float size, const char *s)
{
    const struct face *f = face_of(font);
    float k = size / f->px, w = 0;
    for (; *s; s++) {
        unsigned ch = (unsigned char)*s;
        if (ch < 32 || ch > 127) continue;
        w += f->g[ch - 32].adv * k;
    }
    return w;
}

float gfx_text(int font, float x, float y, float size, rgba_t c, int align, const char *s)
{
    const struct face *f = face_of(font);
    float k = size / f->px;
    if (align != ALIGN_LEFT) {
        float w = gfx_text_width(font, size, s);
        x -= align == ALIGN_CENTER ? w / 2 : w;
    }
    for (; *s; s++) {
        unsigned ch = (unsigned char)*s;
        if (ch < 32 || ch > 127) continue;
        const struct glyph *g = &f->g[ch - 32];
        if (g->w > 4 && g->h > 4) {
            float gx = x + g->ox * k, gy = y + g->oy * k;   /* oy: glyph top relative to the baseline */
            gfxb_quad(gx, gy, gx + g->w * k, gy + g->h * k,
                      (float)g->x / TW, (float)g->y / TH, (float)(g->x + g->w) / TW, (float)(g->y + g->h) / TH, c, c);
        }
        x += g->adv * k;
    }
    return x;
}
