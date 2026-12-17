/* pui_browser.c - adapted from Pinstant Jellyfin's ui_list. Copyright (c) 2026. SPDX-License-Identifier: MIT */
#include <stdio.h>
#include <string.h>
#include <pinstant/pinui_browser.h>

#define PAD 8

int pui_browser_visible(const struct pui_browser *L, int h)
{
    int rh = L->row_h ? L->row_h : 72;
    int n = (h - 2 * PAD) / rh;
    return n < 1 ? 1 : n;
}

void pui_browser_nav(struct pui_browser *L, uint32_t nav, int page, int visible)
{
    if (L->count <= 0) { L->sel = L->top = 0; return; }
    if (nav & PUI_NAV_UP) L->sel--;
    if (nav & PUI_NAV_DOWN) L->sel++;
    if (page) L->sel += page * (visible > 1 ? visible - 1 : 1);
    if (L->sel < 0) L->sel = 0;
    if (L->sel >= L->count) L->sel = L->count - 1;
}

void pui_blit(struct pui_canvas *c, int x, int y, int dw, int dh, const uint32_t *px, int w, int h)
{
    if (!px || w <= 0 || h <= 0 || dw <= 0 || dh <= 0) return;
    int x0 = x < c->cx0 ? c->cx0 : x, y0 = y < c->cy0 ? c->cy0 : y;
    int x1 = x + dw > c->cx1 ? c->cx1 : x + dw, y1 = y + dh > c->cy1 ? c->cy1 : y + dh;
    for (int yy = y0; yy < y1; yy++) {
        const uint32_t *src = px + (size_t)((yy - y) * h / dh) * (size_t)w;
        uint32_t *dst = c->px + (size_t)yy * (size_t)c->stride;
        for (int xx = x0; xx < x1; xx++) dst[xx] = src[(xx - x) * w / dw] | 0xFF000000u;
    }
}

void pui_blit_smooth(struct pui_canvas *c, int x, int y, int dw, int dh, const uint32_t *px, int w, int h)
{
    if (!px || w <= 1 || h <= 1 || dw <= 0 || dh <= 0) { pui_blit(c, x, y, dw, dh, px, w, h); return; }
    int x0 = x < c->cx0 ? c->cx0 : x, y0 = y < c->cy0 ? c->cy0 : y;
    int x1 = x + dw > c->cx1 ? c->cx1 : x + dw, y1 = y + dh > c->cy1 ? c->cy1 : y + dh;
    for (int yy = y0; yy < y1; yy++) {
        int fy = (int)(((int64_t)(yy - y) * 2 + 1) * (h * 256) / (2 * dh)) - 128;   /* 8.8 source y */
        if (fy < 0) fy = 0;
        int sy = fy >> 8, ty = fy & 255;
        if (sy >= h - 1) { sy = h - 2; ty = 256; }
        const uint32_t *r0 = px + (size_t)sy * (size_t)w, *r1 = r0 + w;
        uint32_t *dst = c->px + (size_t)yy * (size_t)c->stride;
        for (int xx = x0; xx < x1; xx++) {
            int fx = (int)(((int64_t)(xx - x) * 2 + 1) * (w * 256) / (2 * dw)) - 128;
            if (fx < 0) fx = 0;
            int sx = fx >> 8, tx = fx & 255;
            if (sx >= w - 1) { sx = w - 2; tx = 256; }
            uint32_t a = r0[sx], b = r0[sx + 1], cc = r1[sx], d = r1[sx + 1], out = 0xFF000000u;
            for (int sh = 0; sh < 24; sh += 8) {
                int top = (int)(a >> sh & 255) * (256 - tx) + (int)(b >> sh & 255) * tx;
                int bot = (int)(cc >> sh & 255) * (256 - tx) + (int)(d >> sh & 255) * tx;
                out |= (uint32_t)(((top * (256 - ty) + bot * ty) >> 16) & 255) << sh;
            }
            dst[xx] = out;
        }
    }
}

