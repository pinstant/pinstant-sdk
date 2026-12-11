// saves - Pinstant SDK sample: save files.
//   Up/Down change a counter, S saves it, L loads it, D deletes the save.
//   The counter is also saved automatically on exit and on SUSPENDING.
//   Saves live in /pinstant/saves/<id>/ and sync with the cloud.
// SPDX-License-Identifier: MIT
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <pinstant/pin.h>

#define SAVE "slot1.sav"

struct save {                       // keep save formats versioned and small
    uint32_t magic, version;
    int32_t counter;
    int64_t saved_at_us;            // UTC
};
#define MAGIC 0x31564153u           // "SAV1"

static int counter;
static char status[96] = "no save loaded";

static void do_save(void)
{
    struct save s = { MAGIC, 1, counter, 0 };
    pin_utc(&s.saved_at_us);
    int r = pin_save_write(SAVE, &s, sizeof s);          // atomic: tmp + sync + rename
    snprintf(status, sizeof status, r == 0 ? "saved %d" : "save failed (%d)", r == 0 ? counter : r);
}

static void do_load(void)
{
    struct save s;
    int64_t n = pin_save_read(SAVE, &s, sizeof s);
    if (n == (int64_t)sizeof s && s.magic == MAGIC && s.version == 1) {
        counter = s.counter;
        snprintf(status, sizeof status, "loaded %d (saved at unix %lld s)", counter, (long long)(s.saved_at_us / 1000000));
    } else if (n < 0) {
        snprintf(status, sizeof status, "no save (%lld)", (long long)n);
    } else {
        snprintf(status, sizeof status, "save file is corrupt or from a newer version");
    }
}

static void on_event(const struct pin_event *e)
{
    if (e->type == PIN_EV_SUSPENDING || e->type == PIN_EV_QUIT_REQUEST) do_save();
}

int pin_main(int argc, char **argv)
{
    (void)argc; (void)argv;
    struct pin_fb fb;
    if (pin_fb_init(&fb, 640, 360) < 0) pin_panic("saves: no framebuffer");
    pin_input_event_hook = on_event;
    do_load();

    // libc stdio works too: writes go to the save folder (atomically on fclose)
    FILE *f = fopen("log/boots.txt", "a");
    if (f) { fprintf(f, "started at %ld\n", (long)time(0)); fclose(f); }

    while (!pin_quit_requested()) {
        pin_input_update();
        if (pin_key_pressed(PIN_KEY_ESCAPE)) break;
        if (pin_key_pressed(PIN_KEY_UP)) counter++;
        if (pin_key_pressed(PIN_KEY_DOWN)) counter--;
        if (pin_key_pressed(PIN_KEY_S)) do_save();
        if (pin_key_pressed(PIN_KEY_L)) do_load();
        if (pin_key_pressed(PIN_KEY_D)) {
            int r = pin_save_delete(SAVE);
            snprintf(status, sizeof status, r == 0 ? "deleted" : "delete failed (%d)", r);
        }
        pin_fb_clear(&fb, PIN_RGB(20, 30, 20));
        pin_fb_text(&fb, 16, 16, 3, PIN_RGB(255, 255, 255), "Save Demo");
        pin_fb_printf(&fb, 16, 80, 6, PIN_RGB(120, 255, 140), "%d", counter);
        pin_fb_text(&fb, 16, 200, 1, PIN_RGB(200, 210, 200), "Up/Down: change   S: save   L: load   D: delete   Esc: exit");
        pin_fb_printf(&fb, 16, 220, 1, PIN_RGB(255, 255, 160), "%s", status);
        pin_fb_printf(&fb, 16, 236, 1, PIN_RGB(200, 210, 200), "free in save folder: %lld KB",
                      (long long)(pin_save_free_bytes() / 1024));
        pin_fb_present(&fb);
    }
    do_save();
    pin_fb_free(&fb);
    return 0;
}
