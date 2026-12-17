// pui_hints.c - control hints on a pinui canvas (pin_hints.h, pinui.h):
// the drawing callbacks for pin_hints_glyph / pin_hints_bar, and
// pui_hint_bar, the hint row a modal app or microapp puts at its bottom.
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The Pinstant SDK authors
#include <string.h>
#include "pui_int.h"
#include <pinstant/pin_hints.h>

// No libm: the harnesses and games that link this may not have it.
static int ifloor(float v) { int i = (int)v; return v < (float)i ? i - 1 : i; }
static float sq_root(float x)
{
    if (x <= 0) return 0;
    union { float f; uint32_t u; } v = { x };
    v.u = 0x1FBD1DF5u + (v.u >> 1);                 // a first guess, then Newton
    float r = v.f;
    for (int i = 0; i < 3; i++) r = 0.5f * (r + x / r);
    return r;
}
static float clamp01(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }
static float rr_dist(float px, float py, float x, float y, float w, float h, float r)
{
    float qx = (px < x + w / 2 ? x + r - px : px - (x + w - r)), qy = (py < y + h / 2 ? y + r - py : py - (y + h - r));
    if (qx > 0 && qy > 0) return sq_root(qx * qx + qy * qy) - r;
    return (qx > qy ? qx : qy) - r;
}
// Filled (t <= 0) or outlined rounded rect at fractional coordinates.
static void shape(struct pui_canvas *c, float x, float y, float w, float h, float r, float t, uint32_t argb)
{
    if (w <= 0 || h <= 0 || !(argb >> 24)) return;
    if (r * 2 > w) r = w / 2;
    if (r * 2 > h) r = h / 2;
    if (t > 0 && r < t) r = t;
    int y0 = ifloor(y) - 1, y1 = ifloor(y + h) + 1, x0 = ifloor(x) - 1, x1 = ifloor(x + w) + 1;
    if (y0 < c->cy0) y0 = c->cy0;
    if (x0 < c->cx0) x0 = c->cx0;
    if (y1 >= c->cy1) y1 = c->cy1 - 1;
    if (x1 >= c->cx1) x1 = c->cx1 - 1;
    for (int py = y0; py <= y1; py++)
        for (int px = x0; px <= x1; px++) {
            float cov;
            if (r < 0.5f && t <= 0) {
                float ax = px > x ? px : x, bx = px + 1 < x + w ? px + 1 : x + w;
                float ay = py > y ? py : y, by = py + 1 < y + h ? py + 1 : y + h;
                cov = bx > ax && by > ay ? (bx - ax) * (by - ay) : 0;
            } else {
                float d = rr_dist(px + 0.5f, py + 0.5f, x, y, w, h, r);
                cov = clamp01(0.5f - d);
                if (t > 0) cov -= clamp01(0.5f - (d + t));
            }
            if (cov > 0) {
                uint32_t *p = c->px + (size_t)py * c->stride + px;
                *p = pui_over(*p, argb, (unsigned)(cov * 255.0f + 0.5f));
            }
        }
}
static void cb_rrect(void *u, float x, float y, float w, float h, float r, uint32_t c) { shape(u, x, y, w, h, r, 0, c); }
static void cb_ring(void *u, float x, float y, float w, float h, float r, float t, uint32_t c) { shape(u, x, y, w, h, r, t, c); }
// Both faces are pinui's caption (20 px); key caps are the same face.
static float cb_text(void *u, int face, float x, float y, uint32_t c, const char *s)
{
    (void)face;
    return (float)pui_text(u, PUI_FONT_CAPTION, ifloor(x + 0.5f), ifloor(y + 0.5f) + pui_font_ascent(PUI_FONT_CAPTION), s, c);
}
static float cb_text_w(void *u, int face, const char *s) { (void)u; (void)face; return (float)pui_text_width(PUI_FONT_CAPTION, s); }
static float cb_line(void *u, int face) { (void)u; (void)face; return (float)pui_font_line(PUI_FONT_CAPTION); }

void pui_hints_backend(struct pin_hints_draw *d, struct pui_canvas *c)
{
    d->user = c;
    d->rrect = cb_rrect;
    d->ring = cb_ring;
    d->text = cb_text;
    d->text_w = cb_text_w;
    d->line = cb_line;
}

int pui_hint_bar(struct pui *u, int x, int cy, const struct pin_hint *h, int n, unsigned flags)
{
    struct pin_input_hint st;
    struct pin_hints_ctx cx;
    struct pin_hints_draw d;
    pin_hints_query(&st);
    pin_hints_ctx_init(&cx, &st, u->t && u->t->mode == PUI_THEME_LIGHT);
    pui_hints_backend(&d, u->c);
    float fx = (float)x, maxw = flags & PIN_HINTS_RIGHT ? fx : (float)(u->c->w - x);
    if (flags & PUI_HINTS_CENTRE) {                 // measure, then start half of it to the left
        maxw = (float)u->c->w - 16;
        float w = pin_hints_bar_ex(&d, &cx, 0, (float)cy, h, n, 0, maxw, 0);
        fx -= w / 2;
        if (fx < 8) fx = 8;
        pin_hints_bar(&d, &cx, fx, (float)cy, h, n, 0, maxw);
        return ifloor(fx + 0.5f);
    }
    return ifloor(pin_hints_bar(&d, &cx, fx, (float)cy, h, n, flags & PIN_HINTS_RIGHT, maxw) + 0.5f);
}

uint32_t pui_hints_generation(void)
{
    struct pin_input_hint st;
    pin_hints_query(&st);
    return st.generation;
}

int pui_list_hint_bar(struct pui *u, uint32_t id, int x, int cy, const struct pin_hint *h, int n, unsigned flags)
{
    if (u->focus != id) return pui_hint_bar(u, x, cy, h, n, flags);
    struct pin_hint items[6];
    int active = pui_list_active(u, id), count = 0;
    for (int i = 0; i < n && count < 6; i++) {
        struct pin_hint hint = h[i];
        if (!active && hint.action == PIN_HINT_ALT) continue;
        if (!active && hint.action == PIN_HINT_CONFIRM) hint.label = "Browse list";
        if (active && hint.action == PIN_HINT_BACK) hint.label = "Leave list";
        items[count++] = hint;
    }
    return pui_hint_bar(u, x, cy, items, count, flags);
}
