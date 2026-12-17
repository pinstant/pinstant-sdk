// pui_textfield.c - libpinui: a text field that brings up a keyboard by
// itself (pinui.h pui_text_field, docs/on-screen-keyboard.md). The OS
// on-screen keyboard (OSK1, pin_osk.h) when the OS has one; otherwise pinui's
// own keyboard, drawn at the bottom of the canvas by pui_end.
// Never logs what is typed.
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The Pinstant SDK authors
#include <string.h>
#include <pinstant/pin.h>
#include <pinstant/pin_abi.h>
#include <pinstant/pin_osk.h>
#include "pui_int.h"

#define C(k) (u->t->color[PUI_C_##k])

static struct {
    uint32_t id;                       // the field a keyboard is editing (0: none)
    int os;                            // 1 the OS keyboard, 0 pinui's own
    int seen;                          // that field was drawn in this pass
    char *buf; int cap, maxch;
    uint32_t kind;
    char orig[PIN_OSK_TEXT_MAX];
    // the OS keyboard's news, taken at the end of a frame, applied when the field draws
    int news, end;                     // end: PIN_OSK_EV_DONE / _CANCEL / _KEYBOARD
    char text[PIN_OSK_TEXT_MAX];
    // pinui's own keyboard
    char title[64];
    struct pui_input in;               // the input routed to it
    int row, col, shift, own_end;
} K;
static int hooked;
static uint32_t pending;                // pui_text_field_activate: open on that field's next draw

static const struct pin_osk_api *osk(void)
{
    static int looked;
    static const struct pin_osk_api *t;
    if (!looked) { looked = 1; t = pin_osk_get(); }
    return t;
}

static int chars(const char *s)
{
    int n = 0;
    for (; *s; s++) n += ((unsigned char)*s & 0xC0) != 0x80;
    return n;
}

static void wipe(void *p, size_t n) { volatile char *z = p; for (size_t i = 0; i < n; i++) z[i] = 0; }

static void copy_in(char *buf, int cap, const char *t)   // whole characters only
{
    int n = (int)strlen(t);
    if (n > cap - 1) {
        n = cap - 1;
        while (n > 0 && ((unsigned char)t[n] & 0xC0) == 0x80) n--;
    }
    memmove(buf, t, (size_t)n);
    buf[n] = 0;
}

static void erase_last(char *buf)
{
    int n = (int)strlen(buf);
    while (n > 0) { n--; if (((unsigned char)buf[n] & 0xC0) != 0x80) break; }
    buf[n] = 0;
}

static void end_session(void)
{
    if (K.id && K.os && osk()) osk()->close();
    wipe(K.orig, sizeof K.orig);
    wipe(K.text, sizeof K.text);
    K.id = 0; K.os = 0; K.news = 0; K.end = 0; K.own_end = 0;
}

int pui_keyboard_up(void) { return K.id != 0; }
void pui_text_field_activate(uint32_t id) { pending = id; }
void pui_keyboard_close(void) { end_session(); }

// ---- the hooks -------------------------------------------------------------------
static int hook_event(struct pui_input *in, const struct pin_event *ev)
{
    (void)in;
    if (!K.id || K.os) return 0;
    if (ev->type != PIN_EV_KEY_DOWN && ev->type != PIN_EV_KEY_UP && ev->type != PIN_EV_PAD_BUTTON && ev->type != PIN_EV_PAD_AXIS)
        return 0;                                     // quit, pause, ...: still the app's
    pui_input_translate(&K.in, ev);
    return 1;
}

static void hook_frame(struct pui_input *in)
{
    if (K.id && !K.os && K.own_end) in->changed = 1;  // the field takes pinui's keyboard's end next pass
    if (!K.id || !K.os || !osk()) return;
    struct pin_osk_event e;
    memset(&e, 0, sizeof e);
    e.size = sizeof e;
    while (!K.end && osk()->poll(&e) == 1) {
        memcpy(K.text, e.text, sizeof K.text);
        K.news = 1;
        if (e.type >= PIN_OSK_EV_DONE) K.end = (int)e.type;
        in->changed = 1;                              // the app draws again: the field takes it
    }
    wipe(&e, sizeof e);
}

