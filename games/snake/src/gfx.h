/*
 * gfx.h - a tiny 2D layer for the game: axis-aligned textured quads in
 * 1920x1080 screen pixels (origin top-left), one RGBA texture holding the
 * font atlas plus a few shapes, alpha blending. On the console it draws
 * with pgl (OpenGL 1.1 subset on the GPU, one batch per frame); the PC
 * test harness (host/) rasterises the same quads in software.
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 The Pinstant SDK authors
 */
#ifndef SNAKE_GFX_H
#define SNAKE_GFX_H

#include <stdint.h>

#define SCREEN_W 1920
#define SCREEN_H 1080
#define SAFE_X   96            /* pinstant design system: safe margins */
#define SAFE_Y   54

typedef uint32_t rgba_t;       /* 0xAARRGGBB */
#define RGBA(r, g, b, a) (((uint32_t)(a) << 24) | ((uint32_t)(r) << 16) | ((uint32_t)(g) << 8) | (uint32_t)(b))
#define HEX(c)          (0xFF000000u | (uint32_t)(c))
rgba_t col_alpha(rgba_t c, float a);           /* scale alpha */
rgba_t col_mix(rgba_t a, rgba_t b, float t);   /* a..b */

enum { FONT_BIG, FONT_UI };
enum { ALIGN_LEFT, ALIGN_CENTER, ALIGN_RIGHT };

void  gfx_init(void);
void  gfx_begin(rgba_t clear);
void  gfx_end(void);                           /* present (waits for vsync) */
void  gfx_shutdown(void);

void  gfx_rect(float x, float y, float w, float h, rgba_t c);
void  gfx_rrect(float x, float y, float w, float h, float r, rgba_t c);   /* rounded, anti-aliased */
void  gfx_vgrad(float x, float y, float w, float h, rgba_t top, rgba_t bottom);
void  gfx_glow(float cx, float cy, float radius, rgba_t c);             /* soft round light */
void  gfx_disc(float cx, float cy, float radius, rgba_t c);
/* Text: size in pixels (cap height ~0.7 size); y = baseline. */
float gfx_text(int font, float x, float y, float size, rgba_t c, int align, const char *s);
float gfx_text_width(int font, float size, const char *s);

/* backend (gfx_pgl.c on the console, host/gfx_host.c on a PC) */
void  gfxb_init(const uint8_t *rgba, int w, int h);
void  gfxb_begin(rgba_t clear);
void  gfxb_quad(float x0, float y0, float x1, float y1,
                float u0, float v0, float u1, float v1, rgba_t top, rgba_t bottom);
void  gfxb_end(void);
void  gfxb_shutdown(void);

#endif
