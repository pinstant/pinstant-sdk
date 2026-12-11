// lifecycle - Pinstant SDK sample: the game asks to quit or to be suspended.
//   A dot moves on its own; arrows steer it. Esc / Start opens a menu:
//     Resume
//     Save & return to dashboard   -> pin_request_suspend()
//     Save & quit                  -> pin_request_quit()
//   The answer is the same event the mini-dash (Home) sends, so there is
//   ONE save path: pin_save_requested() is 1 on the frame QUIT_REQUEST or
//   SUSPENDING arrives, whoever asked. A refused request shows its reason
//   (e.g. no card, or "suspend": "none" in the manifest) and the menu item is
//   greyed out when pin_can_request_suspend() says no.
// SPDX-License-Identifier: MIT
#include <stdio.h>
#include <string.h>
#include <pinstant/pin.h>

#define SAVE "state.sav"
#define MAGIC 0x4645494Cu           // "LIEF"

struct state { uint32_t magic, version; int32_t x, y, dx, dy; uint32_t saves; };
static struct state st = { MAGIC, 1, 100, 100, 2, 1, 0 };
static char status[96] = "Esc / Start: menu";

static void save_game(const char *why)
{
    st.saves++;
    int r = pin_save_write(SAVE, &st, sizeof st);
    snprintf(status, sizeof status, r == 0 ? "saved (%s)" : "save failed (%d)", r == 0 ? why : "", r);
    pin_log("lifecycle: %s", status);
}

static const char *why_not(int r)
{
    switch (r) {
    case PIN_E_NOSYS:  return "this console can't yet";
    case PIN_E_ACCES:  return "this game doesn't allow it";
    case PIN_E_NOSPC:  return "no room on the game card";
    case PIN_E_BUSY:   return "already on its way";
    case PIN_E_AGAIN:  return "press a button first";
    case -23:          return "not for this kind of app";   // PIN_E_NOTSUP (ABI rc9)
    default:           return "refused";
    }
}

static int pressed_any(int key, int pad)
{
    for (int s = 0; s < PIN_PAD_SLOTS; s++) if (pin_pad_pressed(s, pad)) return 1;
    return pin_key_pressed(key);
}

int pin_main(int argc, char **argv)
{
    (void)argc; (void)argv;
    struct pin_fb fb;
    if (pin_fb_init(&fb, 640, 360) < 0) pin_panic("lifecycle: no framebuffer");
    struct state s;
    if (pin_save_read(SAVE, &s, sizeof s) == (int64_t)sizeof s && s.magic == MAGIC && s.version == 1) st = s;

    int menu = 0, sel = 0;
    static const char *items[] = { "Resume", "Save & return to dashboard", "Save & quit" };
    while (!pin_quit_requested()) {
        pin_input_update();
        if (pin_save_requested())            // Quit or Suspend: ours or the player's (Home)
            save_game(pin_suspending() ? "suspending" : "quitting");
        if (pin_suspending()) {              // the console freezes us after this frame
            pin_fb_present(&fb);
            continue;
        }

        if (pressed_any(PIN_KEY_ESCAPE, PIN_PAD_START)) { menu = !menu; sel = 0; }
        if (menu) {
            if (pressed_any(PIN_KEY_UP, PIN_PAD_UP)) sel = (sel + 2) % 3;
            if (pressed_any(PIN_KEY_DOWN, PIN_PAD_DOWN)) sel = (sel + 1) % 3;
            if (pressed_any(PIN_KEY_ENTER, PIN_PAD_A)) {
                int r = 0;
                if (sel == 0) menu = 0;
                else if (sel == 1) r = pin_request_suspend();   // SUSPENDING follows
                else r = pin_request_quit();                    // QUIT_REQUEST follows
                if (r < 0) snprintf(status, sizeof status, "can't: %s", why_not(r));
                else if (sel) { menu = 0; snprintf(status, sizeof status, "asked the console..."); }
            }
        } else {
            if (pin_key_down(PIN_KEY_LEFT)) st.dx = -2;
            if (pin_key_down(PIN_KEY_RIGHT)) st.dx = 2;
            if (pin_key_down(PIN_KEY_UP)) st.dy = -2;
            if (pin_key_down(PIN_KEY_DOWN)) st.dy = 2;
            st.x += st.dx; st.y += st.dy;
            if (st.x < 0 || st.x > 630) st.dx = -st.dx;
            if (st.y < 40 || st.y > 350) st.dy = -st.dy;
        }

        pin_fb_clear(&fb, PIN_RGB(18, 20, 34));
        pin_fb_text(&fb, 16, 12, 2, PIN_RGB(255, 255, 255), "Lifecycle Demo");
        pin_fb_rect(&fb, st.x, st.y, 10, 10, PIN_RGB(255, 90, 120));
        pin_fb_printf(&fb, 16, 336, 1, PIN_RGB(255, 255, 160), "%s   (saves: %u)", status, (unsigned)st.saves);
        if (menu) {
            int can_susp = pin_can_request_suspend();
            pin_fb_rect(&fb, 150, 110, 340, 130, PIN_RGB(40, 44, 70));
            for (int i = 0; i < 3; i++) {
                int grey = i == 1 && can_susp < 0;
                uint32_t c = grey ? PIN_RGB(110, 110, 130) : i == sel ? PIN_RGB(255, 220, 90) : PIN_RGB(230, 230, 240);
                pin_fb_printf(&fb, 170, 130 + i * 32, 1, c, "%s %s", i == sel ? ">" : " ", items[i]);
            }
            if (can_susp < 0) pin_fb_printf(&fb, 170, 222, 1, PIN_RGB(150, 150, 170), "(suspend: %s)", why_not(can_susp));
        }
        pin_fb_present(&fb);
    }
    // QUIT_REQUEST already saved above; Esc-less exits (card removed) end here too
    pin_fb_free(&fb);
    return 0;
}