static void hook_begin(struct pui *u) { (void)u; K.seen = 0; }

static void own_keyboard(struct pui *u);
static void hook_end(struct pui *u)
{
    if (K.id && !K.seen) { end_session(); return; }   // the field went away (another page)
    if (K.id && !K.os) own_keyboard(u);
}

static void hook(void)
{
    if (hooked) return;
    hooked = 1;
    pui_hook_event = hook_event;
    pui_hook_frame = hook_frame;
    pui_hook_begin = hook_begin;
    pui_hook_end = hook_end;
}

// ---- opening ------------------------------------------------------------------------
static void open_for(struct pui *u, uint32_t id, char *buf, int cap, const char *placeholder, const struct pui_field_opts *o)
{
    end_session();
    K.id = id; K.buf = buf; K.cap = cap; K.seen = 1;
    K.kind = o ? o->kind : PIN_OSK_TEXT;
    K.maxch = o && o->max_len > 0 ? o->max_len : cap - 1;
    copy_in(K.orig, sizeof K.orig, buf);
    const char *title = o && o->title ? o->title : placeholder ? placeholder : "";
    const struct pin_osk_api *a = osk();
    if (a) {
        struct pin_osk_params p;
        memset(&p, 0, sizeof p);
        p.size = sizeof p;
        p.kind = K.kind;
        uint32_t f = o ? o->flags : 0;
        p.flags = (f & ~PUI_FIELD_NO_PREVIEW) | ((f & PUI_FIELD_NO_PREVIEW) ? 0 : PIN_OSK_F_PREVIEW);
        int max = K.maxch < PIN_OSK_LEN_MAX ? K.maxch : PIN_OSK_LEN_MAX;
        p.max_len = (uint32_t)max;
        p.title = title;
        p.text = buf;
        p.cursor = -1;
        if (a->open(&p) == 0) { K.os = 1; return; }
    }
    // pinui's own keyboard
    K.os = 0;
    copy_in(K.title, sizeof K.title, title);
    pui_input_reset(&K.in);
    K.row = 0; K.col = 0; K.shift = 0;
    (void)u;
}

