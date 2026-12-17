/*
 * i_pin.c - the Pinstant platform layer for Crispy Doom: pin_main, finding
 * the WAD, the game clock (minus time spent paused), keyboard, gamepad and
 * mouse input, lifecycle (PLATFORM_PLAN.md 6c) and the engine settings.
 * Presenting is in i_video.c.
 *
 * Copyright (C) 2026 The Pinstant authors. Part of the GPL-2.0 Doom engine
 * port (ports/doom), based on Crispy Doom / Chocolate Doom / id Software's
 * Doom source.
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <math.h>
#include <pinstant/pin.h>
#include <pinstant/pin_engine.h>

#include "crispy.h"
#include "doomkeys.h"
#include "doomtype.h"
#include "d_event.h"
#include "i_input.h"
#include "i_joystick.h"
#include "i_sound.h"
#include "i_video.h"
#include "m_argv.h"
#include "m_controls.h"
#include "m_fixed.h"
#include "m_misc.h"

void D_DoomMain(void);
void M_SaveDefaults(void);
extern boolean main_loop_started;

/* ------------------------------------------------------------ time */
static uint64_t t0_us, paused_us;
static void pump(void);

uint64_t I_PinTicksUs(void) { return pin_time_us() - t0_us - paused_us; }
uint32_t I_PinTicksMs(void) { return (uint32_t)(I_PinTicksUs() / 1000); }

void I_PinSleepMs(uint32_t ms)
{
    pump();
    if (ms) pin_sleep_us((uint64_t)ms * 1000);
    else pin_yield();
}

/* ------------------------------------------------------------ queue */
#define QSIZE 128
static event_t q[QSIZE];
static int qh, qt;

static void post(const event_t *e)
{
    int n = (qt + 1) % QSIZE;
    if (n == qh) return;
    q[qt] = *e;
    qt = n;
}

static void push(evtype_t type, int key, int ch)
{
    event_t e;
    if (!key) return;
    memset(&e, 0, sizeof e);
    e.type = type;
    e.data1 = key;
    e.data2 = ch;      /* typed character: cheats, savegame names */
    e.data3 = ch;
    post(&e);
}

/* ------------------------------------------------------------ keys */
/* HID usage -> Doom key. HID usages are SDL scancodes, so Crispy's own
 * table applies; WASD move/strafe and E uses on top of it (through the
 * bindings, so they follow the config), the typed letter stays in data2. */
static const int scancode_to_key[] = SCANCODE_TO_KEYS_ARRAY;

static int hid_to_doom(unsigned u)
{
    switch (u) {
    case 0x1A: return key_up;             /* W */
    case 0x16: return key_down;           /* S */
    case 0x04: return key_strafeleft;     /* A */
    case 0x07: return key_straferight;    /* D */
    case 0x08: return key_use;            /* E (also Space) */
    case 0xE0: case 0xE4: return KEY_RCTRL;
    case 0xE1: case 0xE5: return KEY_RSHIFT;
    case 0xE2: case 0xE6: return KEY_RALT;
    }
    if (u < sizeof scancode_to_key / sizeof scancode_to_key[0]) return scancode_to_key[u];
    return 0;      /* Home (0x4A) never arrives: the OS overlay owns it */
}

static int shift_down;
static uint8_t held[256];
static uint8_t held_key[256];                 /* the Doom key each held HID key sent */
static void pad_release_all(void);

static void release_all(void)
{
    for (int u = 0; u < 256; u++)
        if (held[u]) { held[u] = 0; push(ev_keyup, held_key[u], 0); }
    shift_down = 0;
    pad_release_all();
}

static void quit_now(int code) __attribute__((noreturn));
static void quit_now(int code)
{
    if (main_loop_started) M_SaveDefaults();     /* config -> save folder */
    I_ShutdownSound(); I_ShutdownMusic();
    pin_exit(code);
}

static uint32_t pad_latched;      /* player 1 pad buttons that went down since pad_update */