void pui_ascii(char *out, size_t cap, const char *in)
{
    /* U+00C0..U+00FF folded to ASCII */
    static const char latin[] = "AAAAAAACEEEEIIIIDNOOOOOxOUUUUYPsaaaaaaaceeeeiiiidnooooo/ouuuuypy";
    size_t n = 0;
    if (!cap) return;
    const unsigned char *s = (const unsigned char *)(in ? in : "");
    while (*s && n + 1 < cap) {
        unsigned c = *s;
        if (c < 0x80) { out[n++] = (char)(c < ' ' ? ' ' : c); s++; continue; }
        unsigned cp = 0; int len = 0;
        if ((c & 0xE0) == 0xC0) { cp = c & 0x1F; len = 1; }
        else if ((c & 0xF0) == 0xE0) { cp = c & 0x0F; len = 2; }
        else if ((c & 0xF8) == 0xF0) { cp = c & 0x07; len = 3; }
        s++;
        for (int k = 0; k < len && (*s & 0xC0) == 0x80; k++, s++) cp = cp << 6 | (*s & 0x3F);
        char r = '?';
        if (cp >= 0xC0 && cp <= 0xFF) r = latin[cp - 0xC0];
        else if (cp == 0x2018 || cp == 0x2019) r = '\'';
        else if (cp == 0x201C || cp == 0x201D) r = '"';
        else if (cp == 0x2013 || cp == 0x2014) r = '-';
        else if (cp == 0x2026) r = '.';
        else if (cp == 0xA0) r = ' ';
        out[n++] = r;
    }
    out[n] = 0;
}

void pui_fit(char *out, size_t cap, int font, const char *in, int width)
{
    pui_ascii(out, cap, in);
    if (pui_text_width(font, out) <= width) return;
    size_t n = strlen(out);
    while (n > 0) {
        n--;
        if (n + 4 > cap) continue;
        memcpy(out + n, "...", 4);
        if (pui_text_width(font, out) <= width) return;
    }
    out[0] = 0;
}

static void center_text(struct pui_canvas *c, int font, int x, int y, int w, const char *s, uint32_t col)
{
    char t[160];
    pui_fit(t, sizeof t, font, s, w - 40);
    pui_text(c, font, x + (w - pui_text_width(font, t)) / 2, y, t, col);
}