// ---- the field -------------------------------------------------------------------------
unsigned pui_text_field(struct pui *u, uint32_t id, int x, int y, int w, int h, char *buf, int cap,
                        const char *placeholder, const struct pui_field_opts *o)
{
    hook();
    unsigned r = 0;
    int act = pending == id && K.id != id;
    if (pending == id) { pending = 0; pui_set_focus(u, id); }
    int f = pui_add_item(u, id, x, y, w, h);
    int mine = K.id == id;
    if (mine) {
        K.seen = 1;
        K.buf = buf; K.cap = cap;                     // (the app may hand a moved buffer)
        if (K.os && K.news) {
            K.news = 0;
            if (K.end == PIN_OSK_EV_CANCEL) copy_in(buf, cap, K.orig);
            else copy_in(buf, cap, K.text);
            r |= PUI_FIELD_CHANGED;
        }
        int end = K.os ? K.end : K.own_end;
        if (end) {
            if (end == PIN_OSK_EV_DONE) r |= PUI_FIELD_DONE;
            if (end == PIN_OSK_EV_CANCEL) { copy_in(buf, cap, K.orig); r |= PUI_FIELD_CANCEL | PUI_FIELD_CHANGED; }
            K.os = 0;                                 // (the OS session is over already)
            end_session();
            pui_set_focus(u, id);
        } else r |= PUI_FIELD_EDITING;
    } else if (f) {
        // a physical keyboard types straight in
        int maxch = o && o->max_len > 0 ? o->max_len : cap - 1;
        for (int i = 0; i < u->in->ntext; i++) {
            int n = (int)strlen(buf);
            if (n + 1 >= cap || chars(buf) >= maxch) break;
            buf[n] = u->in->text[i]; buf[n + 1] = 0;
            r |= PUI_FIELD_CHANGED;
        }
        if (buf[0] && pui_take(u, PUI_NAV_ERASE)) { erase_last(buf); r |= PUI_FIELD_CHANGED; }
        if (act || pui_take(u, PUI_NAV_OK)) {
            if (pin_osk_wanted()) { open_for(u, id, buf, cap, placeholder, o); r |= PUI_FIELD_EDITING; }
            else if (!act) r |= PUI_FIELD_DONE;       // Enter on a keyboard (activated: just the focus)
        }
    }
    // draw
    int editing = K.id == id;
    int rad = (int)u->t->radius;
    pui_rrect(u->c, x, y, w, h, rad, C(SURFACE));
    pui_ring(u->c, x, y, w, h, rad, editing ? 2 : 1, f || editing ? C(ACCENT_HI) : C(LINE));
    struct pui_canvas save = *u->c;
    pui_clip(u->c, x + 16, y, w - 32, h);
    int base = y + (h + pui_font_ascent(PUI_FONT_BODY) * 72 / 100) / 2;
    char shown[PIN_OSK_TEXT_MAX];
    const char *t = buf;
    if (o && o->kind == PIN_OSK_PASSWORD) {           // masked: a bullet a character
        int n = 0, k = chars(buf);
        for (int i = 0; i < k && n + 4 < (int)sizeof shown; i++) { memcpy(shown + n, "\xE2\x80\xA2", 3); n += 3; }
        shown[n] = 0;
        t = shown;
    }
    int tw = pui_text_width(PUI_FONT_BODY, t), tx = x + 20;
    if (tw > w - 48) tx -= tw - (w - 48);              // keep the end (and the caret) in view
    if (t[0]) pui_text(u->c, PUI_FONT_BODY, tx, base, t, C(TEXT));
    else if (placeholder && !f && !editing) pui_text(u->c, PUI_FONT_BODY, tx, base, placeholder, C(TEXT_DIM));
    if (f || editing) pui_rect(u->c, tx + tw + 2, base - pui_font_ascent(PUI_FONT_BODY) * 3 / 4, 2, pui_font_ascent(PUI_FONT_BODY) * 3 / 4 + 4, C(ACCENT_HI));
    u->c->cx0 = save.cx0; u->c->cy0 = save.cy0; u->c->cx1 = save.cx1; u->c->cy1 = save.cy1;
    if (f && !editing) pui_focus_ring(u, x, y, w, h, rad);
    if (t == shown) wipe(shown, sizeof shown);
    return r;
}

// ---- pinui's own keyboard (an OS without OSK1) ---------------------------------------
// 4 rows of 12 and Shift / Space / Delete / Done. A types, X deletes, Y is a
// space, Start is Done, B is Cancel; the keys of a physical keyboard type.
static const char *const KEYS[2][4] = {
    { "1234567890-'", "qwertyuiop?!", "asdfghjkl.,:", "zxcvbnm_@/()" },
    { "1234567890+\"", "QWERTYUIOP#&", "ASDFGHJKL;*=", "ZXCVBNM$%<>~" } };

static void own_type(int ch)
{
    int n = (int)strlen(K.buf);
    if (n + 1 >= K.cap || chars(K.buf) >= K.maxch) return;
    if (K.kind == PIN_OSK_NUMBER && !((ch >= '0' && ch <= '9') || ch == '.' || ch == '-')) return;
    K.buf[n] = (char)ch; K.buf[n + 1] = 0;
}

