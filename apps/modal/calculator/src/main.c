// main.c - Calculator: a modal app. It opens over the dimmed dashboard in
// the dashboard's theme; B / Esc (or Home) closes it and the dashboard is
// back at once. Pad: d-pad moves, A presses, X deletes, Y clears. Keyboard:
// type the sum (Enter = equals), Backspace, Esc. The last result is kept.
// SPDX-License-Identifier: MIT
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pinstant/pin.h>
#include <pinstant/pin_save.h>
#include <pinstant/pinui.h>
#include "calc.h"

#define W 560
#define H 872
#define GAP 14
#define COLS 4
#define ROWS 5
#define STATE_FILE "calc_state.txt"

static const char *const label[ROWS][COLS] = {
    { "AC", "DEL", "%", "/" },
    { "7", "8", "9", "x" },
    { "4", "5", "6", "-" },
    { "1", "2", "3", "+" },
    { "+/-", "0", ".", "=" },
};
static const char keyof[ROWS][COLS] = {
    { 'C', 'B', '%', '/' },
    { '7', '8', '9', '*' },
    { '4', '5', '6', '-' },
    { '1', '2', '3', '+' },
    { 'n', '0', '.', '=' },
};

struct app {
    struct calc c;
    int flash_key;                   // a typed key lights its button briefly
    uint64_t flash_until;
    int typing;                      // keyboard sums: Enter means "="
};

static int is_op(int k) { return k == '+' || k == '-' || k == '*' || k == '/' || k == '='; }

// Draw everything; returns the key of the button pressed with A/Enter, or 0.
int calc_draw(struct pui *u, struct app *a, uint64_t now)
{
    const struct pui_theme *t = u->t;
    struct pui_canvas *cv = u->c;
    int y = pui_window_frame(u, "Calculator");
    int x0 = 32, wd = W - 64;
    // expression line and the big number, right-aligned
    char d[48];
    calc_display(&a->c, d, sizeof d);
    int ew = pui_text_width(PUI_FONT_BODY, a->c.expr);
    pui_text(cv, PUI_FONT_BODY, x0 + wd - ew, y + 30, a->c.expr, t->color[PUI_C_TEXT_DIM]);
    int font = PUI_FONT_DISPLAY;
    if (pui_text_width(font, d) > wd) font = PUI_FONT_TITLE;
    int dw = pui_text_width(font, d);
    pui_text(cv, font, x0 + wd - dw, y + 118, d, a->c.err ? t->color[PUI_C_ERROR] : t->color[PUI_C_TEXT]);
    // keys
    int bw = (wd - (COLS - 1) * GAP) / COLS, bh = 96, gy = y + 156, pressed = 0;
    for (int r = 0; r < ROWS; r++)
        for (int c = 0; c < COLS; c++) {
            int k = keyof[r][c];
            uint32_t fl = k == '=' ? PUI_PRIMARY : 0;
            int bx = x0 + c * (bw + GAP), by = gy + r * (bh + GAP);
            int lit = a->flash_key == k && now < a->flash_until;
            if (lit) pui_rrect(cv, bx - 2, by - 2, bw + 4, bh + 4, (int)t->radius + 2, t->color[PUI_C_ACCENT_LO]);
            int f = (k >= '0' && k <= '9') || k == '.' ? PUI_FONT_TITLE : PUI_FONT_BODY;
            if (pui_button_font(u, (uint32_t)(r * COLS + c + 1), bx, by, bw, bh, label[r][c], fl, f)) pressed = k;
            if (is_op(k) && k != '=' && a->c.op == k && !a->c.entry[0])       // the pending operator
                pui_rect(cv, bx + bw / 2 - 14, by + bh - 10, 28, 3, t->color[PUI_C_ACCENT_HI]);
        }
    const char *hint = "B  close      X  delete      Y  clear";
    pui_text(cv, PUI_FONT_CAPTION, (W - pui_text_width(PUI_FONT_CAPTION, hint)) / 2, H - 28, hint, t->color[PUI_C_TEXT_DIM]);
    return pressed;
}

// One frame of input -> calculator keys. Returns 1 if anything changed.
int calc_input(struct app *a, struct pui_input *in, int pressed, uint64_t now)
{
    int any = 0;
    for (int i = 0; i < in->ntext; i++) {
        int ch = in->text[i];
        if (ch == 'x' || ch == 'X') ch = '*';
        if (ch == 'c' || ch == 'C') ch = 'C';
        if (strchr("0123456789.+-*/=%C", ch)) {
            calc_key(&a->c, ch);
            a->flash_key = ch;
            a->flash_until = now + 120000;
            a->typing = 1;
            any = 1;
        }
    }
    if (in->nav & PUI_NAV_DIRS) a->typing = 0;
    if ((in->nav & PUI_NAV_OK) && a->typing) {      // Enter after typing: equals
        calc_key(&a->c, '=');
        a->flash_key = '=';
        a->flash_until = now + 120000;
        in->nav &= ~PUI_NAV_OK;                     // not also "press the focused button"
        any = 1;
    }
    if (in->nav & PUI_NAV_ERASE) { calc_key(&a->c, 'B'); any = 1; }
    if (in->nav & PUI_NAV_ALT) { calc_key(&a->c, 'C'); any = 1; }
    if (pressed) { calc_key(&a->c, pressed); any = 1; }
    return any;
}

#ifndef CALC_NO_MAIN
int pin_main(int argc, char **argv)
{
    (void)argc; (void)argv;
    static struct app a;
    struct pui_theme th;
    struct pui_window win;
    struct pui_input in;
    struct pui ui;
    memset(&ui, 0, sizeof ui);
    calc_reset(&a.c);
    char st[40];
    int64_t n = pin_save_read(STATE_FILE, st, sizeof st - 1);
    if (n > 0) {
        st[n] = 0;
        double v = strtod(st, 0);
        if (v != 0) { a.c.acc = v; a.c.has_acc = 1; }
    }
    pui_theme_system(&th);
    if (pui_window_open(&win, W, H)) pin_panic("calculator: no window");
    pui_input_reset(&in);
    pui_set_focus(&ui, 2 * COLS + 2);              // start on "5", in the middle
    int draw = 1;
    for (;;) {
        struct pin_event ev;
        while (pin_input_poll(&ev)) pui_input_event(&in, &ev);   /* pin_input.h (OS 7.2: input through the SDK) */
        if (in.quit || (in.nav & PUI_NAV_BACK)) break;
        uint64_t now = pin_time_us();
        int flashing = now < a.flash_until + 20000;
        if (in.changed || draw || flashing) {
            // pass 1 with this frame's input (presses, focus moves), pass 2 draws the result
            int pressed = 0;
            if (!((in.nav & PUI_NAV_OK) && a.typing)) {   // (Enter after typing is "=", not a button press)
                pui_begin(&ui, &win.canvas, &th, &in);
                pressed = calc_draw(&ui, &a, now);
                pui_end(&ui);
            }
            calc_input(&a, &in, pressed, now);
            struct pui_input none;
            pui_input_reset(&none);
            pui_begin(&ui, &win.canvas, &th, &none);
            calc_draw(&ui, &a, now);
            pui_end(&ui);
            pui_window_present(&win);
            draw = 0;
        } else {
            pui_window_idle(&win);
        }
        pui_input_frame(&in);
    }
    // keep the last result for next time (the window is already gone)
    char d[32] = "0";
    if (!a.c.err) calc_fmt(a.c.entry[0] ? strtod(a.c.entry, 0) : a.c.acc, d, sizeof d);
    pin_save_write(STATE_FILE, d, strlen(d));
    pui_window_close(&win);
    return 0;
}
#endif
