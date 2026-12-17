// main.c - Timer: a microapp (stopwatch and countdown). Open it from the
// mini-dash, even with a game paused under it; B / Esc or Home closes it.
// Timers are start times, so they keep going while it is closed; a running
// countdown asks the console to raise this app's badge and show a toast when
// it reaches zero (micro_notify_at, ABI proposal rc8) - no code of ours runs
// meanwhile. Home on that toast opens the Timer on the countdown.
// SPDX-License-Identifier: MIT
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <pinstant/pin.h>
#include <pinstant/pin_save.h>
#include <pinstant/pinui.h>
#include <pinstant/pin_micro.h>
#include "tmr.h"

#define W 600
#define H 470
#define STATE_FILE "timer_state.txt"

enum { ID_SW = 1, ID_CD, ID_GO, ID_RESET, ID_MINUS, ID_PLUS };

static void notify_at(uint64_t when_us, const char *text) { pin_micro_notify_at(when_us, text); }   // badge + toast
static void badge_clear(void) { pin_micro_badge(0, 0); }

// Draw; returns the id activated (0 none).
int timer_draw(struct pui *u, struct tmr *t, uint64_t now, char *shown, int shown_n)
{
    const struct pui_theme *th = u->t;
    int y = pui_window_frame(u, "Timer"), act = 0;
    int bw = (W - 64 - 14) / 2;
    if (pui_button(u, ID_SW, 32, y, bw, 56, "Stopwatch", t->mode == 0 ? PUI_PRIMARY : 0)) act = ID_SW;
    if (pui_button(u, ID_CD, 32 + bw + 14, y, bw, 56, "Countdown", t->mode == 1 ? PUI_PRIMARY : 0)) act = ID_CD;
    char d[24];
    uint32_t col = th->color[PUI_C_TEXT];
    if (t->mode == 0) tmr_fmt_sw(tmr_sw_elapsed(t, now), d, sizeof d);
    else {
        tmr_fmt_cd(tmr_cd_left(t, now), d, sizeof d);
        if (tmr_cd_done(t, now)) col = ((now / 500000) & 1) ? th->color[PUI_C_WARNING] : th->color[PUI_C_TEXT];
        else if (!t->cd_run) col = th->color[PUI_C_TEXT_DIM];
    }
    if (t->mode == 0 && !t->sw_run && !t->sw_acc) col = th->color[PUI_C_TEXT_DIM];
    snprintf(shown, shown_n, "%s%u", d, (unsigned)(col & 0xFFFFFF));
    pui_text_center(u->c, PUI_FONT_DISPLAY, 0, y + 80, W, 110, d, col);
    int by = y + 222, bh = 68;
    if (t->mode == 0) {
        int w2 = (W - 64 - 14) / 2;
        if (pui_button(u, ID_GO, 32, by, w2, bh, t->sw_run ? "Pause" : t->sw_acc ? "Resume" : "Start", PUI_PRIMARY)) act = ID_GO;
        if (pui_button(u, ID_RESET, 32 + w2 + 14, by, w2, bh, "Reset", 0)) act = ID_RESET;
    } else {
        int sw = 96, w2 = (W - 64 - 2 * sw - 3 * 14) / 2;
        int x = 32;
        if (pui_button(u, ID_MINUS, x, by, sw, bh, "-1", 0)) act = ID_MINUS;
        x += sw + 14;
        if (pui_button(u, ID_GO, x, by, w2, bh, t->cd_run ? (tmr_cd_done(t, now) ? "Done" : "Pause") : "Start", PUI_PRIMARY)) act = ID_GO;
        x += w2 + 14;
        if (pui_button(u, ID_PLUS, x, by, sw, bh, "+1", 0)) act = ID_PLUS;
        x += sw + 14;
        if (pui_button(u, ID_RESET, x, by, w2, bh, "Reset", 0)) act = ID_RESET;
    }
    const char *hint = t->mode == 1 && t->cd_run ? "B  close  -  it keeps counting, and the tile lights up at zero"
                                                 : "B  close  -  timers keep running while closed";
    pui_text(u->c, PUI_FONT_CAPTION, (W - pui_text_width(PUI_FONT_CAPTION, hint)) / 2, H - 28, hint, th->color[PUI_C_TEXT_DIM]);
    return act;
}

void timer_act(struct tmr *t, int act, uint64_t now)
{
    switch (act) {
    case ID_SW: t->mode = 0; break;
    case ID_CD: t->mode = 1; break;
    case ID_GO:
        if (t->mode == 0) tmr_sw_toggle(t, now);
        else {
            tmr_cd_toggle(t, now);
            if (t->cd_run) notify_at(t->cd_end, "Countdown finished");
            else notify_at(0, 0);                    // cancelled
        }
        break;
    case ID_RESET:
        if (t->mode == 0) tmr_sw_reset(t);
        else { tmr_cd_reset(t); notify_at(0, 0); }
        break;
    case ID_MINUS: tmr_cd_adjust(t, -1); break;
    case ID_PLUS: tmr_cd_adjust(t, +1); break;
    default: break;
    }
}

#ifndef TIMER_NO_MAIN
int pin_main(int argc, char **argv)
{
    struct tmr t;
    struct pui_theme th;
    struct pui_window win;
    struct pui_input in, none;
    struct pui ui;
    char buf[160], shown[40] = "", last[40] = "";
    memset(&ui, 0, sizeof ui);
    int64_t n = pin_save_read(STATE_FILE, buf, sizeof buf - 1);
    buf[n > 0 ? n : 0] = 0;
    tmr_load(&t, n > 0 ? buf : 0, pin_time_us());
    const char *open = pin_micro_open_arg(argc, argv);
    if (open && !strcmp(open, "alarm")) t.mode = 1;  // from the "countdown finished" toast
    badge_clear();                                   // seen now
    pui_theme_system(&th);
    if (pui_window_open(&win, W, H)) pin_panic("timer: no window");
    pui_input_reset(&in);
    pui_input_reset(&none);
    pui_set_focus(&ui, ID_GO);
    for (;;) {
        struct pin_event ev;
        while (pin_input_poll(&ev)) pui_input_event(&in, &ev);   /* pin_input.h (OS 7.2: input through the SDK) */
        if (in.quit || (in.nav & PUI_NAV_BACK)) break;
        uint64_t now = pin_time_us();
        if (in.changed) {
            pui_begin(&ui, &win.canvas, &th, &in);
            int act = timer_draw(&ui, &t, now, shown, sizeof shown);
            pui_end(&ui);
            if (act) timer_act(&t, act, now);
        }
        pui_begin(&ui, &win.canvas, &th, &none);
        timer_draw(&ui, &t, now, shown, sizeof shown);  // cheap at this size; only shown if it changed
        pui_end(&ui);
        if (in.changed || strcmp(shown, last)) { pui_window_present(&win); strcpy(last, shown); }
        else pui_window_idle(&win);
        pui_input_frame(&in);
    }
    tmr_save(&t, pin_time_us(), buf, sizeof buf);
    pin_save_write(STATE_FILE, buf, strlen(buf));
    pui_window_close(&win);
    return 0;
}
#endif