/* Drain kernel events: keys into the queue, lifecycle handled here. */
static void pump(void)
{
    struct pin_event e;
    while (pin_input_poll(&e)) {
        switch (e.type) {
        case PIN_EV_KEY_DOWN:
            if (e.code == 0xE1 || e.code == 0xE5) shift_down = 1;
            if (e.value != 0) break;                         /* Doom repeats nothing itself */
            if (e.code < 256) {
                int k = hid_to_doom(e.code);
                held[e.code] = 1;
                held_key[e.code] = (uint8_t)k;
                push(ev_keydown, k, pin_key_to_ascii((int)e.code, shift_down));
            }
            break;
        case PIN_EV_KEY_UP:
            if (e.code == 0xE1 || e.code == 0xE5) shift_down = 0;
            if (e.code < 256 && held[e.code]) {
                held[e.code] = 0;
                push(ev_keyup, held_key[e.code], 0);
            }
            break;
        case PIN_EV_PAD_BUTTON:
            /* Latch presses: Doom can go a while without reading input
               (screen wipes), and a quick tap must still count. */
            if (e.device == 1 && e.value && e.code < 32) pad_latched |= 1u << e.code;
            break;
        case PIN_EV_INPUT_FOCUS:
            if (!e.value) { release_all(); pad_latched = 0; }
            break;
        case PIN_EV_PAUSED:
            /* overlay open: let go of held keys; the next present blocks until RESUMED */
            release_all();
            break;
        case PIN_EV_RESUMED:
            paused_us += (uint64_t)(uint32_t)e.value;
            break;
        case PIN_EV_SUSPENDING:
            if (main_loop_started) M_SaveDefaults();
            break;
        case PIN_EV_QUIT_REQUEST:
        case PIN_EV_CARD_REMOVED:
            quit_now(0);
        }
    }
}

void I_PinPump(void) { pump(); }

/* ------------------------------------------------------------ settings */
/* Engine settings (pin.json "settings"; Home > Game > Engine settings). */
static int set_turn = 5, set_dead = 15, set_always_run = 1, set_jump;
static int set_look;                      /* 0 off, 1 on, 2 inverted */
static int set_shape, set_smooth;         /* i_video.c */
static int want_hires = 1, want_wide = 1; /* applied between frames */

static void apply_video(void);

static void read_settings(void)
{
    char v[24];
    set_turn = pin_engine_setting_int("turn_speed", 5);
    if (set_turn < 1) set_turn = 1;
    if (set_turn > 10) set_turn = 10;
    set_dead = pin_engine_setting_int("dead_zone", 15);
    if (set_dead < 0) set_dead = 0;
    if (set_dead > 60) set_dead = 60;
    set_always_run = pin_engine_setting_bool("always_run", 1);
    set_jump = pin_engine_setting_bool("jump", 0);

    if (pin_engine_setting_get("look", v, sizeof v) <= 0) strcpy(v, "off");
    set_look = !strcmp(v, "inverted") ? 2 : !strcmp(v, "on") ? 1 : 0;

    if (pin_engine_setting_get("aspect", v, sizeof v) <= 0) strcpy(v, "4x3");
    set_shape = !strncmp(v, "square", 6) ? 1 : !strncmp(v, "stretch", 7) ? 2 : 0;
    set_smooth = strstr(v, "smooth") != NULL;

    if (pin_engine_setting_get("resolution", v, sizeof v) <= 0) strcpy(v, "640-wide");
    want_hires = strncmp(v, "320", 3) != 0;
    want_wide = strstr(v, "wide") != NULL;

    if (pin_engine_setting_get("frame_rate", v, sizeof v) <= 0) strcpy(v, "60");
    crispy->uncapped = strcmp(v, "35") != 0;

    /* Crispy's own options follow the settings */
    joystick_turn_sensitivity = set_turn * 2;            /* 5 -> Crispy's default 10 */
    joybspeed = set_always_run ? 20 : 2;                  /* Crispy's autorun (20 = MAX_JOY_BUTTONS) */
    crispy->freelook = set_look ? FREELOOK_LOCK : FREELOOK_OFF;
    crispy->mouselook = set_look != 0;
    mouse_y_invert = set_look == 2;
    crispy->jump = set_jump ? JUMP_LOW : JUMP_OFF;
    apply_video();

    pin_log("doom: settings turn %d, dead zone %d%%, always run %d, look %d, jump %d, picture %d/%d, "
            "hires %d, wide %d, uncapped %d", set_turn, set_dead, set_always_run, set_look, set_jump,
            set_shape, set_smooth, want_hires, want_wide, crispy->uncapped);
}

void I_PinVideoSettings(int *shape, int *smooth)
{
    /* widescreen fills the screen at Crispy's own aspect: no extra stretch */
    *shape = set_shape;
    *smooth = set_smooth;
}

