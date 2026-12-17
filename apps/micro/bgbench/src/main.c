// main.c - BG Bench: a developer microapp for background ticks
// (Pi400ConsoleProject docs/modal-apps.md, "Background ticks").
// The background instance burns every slice it is given, asks for more, and
// posts a toast every 30 s; the console must keep the game's frame times
// unchanged. The UI instance just says so.
// SPDX-License-Identifier: MIT
#include <stdio.h>
#include <string.h>
#include <pinstant/pin.h>
#include <pinstant/pinui.h>
#include <pinstant/pin_micro.h>

#define W 560
#define H 300

static volatile uint64_t acc = 1;
static uint64_t ticks, busy_us, last_toast;

static int tick(uint32_t budget_us)
{
    uint64_t t0 = pin_time_us();
    uint64_t stop = budget_us > 300 ? budget_us - 200 : budget_us / 2;   // leave room: don't overrun
    ticks++;
    while (pin_time_us() - t0 < stop)
        for (int i = 0; i < 256; i++) acc = acc * 6364136223846793005ULL + 1442695040888963407ULL;
    busy_us += pin_time_us() - t0;
    if (pin_time_us() - last_toast > 30000000ULL) {
        last_toast = pin_time_us();
        char b[96];
        snprintf(b, sizeof b, "%llu slices, %llu ms of CPU so far",
                 (unsigned long long)ticks, (unsigned long long)(busy_us / 1000));
        pin_toast_post(0, b, 0, "self", "stats");
    }
    return 1;                                        // always wants more: takes all the spare time
}

int pin_main(int argc, char **argv)
{
    if (pin_micro_is_background()) {
        last_toast = pin_time_us();
        pin_log("bgbench: background instance, registering the tick");
        int r = pin_micro_background(tick);          // does not return
        pin_log("bgbench: no background ticks on this console (%d)", r);
        return 0;
    }
    const char *open = pin_micro_open_arg(argc, argv);
    struct pui_theme th;
    struct pui_window win;
    struct pui_input in;
    struct pui ui;
    memset(&ui, 0, sizeof ui);
    pui_theme_system(&th);
    if (pui_window_open(&win, W, H)) pin_panic("bgbench: no window");
    pui_input_reset(&in);
    int drawn = 0;
    for (;;) {
        struct pin_event ev;
        while (pin_input_poll(&ev)) pui_input_event(&in, &ev);   /* pin_input.h (OS 7.2: input through the SDK) */
        if (in.quit || (in.nav & PUI_NAV_BACK)) break;
        if (!drawn || in.changed) {
            pui_begin(&ui, &win.canvas, &th, &in);
            int y = pui_window_frame(&ui, "BG Bench");
            pui_text(ui.c, PUI_FONT_BODY, 32, y + 10, "Uses every spare background slice.", th.color[PUI_C_TEXT]);
            pui_text(ui.c, PUI_FONT_BODY, 32, y + 46, "Check CPU time with pinctl perf.", th.color[PUI_C_TEXT]);
            pui_text(ui.c, PUI_FONT_CAPTION, 32, y + 100, open ? "Opened from its toast." : "B / Esc closes.", th.color[PUI_C_TEXT_DIM]);
            pui_end(&ui);
            pui_window_present(&win);
            drawn = 1;
        } else pui_window_idle(&win);
        pui_input_frame(&in);
    }
    pui_window_close(&win);
    return 0;
}
