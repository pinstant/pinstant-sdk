/*
pin_glue.c - runs Quake on the Pinstant SDK: the platform layer behind
pi_platform.h (time, keys, lifecycle, logging, quit), and pin_main.

Copyright (C) 2026 The Pinstant authors. Part of the GPL-2.0 Quake port
(ports/quake). Replaces the console kernel's src/kernel/quake_glue.c: the
kernel-only parts (watchdog, USB polling, HVS) are now the kernel's business
behind pin_abi.h.

This program is free software; you can redistribute it and/or
modify it under the terms of the GNU General Public License
as published by the Free Software Foundation; either version 2
of the License, or (at your option) any later version.
*/

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pinstant/pin.h>
#ifdef PIN_GLQUAKE_ENGINE
#include <pinstant/pin_engine.h>
#endif
#include <pgl/pgl.h>
#include "pi_platform.h"
#include <pinstant/pin_duo_link.h>

static const struct pin_duo_link *link_api;
static int duo_player;
int plat_duo_player(void) { return duo_player; }
int plat_duo_call(unsigned op, void *buf, unsigned n)
{
    return link_api ? link_api->call(op, buf, n) : -1;
}

#ifndef QUAKE_RENDER_W
#define QUAKE_RENDER_W 1280
#define QUAKE_RENDER_H 720
#endif
#ifndef QUAKE_CMDLINE
#define QUAKE_CMDLINE ""
#endif
#ifndef QUAKE_HUD
#define QUAKE_HUD 0                    /* -DQUAKE_HUD=1: fps + GPU stats line */
#endif

void Host_Shutdown(void);
void Host_WriteConfiguration(void);
void Key_ClearStates(void);

static uint64_t t0_us, paused_us;

/* ---- console text -> kernel log ---- */
void plat_print(const char *s)
{
    char b[512];
    size_t n = 0;
    for (; *s && n < sizeof b - 1; s++) {
        unsigned char c = (unsigned char)*s;
        if (c >= 128 + 32 && c < 255) c -= 128;          /* Quake "red" text */
        if (c == '\n' || (c >= 32 && c < 127)) b[n++] = (char)c;
    }
    b[n] = 0;
    if (n) pin_log_str(PIN_LOG_INFO, b);
}

/* ---- time (minus time spent paused / suspended) ---- */
double plat_time(void)
{
    return (double)(pin_time_us() - t0_us - paused_us) * 1e-6;
}

/* ---- keys: HID usage -> Quake key ---- */
#define K_TAB 9
#define K_ENTER 13
#define K_ESCAPE 27
#define K_SPACE 32
#define K_BACKSPACE 127
#define K_UPARROW 128
#define K_DOWNARROW 129
#define K_LEFTARROW 130
#define K_RIGHTARROW 131
#define K_ALT 132
#define K_CTRL 133
#define K_SHIFT 134
#define K_F1 135
#define K_INS 147
#define K_DEL 148
#define K_PGDN 149
#define K_PGUP 150
#define K_HOME 151
#define K_END 152
#define K_PAUSE 255
#define K_MOUSE1 200           /* keys.h: MOUSE1..3 = 200..202 */
#define K_MWHEELUP 239
#define K_MWHEELDOWN 240

static int hid_to_quake(unsigned u)
{
    if (u >= 0x04 && u <= 0x1D) return 'a' + (int)(u - 0x04);
    if (u >= 0x1E && u <= 0x26) return '1' + (int)(u - 0x1E);
    if (u >= 0x3A && u <= 0x45) return K_F1 + (int)(u - 0x3A);
    switch (u) {
    case 0x27: return '0';
    case 0x28: case 0x58: return K_ENTER;
    case 0x29: return K_ESCAPE;
    case 0x2A: return K_BACKSPACE;
    case 0x2B: return K_TAB;
    case 0x2C: return K_SPACE;
    case 0x2D: return '-';
    case 0x2E: return '=';
    case 0x2F: return '[';
    case 0x30: return ']';
    case 0x31: return '\\';
    case 0x33: return ';';
    case 0x34: return '\'';
    case 0x35: return '`';
    case 0x36: return ',';
    case 0x37: return '.';
    case 0x38: return '/';
    case 0x48: return K_PAUSE;
    case 0x49: return K_INS;
    case 0x4B: return K_PGUP;
    case 0x4C: return K_DEL;
    case 0x4D: return K_END;
    case 0x4E: return K_PGDN;
    case 0x4F: return K_RIGHTARROW;
    case 0x50: return K_LEFTARROW;
    case 0x51: return K_DOWNARROW;
    case 0x52: return K_UPARROW;
    case 0xE0: case 0xE4: return K_CTRL;
    case 0xE1: case 0xE5: return K_SHIFT;
    case 0xE2: case 0xE6: return K_ALT;
    }
    return 0;      /* Home (0x4A) never arrives: the OS overlay owns it */
}

