// shell - the smallest useful Pinstant shell (PLATFORM_PLAN.md 6b): lists
// the installed apps, launches one with Enter, offers Resume / Quit for a
// suspended game, installs packages dropped into pinstant/inbox/, shows why
// it was (re)started. The official shell is apps/dashboard/.
//   Up/Down select, Enter launch, R resume, Q quit suspended game, I inbox.
// SPDX-License-Identifier: MIT
#include <stdio.h>
#include <string.h>
#include <pinstant/pin.h>
#include <pinstant/pinsys.h>

#define MAX_APPS 64

static struct pin_app_entry apps[MAX_APPS];
static int napps;
static char status[160];

static void scan(void)
{
    napps = 0;
    for (;;) {
        int n = __pin_abi->app_scan(apps + napps, MAX_APPS - napps, napps);
        if (n <= 0) break;
        napps += n;
        if (napps >= MAX_APPS) break;
    }
}

static const char *reason_text(const struct pin_boot *b)
{
    switch (b->launch_reason) {
    case PIN_LAUNCH_APP_EXITED:    return "the app exited";
    case PIN_LAUNCH_APP_CRASHED:   return "the app crashed";
    case PIN_LAUNCH_RECOVERY:      return "recovery mode";
    case PIN_LAUNCH_APP_SUSPENDED: return "a game is suspended";
    default:                       return "boot";
    }
}

int pin_main(int argc, char **argv)
{
    (void)argc; (void)argv;
    const struct pin_boot *b = pin_boot_info();
    if (b->app_type != PIN_APP_SHELL)
        pin_log("shell sample: not started as a shell (manifest \"type\":\"shell\"); app calls will fail");
    snprintf(status, sizeof status, "started: %s", reason_text(b));
    if (b->launch_reason == PIN_LAUNCH_APP_EXITED || b->launch_reason == PIN_LAUNCH_APP_CRASHED)
        snprintf(status, sizeof status, "%s ended (%s, code %d)", b->last_app_id ? b->last_app_id : "app", reason_text(b), b->last_exit_code);

    struct pin_fb fb;
    if (pin_fb_init(&fb, 640, 360) < 0) pin_panic("shell: no framebuffer");
    fb.filter = PIN_FILTER_NEAREST;
    pinsys_init(0);                     /* card helpers; no network needed here */
    scan();
    int sel = 0;
    while (!pin_quit_requested()) {
        pin_input_update();
        char susp[65] = "";
        int has_susp = __pin_abi->app_suspended(susp) == 1;
        if (pin_key_pressed(PIN_KEY_DOWN) && sel + 1 < napps) sel++;
        if (pin_key_pressed(PIN_KEY_UP) && sel > 0) sel--;
        if (pin_key_pressed(PIN_KEY_ENTER) && napps) {
            if (!apps[sel].playable) snprintf(status, sizeof status, "%s is not playable on this system", apps[sel].id);
            else {
                int r = __pin_abi->app_launch(apps[sel].id, "", PIN_LAUNCH_F_NONE);   /* returns only on error */
                snprintf(status, sizeof status, "launch %s failed (%d)", apps[sel].id, r);
            }
        }
        if (has_susp && pin_key_pressed(PIN_KEY_R)) {
            int r = __pin_abi->app_resume();
            snprintf(status, sizeof status, "resume failed (%d)", r);
        }
        if (has_susp && pin_key_pressed(PIN_KEY_Q)) {
            int code = __pin_abi->app_quit_suspended(3000);
            snprintf(status, sizeof status, "%s quit (code %d)", susp, code);
        }
        if (pin_key_pressed(PIN_KEY_I)) {
            int n = pinsys_install_inbox(0);
            snprintf(status, sizeof status, "inbox: %d package(s) installed%s%s", n,
                     n ? "" : " ", n ? "" : pinsys_last_error());
            scan();
        }

        pin_fb_clear(&fb, PIN_RGB(18, 20, 30));
        pin_fb_text(&fb, 12, 10, 2, PIN_RGB(255, 255, 255), "Pinstant shell sample");
        if (has_susp) pin_fb_printf(&fb, 12, 34, 1, PIN_RGB(255, 200, 80), "suspended: %s  (R resume, Q quit)", susp);
        for (int i = 0; i < napps && i < 30; i++) {
            int y = 52 + i * 10;
            if (i == sel) pin_fb_rect(&fb, 8, y - 1, 624, 10, PIN_RGB(50, 60, 110));
            pin_fb_printf(&fb, 12, y, 1, apps[i].playable ? PIN_RGB(230, 230, 240) : PIN_RGB(120, 120, 130),
                          "%-44s v%-4u %s", apps[i].id, apps[i].version,
                          apps[i].type == PIN_APP_SHELL ? "shell" : "");
        }
        if (!napps) pin_fb_text(&fb, 12, 60, 1, PIN_RGB(200, 200, 200), "no apps installed (I = install inbox)");
        pin_fb_text(&fb, 12, 336, 1, PIN_RGB(170, 170, 190), status);
        pin_fb_present(&fb);
    }
    pin_fb_free(&fb);
    return 0;
}