int pui_browser_draw(struct pui_browser *L, struct pui *ui, int x, int y, int w, int h, int focused, int click_x, int click_y)
{
    const struct pui_theme *t = ui->t;
    struct pui_canvas *c = ui->c;
    int rh = L->row_h ? L->row_h : 72, vis = pui_browser_visible(L, h), clicked = -1;
    if (L->error) { center_text(c, PUI_FONT_BODY, x, y + h / 3, w, L->error, t->color[PUI_C_ERROR]); return -1; }
    if (L->count < 0) { center_text(c, PUI_FONT_BODY, x, y + h / 3, w, "Loading...", t->color[PUI_C_TEXT_DIM]); return -1; }
    if (!L->count) { center_text(c, PUI_FONT_BODY, x, y + h / 3, w, L->empty ? L->empty : "Nothing here", t->color[PUI_C_TEXT_DIM]); return -1; }
    if (L->sel < L->top) L->top = L->sel;
    if (L->sel >= L->top + vis) L->top = L->sel - vis + 1;
    if (L->top > L->count - vis) L->top = L->count - vis;
    if (L->top < 0) L->top = 0;
    int bar = L->count > vis ? 10 : 0;
    pui_clip(c, x, y, w, h);
    for (int i = L->top; i < L->count && i < L->top + vis; i++) {
        int ry = y + PAD + (i - L->top) * rh;
        int rw = w - bar - PAD;
        if (click_x >= x && click_x < x + rw && click_y >= ry && click_y < ry + rh) clicked = i;
        struct pui_browser_row r;
        memset(&r, 0, sizeof r);
        L->get(L->ctx, i, &r);
        if (focused && i == L->sel) {
            /* Both sides need clearance for the outer focus ring and its gap. */
            pui_rrect(c, x + PAD, ry + 2, rw - PAD, rh - 4, (int)t->radius, t->color[PUI_C_RAISED]);
            pui_focus_ring(ui, x + PAD, ry + 2, rw - PAD, rh - 4, (int)t->radius);
        } else pui_rect(c, x + 20, ry + rh - 1, rw - 40, 1, t->color[PUI_C_LINE]);
        int tx = x + 20, right = x + rw - 20;
        int s = rh - 18;
        if (r.art) { pui_blit(c, tx, ry + 9, s, s, r.art, r.art_w, r.art_h); tx += s + 16; }
        else if (r.art_w < 0) {             /* placeholder square: art on its way / none */
            pui_rrect(c, tx, ry + 9, s, s, 6, t->color[PUI_C_SURFACE]);
            pui_text_center(c, PUI_FONT_BODY, tx, ry + 9, s, s, "~", t->color[PUI_C_TEXT_DIM]);
            tx += s + 16;
        }
        if (r.chevron) { pui_text(c, PUI_FONT_BODY, right - 14, ry + rh / 2 + 9, ">", t->color[PUI_C_TEXT_DIM]); right -= 30; }
        char buf[200];
        if (r.value && r.value[0]) {
            pui_ascii(buf, sizeof buf, r.value);
            int vw = pui_text_width(PUI_FONT_CAPTION, buf);
            pui_text(c, PUI_FONT_CAPTION, right - vw, ry + rh / 2 + 7, buf, t->color[PUI_C_TEXT_DIM]);
            right -= vw + 16;
        }
        if (r.sub && r.sub[0]) {
            pui_fit(buf, sizeof buf, PUI_FONT_BODY, r.title, right - tx);
            pui_text(c, PUI_FONT_BODY, tx, ry + rh / 2 - 4, buf, t->color[PUI_C_TEXT]);
            pui_fit(buf, sizeof buf, PUI_FONT_CAPTION, r.sub, right - tx);
            pui_text(c, PUI_FONT_CAPTION, tx, ry + rh / 2 + 22, buf, t->color[PUI_C_TEXT_DIM]);
        } else {
            pui_fit(buf, sizeof buf, PUI_FONT_BODY, r.title, right - tx);
            pui_text(c, PUI_FONT_BODY, tx, ry + rh / 2 + 9, buf, t->color[PUI_C_TEXT]);
        }
    }
    if (bar) {
        int th = h * vis / L->count;
        if (th < 24) th = 24;
        int ty = y + (h - th) * L->top / (L->count - vis > 0 ? L->count - vis : 1);
        pui_rrect(c, x + w - bar, y, 6, h, 3, t->color[PUI_C_SURFACE]);
        pui_rrect(c, x + w - bar, ty, 6, th, 3, t->color[PUI_C_TEXT_DIM]);
    }
    pui_unclip(c);
    return clicked;
}

void pui_browser_header(struct pui *ui, int width, const char *title, uint32_t position, uint32_t total)
{
    int right = width - 28;
    if (position && total) {
        char label[48];
        snprintf(label, sizeof label, "%u of %u", position, total);
        right -= pui_text_width(PUI_FONT_CAPTION, label);
        pui_text(ui->c, PUI_FONT_CAPTION, right, 34, label, ui->t->color[PUI_C_TEXT_DIM]);
        right -= 16;
    }
    char text[200];
    pui_fit(text, sizeof text, PUI_FONT_BODY, title, right - PUI_BROWSER_INSET);
    pui_text(ui->c, PUI_FONT_BODY, PUI_BROWSER_INSET, 30, text, ui->t->color[PUI_C_TEXT]);
}

int pui_browser_list(struct pui_browser *list, struct pui *ui, uint32_t id,
                     int x, int y, int w, int h, int page, int wheel, int click_x, int click_y)
{
    uint32_t nav = pui_list_input(ui, id, x, y, w, h, list->count, &list->sel);
    int browsing = pui_list_active(ui, id);
    int vis = pui_browser_visible(list, h);
    if (nav & PUI_NAV_PREV) page = -1;
    if (nav & PUI_NAV_NEXT) page = 1;
    pui_browser_nav(list, nav, browsing ? page : 0, vis);
    if (wheel && browsing) {
        list->sel += wheel;
        pui_browser_nav(list, 0, 0, vis);
    }
    int chosen = pui_browser_draw(list, ui, x, y, w, h, browsing, click_x, click_y);
    if (ui->focus == id && (!browsing || list->count <= 0))
        pui_focus_ring(ui, x, y, w, h, (int)ui->t->radius);
    if (chosen >= 0) list->sel = chosen;
    return chosen >= 0 || (nav & PUI_NAV_OK) ? list->sel : -1;
}