/* m_crispy.c (PINSTANT): switch resolution between frames, like its menu */
void M_PinSetVideo(int hires, int widescreen);

static void apply_video(void)
{
    int wide = want_wide ? RATIO_MATCH_SCREEN : RATIO_ORIG;
    if (crispy->hires != want_hires || crispy->widescreen != wide) {
        if (main_loop_started) M_PinSetVideo(want_hires, wide);
        else { crispy->hires = want_hires; crispy->widescreen = wide; }
    }
}

/* Called before the config is loaded is too early (it would override the
 * settings); d_main.c calls this after M_LoadDefaults. */
void I_PinApplySettings(void)
{
    (void)pin_engine_settings_changed();   /* consume the startup flag */
    read_settings();
}

/* ------------------------------------------------------------ gamepad */
/* Player 1's pad (pin_player_*: the OS has already applied the per-device
 * Xbox/Nintendo face-button swap, so these are logical buttons). Buttons
 * become Doom key events chosen by context when pressed (menu or game), so
 * the release always matches the press. The sticks go to Crispy's own
 * analog joystick input (ev_joystick: turn, move, strafe, look).
 *
 *            game                         menus
 *   L stick  move + strafe (analog)       up/down/left/right
 *   R stick  turn; strafe while LT held;  -
 *            up/down looks (Vertical look on)
 *   D-pad    arrows (move/turn)           up/down/left/right
 *   RT / Y   fire                         -
 *   LT       strafe modifier              -
 *   A / X    use (open doors, switches)   A confirm (Y in prompts)
 *   B        run toggle                   back (N in prompts; closes the top menu)
 *   L3       jump (Allow jump on), else run toggle
 *   R3       centre the view (Vertical look on)
 *   LB / RB  previous / next weapon       -
 *   Start    menu                         close menu
 *   Select   automap                      -
 * Save names: up/down change the last letter, right adds one, left (or X)
 * removes one; an empty slot starts with the map's name. */
extern boolean menuactive;
extern int messageToPrint;
extern boolean messageNeedsInput;
extern int saveStringEnter;
void G_PinWeaponCycle(int direction);
int  M_PinMenuAtTop(void);

#define PAD_PLAYER   1
#define VB_LS_UP     18           /* virtual buttons: left stick in menus */
#define VB_LS_DOWN   19
#define VB_LS_LEFT   20
#define VB_LS_RIGHT  21
#define VB_COUNT     22
#define REPEAT_FIRST_US 380000
#define REPEAT_NEXT_US  110000
#define TRIGGER_ON   9000         /* of 32767: ~27% pull fires */
#define TRIGGER_OFF  6000

static struct pin_player_state pad;
static int pad_live;              /* a pad is assigned to player 1 */
static uint32_t pad_prev;         /* buttons (incl. virtual) seen last time */
static int pad_sent[VB_COUNT];    /* Doom key sent on press, 0 = none */
static uint64_t pad_repeat_at[VB_COUNT];
static int joy_sent[4];           /* last ev_joystick axes posted */

static void pad_release_all(void)
{
    for (int b = 0; b < VB_COUNT; b++)
        if (pad_sent[b] > 0) push(ev_keyup, pad_sent[b], 0);
    memset(pad_sent, 0, sizeof pad_sent);
    pad_prev = 0;
}

