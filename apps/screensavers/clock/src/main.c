/*
 * Clock screensaver: a large, quiet digital clock in the pinstant design
 * system (Plus Jakarta Sans, Void background, Raspberry accent). The block
 * drifts slowly over the screen so nothing stays lit in one place.
 *
 * Time: the console's UTC (SNTP / store Date header) plus the zone from
 * Settings (system/config/time.json, passed as argv "tz=<IANA>").
 *
 * The kernel ends a screensaver on any input; there is nothing else to do.
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 The Pinstant SDK authors
 */
#include <pinstant/pin.h>
#include <GL/gl.h>
#include <pgl/pgl.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ss.h"
#include "font_atlas.h"

#define W 1920
#define H 1080
#define SAFE_X 96
#define SAFE_Y 54

/* design tokens (design/pinstant-ds/tokens.json) */
#define C_VOID      0x0D0B10
#define C_GRAPHITE  0x25212B
#define C_MIST      0xB8B2C0
#define C_WHITE     0xFFFFFF
#define C_RASPBERRY 0xC55A81
#define C_RASP_DEEP 0x691536

static GLuint t_font, t_glow, t_white;

static void color(uint32_t rgb, float a)
{
    glColor4f((rgb >> 16 & 255) / 255.f, (rgb >> 8 & 255) / 255.f, (rgb & 255) / 255.f, a);
}

static GLuint make_tex(int w, int h, const uint8_t *alpha)
{
    uint8_t *px = malloc((size_t)w * h * 4);
    for (int i = 0; i < w * h; i++) { px[i * 4] = px[i * 4 + 1] = px[i * 4 + 2] = 255; px[i * 4 + 3] = alpha[i]; }
    GLuint t;
    glGenTextures(1, &t);
    glBindTexture(GL_TEXTURE_2D, t);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
    free(px);
    return t;
}

static void quad(float x0, float y0, float x1, float y1, float u0, float v0, float u1, float v1)
{
    glTexCoord2f(u0, v0); glVertex2f(x0, y0);
    glTexCoord2f(u1, v0); glVertex2f(x1, y0);
    glTexCoord2f(u1, v1); glVertex2f(x1, y1);
    glTexCoord2f(u0, v1); glVertex2f(x0, y1);
}

/* one glyph with its pen at (x, baseline y), scale s */
static void glyph(const struct face *f, char c, float x, float y, float s)
{
    const struct glyph *g = &f->g[(unsigned char)c - 32];
    if (!g->w) return;
    quad(x + g->ox * s, y + g->oy * s, x + (g->ox + g->w) * s, y + (g->oy + g->h) * s,
         g->x / (float)FONT_ATLAS_W, g->y / (float)FONT_ATLAS_H,
         (g->x + g->w) / (float)FONT_ATLAS_W, (g->y + g->h) / (float)FONT_ATLAS_H);
}
static float text_w(const struct face *f, const char *s, float sc)
{
    float w = 0;
    for (; *s; s++) if (*s >= 32 && *s < 127) w += f->g[*s - 32].adv * sc;
    return w;
}
static void text(const struct face *f, const char *s, float x, float y, float sc)
{
    for (; *s; s++) if (*s >= 32 && *s < 127) { glyph(f, *s, x, y, sc); x += f->g[*s - 32].adv * sc; }
}