#define QSIZE 128
static struct { short key, down; } q[QSIZE];
static int qh, qt;
static int quake_up;

static void push(int key, int down)
{
    if (!key) return;
    int n = (qt + 1) % QSIZE;
    if (n == qh) return;
    q[qt].key = (short)key;
    q[qt].down = (short)down;
    qt = n;
}

/* Mouse (PIN_EV_MOUSE_*): motion adds up until IN_Move takes it (in_pi.c);
 * buttons are K_MOUSE1..3, the wheel a K_MWHEEL press + release. */
static int mouse_dx, mouse_dy, mouse_seen;

int plat_mouse(int *dx, int *dy)
{
    *dx = mouse_dx; *dy = mouse_dy;
    mouse_dx = mouse_dy = 0;
    return mouse_seen;
}

static void quit_now(void) __attribute__((noreturn));
static void quit_now(void)
{
    if (quake_up) Host_Shutdown();        /* writes id1/config.cfg (-> save folder) */
    pin_exit(0);
}

/* Drain kernel events: keys into the queue, lifecycle handled here. */
static void pump(void)
{
    struct pin_event e;
    while (pin_input_poll(&e)) {
        switch (e.type) {
        case PIN_EV_KEY_DOWN:
            if (e.value == 0) push(hid_to_quake(e.code), 1);   /* ignore auto-repeat */
            break;
        case PIN_EV_KEY_UP:
            push(hid_to_quake(e.code), 0);
            break;
#ifdef PIN_EV_MOUSE_WHEEL
        case PIN_EV_MOUSE_MOVE:
            mouse_dx += e.value; mouse_dy += e.value2; mouse_seen = 1;
            break;
        case PIN_EV_MOUSE_BUTTON:
            if (e.code < 3) push(K_MOUSE1 + e.code, e.value != 0);
            mouse_seen = 1;
            break;
        case PIN_EV_MOUSE_WHEEL:
            if (e.value) {
                int k = e.value > 0 ? K_MWHEELUP : K_MWHEELDOWN;
                push(k, 1); push(k, 0);
            }
            break;
#endif
        case PIN_EV_PAUSED:
            /* overlay open: release held keys so the player doesn't keep
             * running; our next pgl_swap blocks until RESUMED. No sound to mute. */
            if (quake_up) Key_ClearStates();
            mouse_dx = mouse_dy = 0;
            break;
        case PIN_EV_RESUMED:
            paused_us += (uint64_t)(uint32_t)e.value;
            break;
#if defined(PIN_EV_VIEW_CHANGED) && defined(PGL_HAS_RENDER_SIZE)
        /* Kept running under the dashboard, shown in a card: draw that small
         * (same buffers, same coordinates; the display scales it), and at
         * the full size again when in front. */
        case PIN_EV_VIEW_CHANGED:
            if (pgl_render_size((int)e.value, (int)e.value2) != 0) pgl_render_size(0, 0);
            break;
        case PIN_EV_FOREGROUNDED:
            pgl_render_size(0, 0);
            break;
#endif
        case PIN_EV_SUSPENDING:
            if (quake_up) Host_WriteConfiguration();
            break;
        case PIN_EV_QUIT_REQUEST:
        case PIN_EV_CARD_REMOVED:
            quit_now();
        }
    }
}

int plat_key_event(int *key, int *down)
{
    if (qh == qt) pump();
    if (qh == qt) return 0;
    *key = q[qh].key;
    *down = q[qh].down;
    qh = (qh + 1) % QSIZE;
    return 1;
}

void plat_frame(void)
{
    quake_up = 1;                         /* Host_Init finished before the first frame */
    pin_yield();
    pump();
}

int plat_render_size(int *w, int *h)
{
    *w = QUAKE_RENDER_W;
    *h = QUAKE_RENDER_H;
    return 0;
}

/* The display reports this player's current half. Keep the full-size
 * allocation and fit each view into it without reinitialising GL. */