/* The key a press means right now; 0 = nothing, -2/-3 = previous/next weapon. */
static int pad_press_key(int b)
{
    int menu = menuactive;
    int prompt = messageToPrint && messageNeedsInput;
    switch (b) {
    case PIN_PAD_UP:    case VB_LS_UP:    return KEY_UPARROW;
    case PIN_PAD_DOWN:  case VB_LS_DOWN:  return KEY_DOWNARROW;
    case PIN_PAD_LEFT:  case VB_LS_LEFT:  return KEY_LEFTARROW;
    case PIN_PAD_RIGHT: case VB_LS_RIGHT: return KEY_RIGHTARROW;
    case PIN_PAD_START: return KEY_ESCAPE;
    case PIN_PAD_A:
        if (!menu) return key_use;
        if (prompt) return key_menu_confirm;
        return saveStringEnter ? KEY_ENTER : key_menu_forward;
    case PIN_PAD_B:
        if (!menu) return key_toggleautorun;
        if (prompt) return key_menu_abort;
        if (saveStringEnter || messageToPrint) return KEY_ESCAPE;
        return M_PinMenuAtTop() ? KEY_ESCAPE : key_menu_back;
    case PIN_PAD_X:
        if (!menu) return key_use;
        return saveStringEnter ? KEY_BACKSPACE : 0;
    case PIN_PAD_Y:     return menu ? 0 : key_fire;        /* fire for pads without triggers */
    case PIN_PAD_BACK:  return menu ? 0 : key_map_toggle;
    case PIN_PAD_RT:    return menu ? 0 : key_fire;
    case PIN_PAD_LT:    return menu ? 0 : key_strafe;
    case PIN_PAD_LS:    return menu ? 0 : set_jump ? key_jump : key_toggleautorun;
    case PIN_PAD_RS:    return menu || !set_look ? 0 : key_lookcenter;
    case PIN_PAD_LB:    return menu ? 0 : -2;
    case PIN_PAD_RB:    return menu ? 0 : -3;
    }
    return 0;
}

static int pad_repeats(int b)
{
    return b == PIN_PAD_UP || b == PIN_PAD_DOWN || b == PIN_PAD_LEFT || b == PIN_PAD_RIGHT ||
           (b >= VB_LS_UP && b <= VB_LS_RIGHT);
}

/* One stick through the radial dead zone, rescaled to -FRACUNIT..FRACUNIT. */
static void stick(int x, int y, int *ox, int *oy)
{
    float fx = x / 32767.0f, fy = y / 32767.0f;
    float m = sqrtf(fx * fx + fy * fy), dz = set_dead / 100.0f;
    if (m <= dz || m < 0.0001f) { *ox = *oy = 0; return; }
    float k = ((m > 1.0f ? 1.0f : m) - dz) / (1.0f - dz) / m;
    *ox = (int)(fx * k * FRACUNIT);
    *oy = (int)(fy * k * FRACUNIT);
    if (*ox > FRACUNIT) *ox = FRACUNIT;
    if (*ox < -FRACUNIT) *ox = -FRACUNIT;
    if (*oy > FRACUNIT) *oy = FRACUNIT;
    if (*oy < -FRACUNIT) *oy = -FRACUNIT;
}

static void pad_axes(void)
{
    int lx = 0, ly = 0, rx = 0, ry = 0;
    if (pad_live && !menuactive) {
        stick(pad.axis[PIN_PAD_AXIS_LX], pad.axis[PIN_PAD_AXIS_LY], &lx, &ly);
        stick(pad.axis[PIN_PAD_AXIS_RX], pad.axis[PIN_PAD_AXIS_RY], &rx, &ry);
        if (set_look == 2) ry = -ry;
    }
    /* Crispy: data2 turn (strafes while strafe is held), data3 forward
       (negative = forward), data4 strafe, data5 look (negative = up) */
    /* posted every tic: Crispy clears its joystick state on level load */
    event_t e;
    memset(&e, 0, sizeof e);
    e.type = ev_joystick;
    e.data2 = rx; e.data3 = ly; e.data4 = lx; e.data5 = ry;
    post(&e);
    joy_sent[0] = rx; joy_sent[1] = ly; joy_sent[2] = lx; joy_sent[3] = ry;
}

