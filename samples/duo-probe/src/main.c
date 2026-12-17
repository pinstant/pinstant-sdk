// duo-probe - Pinstant Duo go/no-go probe (os7/DUO-PLAN.md, phase 0).
// Draws its screen (a whole screen alone, a half in a Duo pair), the core it
// runs on, its player 0's pad and its frame rate, and burns a fixed amount of
// CPU per frame (13 ms; X adds 2 ms, Y takes 2 ms off) so two copies show
// whether they really run at once: more than 1000 ms of CPU a second between
// them cannot be one core. Logs once every 2 s. B quits.
// SPDX-License-Identifier: MIT
#include <pinstant/pin.h>
#include <string.h>

static uint64_t ticks(void) { uint64_t t; __asm__ volatile("mrs %0, cntpct_el0" : "=r"(t)); return t; }
static uint64_t tick_hz(void) { uint64_t f; __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(f)); return f; }

static unsigned core_id(void)
{
    uint64_t m;
    __asm__ volatile("mrs %0, mpidr_el1" : "=r"(m));
    return (unsigned)(m & 0xff);
}

int pin_main(int argc, char **argv)
{
    (void)argc; (void)argv;
    struct pin_display_info di;
    memset(&di, 0, sizeof di);
    di.size = sizeof di;
    if (__pin_abi->display_info(&di) < 0 || !di.width) { di.width = 1920; di.height = 1080; }
    int W = (int)di.width / 2, H = (int)di.height / 2;   // half resolution, scaled up by the HVS
    struct pin_fb fb;
    if (pin_fb_init(&fb, W, H) < 0) pin_panic("duo-probe: no framebuffer");
    double busy_ms = 13;
    int x = W / 2 - 24, y = H / 2 - 24, frames = 0, win = 0;
    double t0 = pin_time(), tw = t0;
    float fps = 0;
    unsigned seen_cores = 0;
    pin_log("duo-probe: started, screen %ux%u, core %u", di.width, di.height, core_id());
    while (!pin_quit_requested()) {
        pin_input_update();
        if (pin_pad_pressed(0, PIN_PAD_B) || pin_key_pressed(PIN_KEY_ESCAPE)) break;
        if (pin_pad_pressed(0, PIN_PAD_X)) busy_ms += 2;
        if (pin_pad_pressed(0, PIN_PAD_Y) && busy_ms >= 2) busy_ms -= 2;
        int lx = pin_pad_axis(0, PIN_PAD_AXIS_LX), ly = pin_pad_axis(0, PIN_PAD_AXIS_LY);
        if (pin_pad_down(0, PIN_PAD_LEFT)  || lx < -16000 || pin_key_down(PIN_KEY_LEFT))  x -= 6;
        if (pin_pad_down(0, PIN_PAD_RIGHT) || lx > 16000  || pin_key_down(PIN_KEY_RIGHT)) x += 6;
        if (pin_pad_down(0, PIN_PAD_UP)    || ly < -16000 || pin_key_down(PIN_KEY_UP))    y -= 6;
        if (pin_pad_down(0, PIN_PAD_DOWN)  || ly > 16000  || pin_key_down(PIN_KEY_DOWN))  y += 6;
        if (x < 0) x = 0;
        if (y < 0) y = 0;
        if (x > W - 48) x = W - 48;
        if (y > H - 48) y = H - 48;

        // the fixed CPU load
        // (timed by the counter, not pin_time: no system calls in the load)
        uint64_t b0 = ticks(), bt = (uint64_t)(busy_ms * (double)tick_hz() / 1000.0);
        volatile uint32_t sink = 0;
        while (ticks() - b0 < bt) for (int i = 0; i < 200; i++) sink += (uint32_t)i * 2654435761u;

        unsigned c = core_id();
        seen_cores |= 1u << c;
        frames++; win++;
        double t = pin_time();
        if (t - tw >= 2.0) {
            fps = (float)(win / (t - tw));
            pin_log("duo-probe: core %u (seen %x) %ux%u fps %.1f busy %.0f ms pad0 %s A%d", c, seen_cores, di.width, di.height,
                    (double)fps, busy_ms, pin_pad_connected(0) ? "on" : "off", pin_pad_down(0, PIN_PAD_A));
            win = 0; tw = t;
        }
        uint32_t bg = c == 3 ? PIN_RGB(90, 40, 10) : c == 1 ? PIN_RGB(10, 30, 80) : PIN_RGB(40, 40, 40);
        pin_fb_clear(&fb, bg);
        pin_fb_printf(&fb, 16, 16, 4, PIN_RGB(255, 255, 255), "CORE %u", c);
        pin_fb_printf(&fb, 16, 64, 2, PIN_RGB(220, 220, 220), "screen %ux%u", di.width, di.height);
        pin_fb_printf(&fb, 16, 88, 2, PIN_RGB(220, 220, 220), "%.1f fps  busy %.0f ms", (double)fps, busy_ms);
        pin_fb_printf(&fb, 16, 112, 2, PIN_RGB(220, 220, 220), "pad 0: %s  %s%s%s%s", pin_pad_connected(0) ? "yes" : "none",
                      pin_pad_down(0, PIN_PAD_A) ? "A " : "", pin_pad_down(0, PIN_PAD_B) ? "B " : "",
                      pin_pad_down(0, PIN_PAD_X) ? "X " : "", pin_pad_down(0, PIN_PAD_Y) ? "Y " : "");
        pin_fb_printf(&fb, 16, 136, 2, PIN_RGB(160, 160, 160), "t %.0f s  frame %d", t - t0, frames);
        pin_fb_rect(&fb, x, y, 48, 48, pin_pad_down(0, PIN_PAD_A) ? PIN_RGB(80, 220, 120) : PIN_RGB(255, 200, 40));
        pin_fb_rect(&fb, (frames * 4) % W, H - 12, 24, 12, PIN_RGB(255, 255, 255));   // motion: tearing / stalls show
        pin_fb_present(&fb);
    }
    pin_fb_free(&fb);
    pin_log("duo-probe: core %u quits after %d frames", core_id(), frames);
    return 0;
}