static void own_keyboard(struct pui *u)
{
    struct pui_input *in = &K.in;
    struct pui_canvas *c = u->c;
    // input first
    uint32_t nav = in->nav;
    for (int i = 0; i < in->ntext; i++) own_type(in->text[i]);
    if (nav & PUI_NAV_UP) K.row = K.row > 0 ? K.row - 1 : 4;
    if (nav & PUI_NAV_DOWN) K.row = K.row < 4 ? K.row + 1 : 0;
    int ncol = K.row < 4 ? 12 : 4;
    if (K.row == 4 && K.col > 3) K.col = K.col * 4 / 12;
    if (nav & PUI_NAV_LEFT) K.col = K.col > 0 ? K.col - 1 : ncol - 1;
    if (nav & PUI_NAV_RIGHT) K.col = K.col < ncol - 1 ? K.col + 1 : 0;
    if (K.col >= ncol) K.col = ncol - 1;
    if (nav & PUI_NAV_ERASE) erase_last(K.buf);
    if (nav & PUI_NAV_ALT) own_type(' ');
    if (nav & PUI_NAV_OK) {
        if (K.row < 4) { own_type(KEYS[K.shift ? 1 : 0][K.row][K.col]); if (K.shift == 1) K.shift = 0; }
        else if (K.col == 0) K.shift = K.shift ? 0 : 1;
        else if (K.col == 1) own_type(' ');
        else if (K.col == 2) erase_last(K.buf);
        else K.own_end = PIN_OSK_EV_DONE;
    }
    if (nav & PUI_NAV_MENU) K.own_end = PIN_OSK_EV_DONE;
    if (nav & PUI_NAV_BACK) K.own_end = PIN_OSK_EV_CANCEL;
    pui_input_frame(in);
    if (K.own_end) return;                            // the field takes it on the next pass
    // then the panel, over everything at the bottom of the canvas
    int pad = 16, g = 6, kh = 46;
    int pw = c->w - 2 * pad, kw = (pw - 2 * pad - 11 * g) / 12;
    int ph = 40 + 56 + 12 + 5 * (kh + g) + 8 + 30;
    int px = pad, py = c->h - ph - pad;
    struct pui_canvas save = *c;
    pui_unclip(c);
    pui_rrect(c, px, py, pw, ph, (int)u->t->radius + 6, C(BG));
    pui_ring(c, px, py, pw, ph, (int)u->t->radius + 6, 1, C(LINE));
    pui_text(c, PUI_FONT_CAPTION, px + pad, py + 28, K.title, C(TEXT_DIM));
    int fy = py + 40;
    pui_rrect(c, px + pad, fy, pw - 2 * pad, 56, (int)u->t->radius, C(SURFACE));
    pui_ring(c, px + pad, fy, pw - 2 * pad, 56, (int)u->t->radius, 2, C(ACCENT_HI));
    pui_clip(c, px + pad + 12, fy, pw - 2 * pad - 24, 56);
    int tw = pui_text_width(PUI_FONT_BODY, K.buf), tx = px + pad + 20, room = pw - 2 * pad - 48;
    if (K.kind != PIN_OSK_PASSWORD) {
        if (tw > room) tx -= tw - room;
        pui_text(c, PUI_FONT_BODY, tx, fy + 37, K.buf, C(TEXT));
    } else tw = 0;
    pui_rect(c, tx + tw + 2, fy + 16, 2, 26, C(ACCENT_HI));
    pui_unclip(c);
    int ky = fy + 56 + 12, kx0 = px + pad;
    char lab[2] = { 0, 0 };
    for (int r = 0; r < 4; r++)
        for (int col = 0; col < 12; col++) {
            int x = kx0 + col * (kw + g), y = ky + r * (kh + g);
            int fo = K.row == r && K.col == col;
            pui_rrect(c, x, y, kw, kh, 8, fo ? C(ACCENT) : C(RAISED));
            lab[0] = KEYS[K.shift ? 1 : 0][r][col];
            pui_text_center(c, PUI_FONT_BODY, x, y, kw, kh, lab, fo ? C(ON_ACCENT) : C(TEXT));
        }
    static const char *const fn[4] = { "Shift", "Space", "Delete", "Done" };
    int bw = (pw - 2 * pad - 3 * g) / 4, by = ky + 4 * (kh + g);
    for (int i = 0; i < 4; i++) {
        int x = kx0 + i * (bw + g), fo = K.row == 4 && K.col == i;
        uint32_t bg = fo ? C(ACCENT) : (i == 3 || (i == 0 && K.shift)) ? C(ACCENT_LO) : C(RAISED);
        pui_rrect(c, x, by, bw, kh, 8, bg);
        pui_text_center(c, PUI_FONT_CAPTION, x, by, bw, kh, fn[i], fo ? C(ON_ACCENT) : C(TEXT));
    }
    pui_text(c, PUI_FONT_CAPTION, px + pad, py + ph - 12, "A type   X delete   Y space   Start done   B cancel", C(TEXT_DIM));
    c->cx0 = save.cx0; c->cy0 = save.cy0; c->cx1 = save.cx1; c->cy1 = save.cy1;
}