static void pad_update(void)
{
    pin_player_update();
    memset(&pad, 0, sizeof pad);
    pad.size = sizeof pad;
    pad_live = pin_player_get(PAD_PLAYER, &pad) == 0 && (pad.flags & PIN_PLAYER_F_PAD);
    if (!pad_live) memset(&pad, 0, sizeof pad);

    /* a tap that came and went since last time still counts as pressed once */
    uint32_t now = (pad.buttons | (pad_live ? pad_latched & ~pad_prev : 0))
                 & ~((1u << PIN_PAD_LT) | (1u << PIN_PAD_RT) | (1u << PIN_PAD_GUIDE));
    pad_latched = 0;
    /* triggers: the OS's digital bit (past 50%; ZL/ZR on Switch-style pads)
       or the analog axis, with a little hysteresis */
    int lt = pad.axis[PIN_PAD_AXIS_LT], rt = pad.axis[PIN_PAD_AXIS_RT];
    if (lt > TRIGGER_ON || ((pad_prev >> PIN_PAD_LT & 1) && lt > TRIGGER_OFF)) now |= 1u << PIN_PAD_LT;
    if (rt > TRIGGER_ON || ((pad_prev >> PIN_PAD_RT & 1) && rt > TRIGGER_OFF)) now |= 1u << PIN_PAD_RT;
    if (pad.buttons >> PIN_PAD_LT & 1) now |= 1u << PIN_PAD_LT;
    if (pad.buttons >> PIN_PAD_RT & 1) now |= 1u << PIN_PAD_RT;
    /* left stick as arrows, only in menus */
    if (menuactive) {
        int x = pad.axis[PIN_PAD_AXIS_LX], y = pad.axis[PIN_PAD_AXIS_LY];
        int on = 16000, keep = 11000;
        if (y < -on || ((pad_prev >> VB_LS_UP & 1) && y < -keep))    now |= 1u << VB_LS_UP;
        if (y >  on || ((pad_prev >> VB_LS_DOWN & 1) && y > keep))   now |= 1u << VB_LS_DOWN;
        if (x < -on || ((pad_prev >> VB_LS_LEFT & 1) && x < -keep))  now |= 1u << VB_LS_LEFT;
        if (x >  on || ((pad_prev >> VB_LS_RIGHT & 1) && x > keep))  now |= 1u << VB_LS_RIGHT;
    }

    uint64_t t = pin_time_us();
    for (int b = 0; b < VB_COUNT; b++) {
        int was = pad_prev >> b & 1, is = now >> b & 1;
        if (is && !was) {
            int k = pad_press_key(b);
            if (k > 0) { push(ev_keydown, k, 0); pad_sent[b] = k; }
            else if (k == -2) G_PinWeaponCycle(-1);
            else if (k == -3) G_PinWeaponCycle(1);
            pad_repeat_at[b] = t + REPEAT_FIRST_US;
        } else if (!is && was) {
            if (pad_sent[b] > 0) push(ev_keyup, pad_sent[b], 0);
            pad_sent[b] = 0;
        } else if (is && pad_sent[b] > 0 && menuactive && pad_repeats(b) && t >= pad_repeat_at[b]) {
            push(ev_keydown, pad_sent[b], 0);         /* menu auto-repeat */
            pad_repeat_at[b] = t + REPEAT_NEXT_US;
        }
    }
    pad_prev = now;
    pad_axes();
}

/* ------------------------------------------------------------ mouse */
/* Player 1's mouse (or an air mouse working as one): turning, and looking
 * up/down with Vertical look on. Crispy reads ev_mouse. */
static uint32_t mouse_prev_buttons;

static void mouse_update(void)
{
    int64_t dx = pin_player_mouse_dx(PAD_PLAYER), dy = pin_player_mouse_dy(PAD_PLAYER);
    uint32_t buttons = 0;
    for (int b = 0; b < 3; b++) if (pin_player_mouse_down(PAD_PLAYER, b)) buttons |= 1u << b;
    if (menuactive) { dx = dy = 0; buttons = 0; }
    if (!dx && !dy && buttons == mouse_prev_buttons) return;
    event_t e;
    memset(&e, 0, sizeof e);
    e.type = ev_mouse;
    e.data1 = (int)buttons;
    e.data2 = (int)dx;
    e.data3 = (int)-dy;          /* Doom: positive = forward / up */
    post(&e);
    mouse_prev_buttons = buttons;
}

/* Called from I_StartTic once per tic. */
void I_PinGetEvents(void)
{
    pump();
    pad_update();
    mouse_update();
    while (qh != qt) {
        D_PostEvent(&q[qh]);
        qh = (qh + 1) % QSIZE;
    }
}

/* Called before each (uncapped) frame is drawn. */
void I_PinStartDisplay(void)
{
    if (pin_engine_settings_changed()) read_settings();
}

/* ------------------------------------------------------------ WAD */
/* The WAD to play: -iwad from the launcher, else manifest.json "content"[0]
 * of the launched game (PLATFORM_PLAN.md 6d), else a well-known IWAD in the
 * game folder. Paths are given as /game/<file> (libc: the install folder of
 * the launched game, read-only), so Doom sees the right base name. */
static char wadpath[256];

static int json_first_content(const char *js, char *out, size_t n)
{
    const char *p = strstr(js, "\"content\"");
    if (!p) return 0;
    p = strchr(p + 9, '[');
    if (!p) return 0;
    p = strchr(p, '"');
    if (!p) return 0;
    p++;
    size_t i = 0;
    while (*p && *p != '"' && i + 1 < n) out[i++] = *p++;
    out[i] = 0;
    return i > 0;
}