int pin_main(int argc, char **argv)
{
    struct ss_args a;
    ss_args_parse(argc, argv, &a);
    pgl_init(W, H);

    t_font = make_tex(FONT_ATLAS_W, FONT_ATLAS_H, font_atlas);
    static uint8_t glow[128 * 128], white[16];
    for (int y = 0; y < 128; y++)
        for (int x = 0; x < 128; x++) {
            float dx = (x + .5f) / 64 - 1, dy = (y + .5f) / 64 - 1, r = sqrtf(dx * dx + dy * dy);
            float v = r >= 1 ? 0 : (1 - r) * (1 - r);
            glow[y * 128 + x] = (uint8_t)(v * 255);
        }
    memset(white, 255, sizeof white);
    t_glow = make_tex(128, 128, glow);
    t_white = make_tex(4, 4, white);

    /* fixed-width digit cells so the time never jiggles */
    const struct face *big = &font_big, *ui = &font_ui;
    float cell = 0;
    for (char c = '0'; c <= '9'; c++) if (big->g[c - 32].adv > cell) cell = big->g[c - 32].adv;
    float colon_w = big->g[':' - 32].adv * 0.9f;
    float time_w = 4 * cell + colon_w;
    int known = 1;
    ss_tz_offset_min(a.tz, 0, &known);
    if (!known) pin_log("clock: zone %s unknown here: showing UTC", a.tz);

    uint64_t t0 = pin_time_us();
    for (;;) {
        float t = (float)((pin_time_us() - t0) / 1e6);
        int64_t us = 0;
        int q = pin_utc(&us);
        int64_t utc = us / 1000000;
        int64_t local = utc + (int64_t)ss_tz_offset_min(a.tz, utc, 0) * 60;
        struct ss_tm tm;
        ss_civil(local, &tm);
        float sub = (float)(us % 1000000) / 1e6f;

        /* block: time (cap ~215 px) + gap + date line; drift on a slow Lissajous path */
        float sc = 1.0f;
        float block_w = time_w * sc, block_h = 215 + 40 + 60;
        float ax = (W - 2 * SAFE_X - block_w) * 0.5f, ay = (H - 2 * SAFE_Y - block_h) * 0.5f;
        float cx = W * 0.5f + ax * sinf(t * 0.0113f + 0.7f) * 0.92f;
        float cy = H * 0.5f + ay * sinf(t * 0.0171f) * 0.92f;
        float fade = ss_smooth(t / 0.8f);

        glClearColor((C_VOID >> 16) / 255.f, (C_VOID >> 8 & 255) / 255.f, (C_VOID & 255) / 255.f, 1);
        glClear(GL_COLOR_BUFFER_BIT);
        ss_ortho(W, H);
        glEnable(GL_TEXTURE_2D);
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

        /* soft raspberry light behind the block, breathing very slowly */
        glBindTexture(GL_TEXTURE_2D, t_glow);
        glBegin(GL_QUADS);
        float gr = 900 + 60 * sinf(t * 0.21f);
        color(C_RASP_DEEP, 0.55f * fade);
        quad(cx - gr, cy - gr * 0.62f, cx + gr, cy + gr * 0.62f, 0, 0, 1, 1);
        color(C_RASPBERRY, 0.10f * fade);
        quad(cx - gr * 0.5f, cy - gr * 0.3f, cx + gr * 0.5f, cy + gr * 0.3f, 0, 0, 1, 1);
        glEnd();

        /* time */
        char hh[3], mm[3];
        snprintf(hh, sizeof hh, "%02d", tm.hour);
        snprintf(mm, sizeof mm, "%02d", tm.min);
        float x = cx - block_w * 0.5f, base = cy - block_h * 0.5f + 215;
        glBindTexture(GL_TEXTURE_2D, t_font);
        glBegin(GL_QUADS);
        color(C_WHITE, 0.94f * fade);
        for (int i = 0; i < 2; i++) {
            float gw = big->g[hh[i] - 32].adv * sc;
            glyph(big, hh[i], x + i * cell * sc + (cell * sc - gw) * 0.5f, base, sc);
        }
        float colon_a = 0.45f + 0.5f * (0.5f + 0.5f * cosf(sub * 6.2831853f));
        color(C_RASPBERRY, colon_a * fade);
        glyph(big, ':', x + 2 * cell * sc + (colon_w - big->g[':' - 32].adv) * 0.5f * sc, base - 12 * sc, sc);
        color(C_WHITE, 0.94f * fade);
        for (int i = 0; i < 2; i++) {
            float gw = big->g[mm[i] - 32].adv * sc;
            glyph(big, mm[i], x + 2 * cell * sc + colon_w * sc + i * cell * sc + (cell * sc - gw) * 0.5f, base, sc);
        }
        /* date, centred under the time */
        char date[64];
        if (q == PIN_TIME_UNKNOWN) snprintf(date, sizeof date, "Waiting for the time...");
        else snprintf(date, sizeof date, "%s %d %s", ss_weekday[tm.wday], tm.mday, ss_month[tm.mon - 1]);
        float dw = text_w(ui, date, 1);
        color(C_MIST, 0.9f * fade);
        text(ui, date, cx - dw * 0.5f, base + 40 + 52, 1);
        glEnd();

        /* seconds: a hairline under the time that fills over the minute */
        float lw = block_w * 0.62f, lx = cx - lw * 0.5f, ly = base + 30;
        float fill = (tm.sec + sub) / 60.f;
        glBindTexture(GL_TEXTURE_2D, t_white);
        glBegin(GL_QUADS);
        color(C_GRAPHITE, 0.9f * fade);
        quad(lx, ly, lx + lw, ly + 4, 0, 0, 1, 1);
        color(C_RASPBERRY, 0.9f * fade);
        quad(lx, ly, lx + lw * fill, ly + 4, 0, 0, 1, 1);
        glEnd();

        pgl_swap();
    }
    return 0;
}