int plat_duo_size(int *w, int *h)
{
    struct pin_display_info di = { .size = sizeof di };
    if (duo_player && pin_abi()->display_info(&di) == 0 && di.width && di.height) {
        plat_render_size(w, h);
        if (di.width * *h < di.height * *w)
            *w = ((*h * di.width / di.height) + 7) & ~15;
        else
            *h = ((*w * di.height / di.width) + 1) & ~1;
        return 1;
    }
    return 0;
}

const char *plat_cmdline(void)
{
    if (duo_player == 2) return "+name \"Player 2\" +color 4 +connect duo";
    if (duo_player == 1)
        return plat_duo_call(PIN_DUO_MODE, NULL, 0) == 1
            ? "-listen 2 +name \"Player 1\" +color 13 +coop 0 +deathmatch 1 +fraglimit 15 +map e1m6"
            : "-listen 2 +name \"Player 1\" +color 13 +deathmatch 0 +coop 1 +fraglimit 0 +map e1m1";
    return QUAKE_CMDLINE;
}

void plat_quit(void) { pin_exit(0); }

void plat_error(const char *msg)
{
    pin_logl(PIN_LOG_ERROR, "quake: Sys_Error: %s", msg);
    pin_exit(1);
}

/* ---- optional stats line over the frame (pgl present hook) ---- */
#if QUAKE_HUD
extern const uint8_t pin_font8x8[95][8];
static unsigned hud_frames;
static uint64_t hud_t0;
static int hud_fps10;

static void hud(void *pixels, int w, int h, int pitch)
{
    uint64_t now = pin_time_us();
    hud_frames++;
    if (!hud_t0) hud_t0 = now;
    if (now - hud_t0 >= 1000000) {
        hud_fps10 = (int)(hud_frames * 10000000ULL / (now - hud_t0));
        hud_frames = 0;
        hud_t0 = now;
    }
    char line[220];
    snprintf(line, sizeof line, "%d.%d fps  %s", hud_fps10 / 10, hud_fps10 % 10, pgl_hud);
    for (int i = 0; line[i] && 4 + 8 * (i + 1) < w; i++) {
        unsigned c = (unsigned char)line[i];
        const uint8_t *g = pin_font8x8[(c >= 32 && c < 127 ? c : '?') - 32];
        for (int y = 0; y < 8 && 4 + y < h; y++)
            for (int x = 0; x < 8; x++) {
                volatile uint32_t *d = (volatile uint32_t *)((char *)pixels + (size_t)(4 + y) * pitch) + 4 + 8 * i + x;
                *d = (g[y] & (1u << x)) ? 0xFFFFFF40u : 0xFF000000u;
            }
    }
}
#endif

/* ---- entry ---- */
int pin_main(int argc, char **argv)
{
#ifdef PIN_GLQUAKE_ENGINE
    const struct pin_engine_launch *game = pin_engine_launch();
    if (!game) {
        pin_log("GLQuake needs a Quake cart.");
        return 0;
    }
    if (!game->format || strcmp(game->format, "quake-pak") || game->format_api != 1 ||
        !game->content_count || !game->content || strcmp(game->content[0], "id1/pak0.pak"))
        pin_panic("GLQuake needs quake-pak API 1 with id1/pak0.pak first");
#endif
    t0_us = pin_time_us();
    const struct pin_boot *boot = pin_boot_info();
    if (boot && boot->get_abi)
        link_api = (const void *)boot->get_abi(PIN_DUO_LINK_ABI, sizeof *link_api);
    if (link_api && link_api->major == PIN_DUO_LINK_ABI && link_api->call) {
        duo_player = 1 + plat_duo_call(PIN_DUO_INDEX, NULL, 0);
        pin_log("Quake Duo: Player %d, %s", duo_player, plat_cmdline());
    }
    /* Extra bindings on top of id's default.cfg (arrows, Ctrl fire, Space
     * jump, Enter/Esc menus): WASD movement, E also jumps. An in-memory
     * read-only file (libc ramfs_add); config.cfg in the save folder still
     * holds the player's own bindings, executed before autoexec. */
    static const char autoexec[] =
        "bind w +forward\nbind s +back\nbind a +moveleft\nbind d +moveright\n"
        "bind e +jump\n";
    ramfs_add("id1/autoexec.cfg", (void *)autoexec, sizeof autoexec - 1);
#if QUAKE_HUD
    pgl_present_hook = hud;
#endif
    pin_log("quake: starting (%s)", pin_game_id());
    quake_main(argc, argv);               /* never returns */
    return 0;
}
