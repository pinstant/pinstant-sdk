// hello - Pinstant SDK sample: 2D framebuffer, text, keyboard input.
//   Arrows move the box, Space changes its colour, Esc exits to the dashboard.
// SPDX-License-Identifier: MIT
#include <pinstant/pin.h>

int pin_main(int argc, char **argv)
{
    (void)argc; (void)argv;
    struct pin_fb fb;
    if (pin_fb_init(&fb, 640, 360) < 0)        // scaled up to the screen by the HVS
        pin_panic("hello: no framebuffer");
    fb.filter = PIN_FILTER_NEAREST;            // crisp pixels

    static const uint32_t colors[] = { PIN_RGB(255, 200, 40), PIN_RGB(80, 220, 120), PIN_RGB(90, 160, 255) };
    int x = 304, y = 164, ci = 0, frames = 0;
    char typed[40] = "";
    int ntyped = 0;
    double t0 = pin_time();
    pin_log("hello: started (%s)", pin_game_id());

    while (!pin_quit_requested()) {
        pin_input_update();
        if (pin_key_pressed(PIN_KEY_ESCAPE)) break;
        if (pin_key_down(PIN_KEY_LEFT))  x -= 4;
        if (pin_key_down(PIN_KEY_RIGHT)) x += 4;
        if (pin_key_down(PIN_KEY_UP))    y -= 4;
        if (pin_key_down(PIN_KEY_DOWN))  y += 4;
        if (pin_key_pressed(PIN_KEY_SPACE)) ci = (ci + 1) % 3;
        int shift = pin_key_down(PIN_KEY_LEFTSHIFT) || pin_key_down(PIN_KEY_RIGHTSHIFT);
        for (int k = PIN_KEY_A; k <= PIN_KEY_Z; k++)
            if (pin_key_pressed(k) && ntyped < (int)sizeof typed - 1) {
                typed[ntyped++] = (char)pin_key_to_ascii(k, shift);
                typed[ntyped] = 0;
            }
        if (pin_key_pressed(PIN_KEY_BACKSPACE) && ntyped) typed[--ntyped] = 0;
        if (x < 0) x = 0;
        if (y < 0) y = 0;
        if (x > 640 - 32) x = 640 - 32;
        if (y > 360 - 32) y = 360 - 32;

        frames++;
        double t = pin_time() - t0;
        pin_fb_clear(&fb, PIN_RGB(16, 24, 48));
        pin_fb_text(&fb, 16, 16, 3, PIN_RGB(255, 255, 255), "Hello, Pinstant!");
        pin_fb_text(&fb, 16, 56, 1, PIN_RGB(180, 190, 220), "Arrows: move   Space: colour   type letters   Esc: exit");
        pin_fb_printf(&fb, 16, 72, 1, PIN_RGB(180, 190, 220), "frame %d   %.1f s   %.1f fps", frames, t,
                      t > 0 ? frames / t : 0.0);
        pin_fb_printf(&fb, 16, 320, 2, PIN_RGB(255, 255, 160), "> %s_", typed);
        pin_fb_rect(&fb, x, y, 32, 32, colors[ci]);
        pin_fb_present(&fb);                   // waits for vsync (blocks while the overlay is open)
    }
    pin_fb_free(&fb);
    return 0;
}
