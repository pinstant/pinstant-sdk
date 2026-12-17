/* pinui_browser.h - Virtualised pinui lists with artwork, titles, secondary
 * text, values and chevrons. Adapted from Pinstant Jellyfin's MIT ui_list.
 * Copyright (c) 2026
 * SPDX-License-Identifier: MIT */
#ifndef PINUI_BROWSER_H
#define PINUI_BROWSER_H
#include <stdint.h>
#include <stddef.h>
#include <pinstant/pinui.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Compact microapp geometry. Use the same insets for the header and controls. */
enum {
    PUI_BROWSER_INSET = 20, PUI_BROWSER_MARGIN = 12, PUI_BROWSER_Y = 48,
    PUI_BROWSER_MENU = 50, PUI_BROWSER_ITEM = 68, PUI_BROWSER_COVER = PUI_BROWSER_ITEM - 18,
    PUI_BROWSER_FOOT = 4, PUI_BROWSER_NOTE = 38
};
struct pui_browser_row {
    const char *title, *sub, *value;     /* sub, value may be NULL */
    const uint32_t *art;                 /* ARGB, or NULL with art_w = -1 for a placeholder */
    int art_w, art_h;
    int chevron;                         /* ">" at the right: opens something */
};
struct pui_browser {
    int count;                           /* rows; < 0 still loading */
    int sel, top;                        /* focused row, first row on screen */
    int row_h;                           /* 0: 72 */
    const char *empty, *error;           /* texts for the empty / error states */
    void (*get)(void *ctx, int i, struct pui_browser_row *r);
    void *ctx;
};
/* Register a list, navigate it and draw the visible rows. page is -1, 0 or
 * +1, wheel is a signed row delta, click_x is -1 without a pointer click.
 * Returns a chosen row or -1. A first OK enters the list without choosing. */
int pui_browser_list(struct pui_browser *list, struct pui *ui, uint32_t id,
                     int x, int y, int w, int h, int page, int wheel, int click_x, int click_y);
/* Draw the compact title and optional 1-based position (zero hides it). */
void pui_browser_header(struct pui *ui, int width, const char *title, uint32_t position, uint32_t total);

/* Moves the selection for nav (PUI_NAV_*) and the page keys (page = -1 / +1). */
void pui_browser_nav(struct pui_browser *L, uint32_t nav, int page, int visible_rows);
/* Draws at (x,y,w,h). mouse: window coordinates of a click (or -1); returns
 * the row clicked, else -1. */
int  pui_browser_draw(struct pui_browser *L, struct pui *ui, int x, int y, int w, int h, int focused, int click_x, int click_y);
int  pui_browser_visible(const struct pui_browser *L, int h);

/* Blit ARGB pixels scaled (nearest) into the canvas, inside its clip. */
void pui_blit(struct pui_canvas *c, int x, int y, int dw, int dh, const uint32_t *px, int w, int h);
/* The same, bilinear: for art shown larger than it is. */
void pui_blit_smooth(struct pui_canvas *c, int x, int y, int dw, int dh, const uint32_t *px, int w, int h);
/* UTF-8 to the fonts' ASCII: Latin accents folded, anything else '?'. */
void pui_ascii(char *out, size_t cap, const char *in);
/* Text cut with "..." to fit width px. */
void pui_fit(char *out, size_t cap, int font, const char *in, int width);
#ifdef __cplusplus
}
#endif
#endif
