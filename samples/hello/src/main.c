// hello - Pinstant SDK sample: 2D framebuffer, text, keyboard and pad input,
// and the console's control hints (pin_hints.h, docs/control-hints.md).
//   Arrows / d-pad / left stick move the box, Space / A changes its colour,
//   Esc / B exits to the dashboard. The hint bar at the bottom shows the
//   keys or the pad buttons, whichever the player used last.
//   Typing: A-Z on a keyboard, or Y on a pad brings up the console's
//   on-screen keyboard (pin_osk.h, docs/on-screen-keyboard.md; an OS with OSK1).
// SPDX-License-Identifier: MIT
#include <pinstant/pin.h>
#include <pinstant/pin_hints.h>
#include <pinstant/pinui.h>
#include <pinstant/pin_osk.h>
#include <string.h>

#define W 1280
#define H 720

int pin_main(int argc, char **argv)
{
    (void)argc; (void)argv;
    struct pin_fb fb;
    if (pin_fb_init(&fb, W, H) < 0)            // scaled up to the screen by the HVS
        pin_panic("hello: no framebuffer");

    static const uint32_t colors[] = { PIN_RGB(255, 200, 40), PIN_RGB(80, 220, 120), PIN_RGB(90, 160, 255) };
    // The hints: actions, not buttons. "keys" names this sample's own keys.
    static const struct pin_hint hints[] = {
        { PIN_HINT_MOVE, "Move", 0 },
        { PIN_HINT_CONFIRM, "Colour", "Space" },
        { PIN_HINT_KEYS_ONLY, "Type", "A-Z" },  // only on a keyboard
        { PIN_HINT_BACK, "Exit", 0 },
        { PIN_HINT_Y, "Type", 0 },              // the on-screen keyboard: the last one, left out without it
    };
    const struct pin_osk_api *osk = pin_osk_get();   // NULL on an older OS
    int osk_up = 0;
    int x = 608, y = 328, ci = 0, frames = 0;
    char typed[40] = "";
    int ntyped = 0;
    double t0 = pin_time();
    pin_log("hello: started (%s)", pin_game_id());

    while (!pin_quit_requested()) {
        pin_input_update();
        // The on-screen keyboard: while it is up the OS has the pads (we see
        // none of their buttons) and hands us the text after every change.
        if (osk && !osk_up && pin_pad_pressed(0, PIN_PAD_Y)) {
            struct pin_osk_params p;
            memset(&p, 0, sizeof p);
            p.size = sizeof p;
            p.kind = PIN_OSK_TEXT;
            p.flags = PIN_OSK_F_PREVIEW;           // our line is under the panel: show the text on it
            p.max_len = sizeof typed - 1;
            p.title = "Type something";
            p.text = typed;
            p.cursor = -1;
            osk_up = osk->open(&p) == 0;
        }
        static struct pin_osk_event ev;
        while (osk_up && (ev.size = sizeof ev, osk->poll(&ev) == 1)) {
            strncpy(typed, ev.text, sizeof typed - 1);   // EDIT, DONE, KEYBOARD; CANCEL: the text it opened with
            ntyped = (int)strlen(typed);
            if (ev.type != PIN_OSK_EV_EDIT) osk_up = 0;
        }
        if (pin_key_pressed(PIN_KEY_ESCAPE) || pin_pad_pressed(0, PIN_PAD_B)) break;
        int lx = pin_pad_axis(0, PIN_PAD_AXIS_LX), ly = pin_pad_axis(0, PIN_PAD_AXIS_LY);
        if (pin_key_down(PIN_KEY_LEFT)  || pin_pad_down(0, PIN_PAD_LEFT)  || lx < -16000) x -= 8;
        if (pin_key_down(PIN_KEY_RIGHT) || pin_pad_down(0, PIN_PAD_RIGHT) || lx > 16000)  x += 8;
        if (pin_key_down(PIN_KEY_UP)    || pin_pad_down(0, PIN_PAD_UP)    || ly < -16000) y -= 8;
        if (pin_key_down(PIN_KEY_DOWN)  || pin_pad_down(0, PIN_PAD_DOWN)  || ly > 16000)  y += 8;
        if (pin_key_pressed(PIN_KEY_SPACE) || pin_pad_pressed(0, PIN_PAD_A)) ci = (ci + 1) % 3;
        int shift = pin_key_down(PIN_KEY_LEFTSHIFT) || pin_key_down(PIN_KEY_RIGHTSHIFT);
        for (int k = PIN_KEY_A; k <= PIN_KEY_Z; k++)
            if (pin_key_pressed(k) && ntyped < (int)sizeof typed - 1) {
                typed[ntyped++] = (char)pin_key_to_ascii(k, shift);
                typed[ntyped] = 0;
            }
        if (pin_key_pressed(PIN_KEY_BACKSPACE) && ntyped) typed[--ntyped] = 0;
        if (x < 0) x = 0;
        if (y < 0) y = 0;
        if (x > W - 64) x = W - 64;
        if (y > H - 140) y = H - 140;

        frames++;
        double t = pin_time() - t0;
        pin_fb_clear(&fb, PIN_RGB(16, 24, 48));
        pin_fb_text(&fb, 32, 32, 6, PIN_RGB(255, 255, 255), "Hello, Pinstant!");
        pin_fb_printf(&fb, 32, 112, 2, PIN_RGB(180, 190, 220), "frame %d   %.1f s   %.1f fps", frames, t,
                      t > 0 ? frames / t : 0.0);
        pin_fb_printf(&fb, 32, 560, 3, PIN_RGB(255, 255, 160), "> %s_", typed);
        pin_fb_rect(&fb, x, y, 64, 64, colors[ci]);

        // The control hints, in the console's style, for the controller used last.
        struct pui_canvas c;
        struct pin_hints_draw d;
        struct pin_input_hint st;
        struct pin_hints_ctx cx;
        pui_canvas_init(&c, fb.pixels, fb.width, fb.height, fb.pitch);
        pui_hints_backend(&d, &c);
        pin_hints_query(&st);
        pin_hints_ctx_init(&cx, &st, 0);
        pin_hints_bar(&d, &cx, 32, H - 48, hints, osk ? 5 : 4, 0, W - 64);

        pin_fb_present(&fb);                   // waits for vsync (blocks while the overlay is open)
    }
    pin_fb_free(&fb);
    return 0;
}
