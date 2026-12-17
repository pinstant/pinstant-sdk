// {title} - a Pinstant ENGINE (runs games of the formats in pin.json
// "provides"; see docs/making-an-engine.md). Build: pin build.
//
// The dashboard never shows an engine as a game: the player starts a game
// whose manifest says "requires": {"format": ...}, and the kernel starts the
// default engine for that format with the game's files (read-only) and the
// game's save folder (read-write). This template shows the launch info,
// keeps a tiny "machine state" (a counter) and offers save states, options
// and a reset in its own tab of the system overlay (Home key).
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <pinstant/pin.h>
#include <pinstant/pin_engine.h>

enum { IT_STATES = 1, IT_SHOWINFO, IT_SPEED, IT_RESET, IT_ABOUT };
#define SLOTS 4

struct machine { uint32_t magic, frame, speed; };   // what a save state holds
static struct machine m = { 0x454E4731u, 0, 0 };
static int show_info = 1;
static char slot_text[SLOTS * 24];

static void make_thumb(uint32_t *px, int w, int h)  // a real engine downsizes its screen
{
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++)
            px[y * w + x] = (((m.frame + x) & 63) < 32) ? 0xFF3060C0u : 0xFF102040u;
}

static void refresh_slots(void)
{
    char *t = slot_text;
    for (int s = 0; s < SLOTS; s++)
        t += sprintf(t, "%s%s", s ? "\n" : "", pin_state_exists(s) ? "Saved" : "");
}

static struct pin_overlay_item items[] = {
    { .id = IT_STATES,   .kind = PIN_OVI_SLOTS,  .max = SLOTS, .label = "Save states", .text = slot_text },
    { .id = IT_SHOWINFO, .kind = PIN_OVI_TOGGLE, .value = 1,   .label = "Show info" },
    { .id = IT_SPEED,    .kind = PIN_OVI_CHOICE, .label = "Speed", .text = "Normal\nFast" },
    { .id = IT_RESET,    .kind = PIN_OVI_BUTTON, .flags = PIN_OVF_CONFIRM | PIN_OVF_RESUMES, .label = "Reset" },
    { .id = IT_ABOUT,    .kind = PIN_OVI_INFO,   .label = "Engine", .text = "{title}" },
};

static void publish_tab(void)
{
    refresh_slots();
    pin_overlay_set("{title}", items, sizeof items / sizeof items[0]);
    for (int s = 0; s < SLOTS; s++) pin_state_show_thumb(IT_STATES, s);
}

static void handle_overlay(void)
{
    struct pin_event ev;
    while (pin_overlay_next(&ev)) {
        if (ev.code == IT_STATES && ev.type == PIN_EV_OVERLAY_ACTIVATE) {
            int slot = ev.value;
            if (ev.value2 == PIN_OVSLOT_SAVE) {
                static uint32_t thumb[160 * 90];
                make_thumb(thumb, 160, 90);
                pin_state_write(slot, &m, sizeof m, thumb, 160, 90);
            } else if (ev.value2 == PIN_OVSLOT_LOAD) {
                size_t n = 0;
                struct machine *s = (struct machine *)pin_state_load(slot, &n);
                if (s && n == sizeof *s && s->magic == m.magic) m = *s;
                free(s);
            } else if (ev.value2 == PIN_OVSLOT_DELETE) {
                pin_state_delete(slot);
            }
            refresh_slots();
            pin_overlay_update(&items[0]);
            pin_state_show_thumb(IT_STATES, slot);
        } else if (ev.code == IT_SHOWINFO) {
            show_info = items[1].value = ev.value;
        } else if (ev.code == IT_SPEED) {
            m.speed = (uint32_t)(items[2].value = ev.value);
        } else if (ev.code == IT_RESET) {
            m.frame = 0;
        }
    }
}

int pin_main(int argc, char **argv)
{
    (void)argc; (void)argv;
    struct pin_fb fb;
    if (pin_fb_init(&fb, 640, 360) < 0) pin_panic("no framebuffer");

    const struct pin_engine_launch *l = pin_engine_launch();
    size_t rom_len = 0;
    void *rom = l ? pin_game_load(pin_engine_content(0), &rom_len) : NULL;
    char title[64] = "";
    if (l) pin_engine_manifest_str("title", title, sizeof title);

    // battery save: the game's own save folder, synced per game
    size_t n = 0;
    struct machine *saved = l ? (struct machine *)pin_save_load("battery.sav", &n) : NULL;
    if (saved && n == sizeof m && saved->magic == m.magic) m = *saved;
    free(saved);

    // To freeze emulation while the mini-dash owns input, call
    // pin_set_pause_on_minidash(1) here. Keep presenting in either mode.
    publish_tab();
    while (!pin_quit_requested()) {
        pin_input_update();
        handle_overlay();
        if (pin_key_pressed(PIN_KEY_ESCAPE)) break;
        if (!pin_paused()) m.frame += m.speed ? 2 : 1;   // "run the machine"

        pin_fb_clear(&fb, PIN_RGB(16, 24, 48));
        pin_fb_text(&fb, 16, 16, 2, PIN_RGB(255, 255, 255), "{title}");
        if (!l) {
            pin_fb_text(&fb, 16, 60, 1, PIN_RGB(255, 200, 40),
                        "This is an engine. Start a game for it from the dashboard.");
        } else if (show_info) {
            pin_fb_printf(&fb, 16, 60, 1, PIN_RGB(200, 220, 255), "game    %s (%s)", title, pin_engine_game_id());
            pin_fb_printf(&fb, 16, 76, 1, PIN_RGB(200, 220, 255), "format  %s", pin_engine_format());
            pin_fb_printf(&fb, 16, 92, 1, PIN_RGB(200, 220, 255), "content %s (%u bytes%s)",
                          pin_engine_content(0), (unsigned)rom_len, rom ? "" : ", NOT FOUND");
            pin_fb_printf(&fb, 16, 108, 1, PIN_RGB(200, 220, 255), "frame   %u", (unsigned)m.frame);
            pin_fb_text(&fb, 16, 140, 1, PIN_RGB(150, 160, 190), "Home: save states and options. Esc: quit.");
        }
        pin_fb_rect(&fb, (int)(m.frame % 600), 300, 40, 20, PIN_RGB(255, 200, 40));
        pin_fb_present(&fb);
    }
    if (l) pin_save_write("battery.sav", &m, sizeof m);   // engines own their saves
    free(rom);
    return 0;
}