static int file_exists(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    fclose(f);
    return 1;
}

static const char *find_wad(void)
{
    char name[128];
    const char *c0 = pin_engine_launch() ? pin_engine_content(0) : 0;
    if (c0 && *c0 && !strstr(c0, "..")) {
        snprintf(wadpath, sizeof wadpath, "/game/%s", c0);
        if (file_exists(wadpath)) return wadpath;
        pin_log("doom: launch content %s not found", wadpath);
    }
    size_t len = 0;
    char *js = (char *)pin_game_load("manifest.json", &len);
    if (js) {
        char *z = (char *)malloc(len + 1);
        if (z) {
            memcpy(z, js, len);
            z[len] = 0;
            if (json_first_content(z, name, sizeof name) && !strstr(name, "..")) {
                snprintf(wadpath, sizeof wadpath, "/game/%s", name);
                free(z);
                free(js);
                if (file_exists(wadpath)) return wadpath;
                pin_log("doom: manifest content %s not found", wadpath);
                goto scan;
            }
            free(z);
        }
        free(js);
    }
scan:;
    static const char *const known[] = {
        "doom1.wad", "doom.wad", "doomu.wad", "doom2.wad", "plutonia.wad", "tnt.wad",
        "freedoom1.wad", "freedoom2.wad", "freedm.wad", "chex.wad",
    };
    for (size_t i = 0; i < sizeof known / sizeof known[0]; i++) {
        snprintf(wadpath, sizeof wadpath, "/game/%s", known[i]);
        if (file_exists(wadpath)) return wadpath;
    }
    return 0;
}

/* Opened on its own (not for a game): say so until the player quits. */
static void no_game_screen(void) __attribute__((noreturn));
static void no_game_screen(void)
{
    struct pin_fb fb;
    if (pin_fb_init(&fb, 640, 360) < 0) pin_exit(1);
    fb.filter = PIN_FILTER_NEAREST;
    while (!pin_quit_requested()) {
        pin_input_update();
        if (pin_key_pressed(PIN_KEY_ESCAPE) || pin_key_pressed(PIN_KEY_ENTER) ||
            pin_player_pad_pressed(1, PIN_PAD_B) || pin_player_pad_pressed(1, PIN_PAD_A)) break;
        pin_fb_clear(&fb, PIN_RGB(24, 8, 8));
        pin_fb_text(&fb, 40, 120, 3, PIN_RGB(230, 60, 40), "DOOM ENGINE");
        pin_fb_text(&fb, 40, 170, 2, PIN_RGB(220, 220, 220), "Runs Doom WAD games.");
        pin_fb_text(&fb, 40, 200, 2, PIN_RGB(220, 220, 220), "Start one from the dashboard.");
        pin_fb_text(&fb, 40, 260, 1, PIN_RGB(150, 150, 150), "Esc / Enter / A / B: back");
        pin_fb_present(&fb);
    }
    pin_exit(0);
}

/* ------------------------------------------------------------ entry */
int pin_main(int argc, char **argv)
{
    t0_us = pin_time_us();
    static char *args[32];
    int n = 0;
    args[n++] = "doom";
    int have_iwad = 0;
    for (int i = 1; i < argc && n < 24; i++) {
        if (!strcmp(argv[i], "-iwad")) have_iwad = 1;
        args[n++] = argv[i];
    }
    if (!have_iwad) {
        const char *w = find_wad();
        if (!w) no_game_screen();
        args[n++] = "-iwad";
        args[n++] = (char *)w;
    }
    args[n++] = "-mb";
    args[n++] = "64";                     /* zone heap; Freedoom maps are big */
    args[n] = 0;
    pin_log("doom: iwad %s", have_iwad ? "(from launcher)" : wadpath);

    myargc = n;
    myargv = malloc((size_t)(n + 1) * sizeof(char *));
    for (int i = 0; i < n; i++) myargv[i] = M_StringDuplicate(args[i]);
    myargv[n] = NULL;
    crispy->sdlversion = "none";
    crispy->platform = "Pinstant";
    M_FindResponseFile();
    M_SetExeDir();

    D_DoomMain();             /* runs the game loop; never returns */
    return 0;
}
