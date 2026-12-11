/*
 * i_pin.c - the Pinstant platform layer for doomgeneric: pin_main, finding
 * the WAD, time (minus time spent paused), keyboard events, lifecycle
 * (PLATFORM_PLAN.md 6c) and presenting Doom's 320x200 8-bit screen.
 *
 * Presenting: Doom draws a 320x200 paletted screen (I_VideoBuffer). It is
 * shown 4:3 (Doom's pixels are taller than wide), pillarboxed, with
 * nearest-neighbour scaling, never smoothed:
 *   DOOM_SCALE_HVS=1  the 320x200 buffer goes to the display as a plane with
 *                     a 4:3 destination rectangle and PIN_FILTER_NEAREST;
 *                     the HVS does the scaling (roadmap M3).
 *   DOOM_SCALE_HVS=0  the CPU expands it to a screen-sized buffer (rows
 *                     duplicated with memcpy; ~6 MB of stores per new frame),
 *                     for kernels that ignore dst rect/filter (the v1 kernel
 *                     stretches the first plane to the full screen, smoothed).
 * A new frame is presented at the next vblank (60 Hz display); the game
 * runs its 35 Hz tics in between.
 *
 * Copyright (C) 2026 The Pinstant authors. Part of the GPL-2.0 Doom engine
 * port (ports/doom), based on doomgeneric (ozkl) / Chocolate Doom / id
 * Software's Doom source.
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
#include <pinstant/pin.h>
#include <pinstant/pin_engine.h>

#include "doomgeneric.h"
#include "doomkeys.h"
#include "doomtype.h"
#include "d_event.h"
#include "i_sound.h"

#ifndef DOOM_SCALE_HVS
#define DOOM_SCALE_HVS 0
#endif

#define SRC_W 320
#define SRC_H 200

void M_SaveDefaults(void);
extern boolean main_loop_started;

/* ------------------------------------------------------------ time */
static uint64_t t0_us, paused_us;

uint32_t DG_GetTicksMs(void)
{
    return (uint32_t)((pin_time_us() - t0_us - paused_us) / 1000);
}

static void pump(void);

void DG_SleepMs(uint32_t ms)
{
    pump();
    if (ms) pin_sleep_us((uint64_t)ms * 1000);
    else pin_yield();
}

void DG_SetWindowTitle(const char *title) { pin_log("doom: %s", title); }

/* ------------------------------------------------------------ keys */
/* HID usage -> Doom key (data1, used for bindings). WASD move/strafe on top
 * of the arrows; the typed character (data2: cheats, savegame names) stays
 * the letter itself, so iddqd and friends still work. */
static int hid_to_doom(unsigned u)
{
    switch (u) {
    case 0x1A: return KEY_UPARROW;        /* W */
    case 0x16: return KEY_DOWNARROW;      /* S */
    case 0x04: return KEY_STRAFE_L;       /* A */
    case 0x07: return KEY_STRAFE_R;       /* D */
    case 0x08: return KEY_USE;            /* E (also Space) */
    }
    if (u >= 0x04 && u <= 0x1D) return 'a' + (int)(u - 0x04);
    if (u >= 0x1E && u <= 0x26) return '1' + (int)(u - 0x1E);
    if (u >= 0x3A && u <= 0x43) return KEY_F1 + (int)(u - 0x3A);
    switch (u) {
    case 0x27: return '0';
    case 0x28: case 0x58: return KEY_ENTER;
    case 0x29: return KEY_ESCAPE;
    case 0x2A: return KEY_BACKSPACE;
    case 0x2B: return KEY_TAB;
    case 0x2C: return KEY_USE;            /* Space */
    case 0x2D: case 0x56: return KEY_MINUS;
    case 0x2E: case 0x57: return KEY_EQUALS;
    case 0x2F: return '[';
    case 0x30: return ']';
    case 0x31: return '\\';
    case 0x33: return ';';
    case 0x34: return '\'';
    case 0x35: return '`';
    case 0x36: return ',';
    case 0x37: return '.';
    case 0x38: return '/';
    case 0x39: return KEY_CAPSLOCK;
    case 0x44: return KEY_F11;
    case 0x45: return KEY_F12;
    case 0x48: return KEY_PAUSE;
    case 0x49: return KEY_INS;
    case 0x4B: return KEY_PGUP;
    case 0x4C: return KEY_DEL;
    case 0x4D: return KEY_END;
    case 0x4E: return KEY_PGDN;
    case 0x4F: return KEY_RIGHTARROW;
    case 0x50: return KEY_LEFTARROW;
    case 0x51: return KEY_DOWNARROW;
    case 0x52: return KEY_UPARROW;
    case 0xE0: case 0xE4: return KEY_FIRE;     /* Ctrl */
    case 0xE1: case 0xE5: return KEY_RSHIFT;   /* Shift: run */
    case 0xE2: case 0xE6: return KEY_RALT;     /* Alt: strafe */
    }
    return 0;      /* Home (0x4A) never arrives: the OS overlay owns it */
}

static int shift_down;

#define QSIZE 128
static event_t q[QSIZE];
static int qh, qt;

static void push(evtype_t type, int key, int ch)
{
    if (!key) return;
    int n = (qt + 1) % QSIZE;
    if (n == qh) return;
    q[qt].type = type;
    q[qt].data1 = key;
    q[qt].data2 = ch;
    q[qt].data3 = q[qt].data4 = 0;
    qt = n;
}

/* Release every key Doom thinks is held (overlay opened, etc.). */
static uint8_t held[256];
static void release_all(void)
{
    for (int u = 0; u < 256; u++)
        if (held[u]) { held[u] = 0; push(ev_keyup, hid_to_doom((unsigned)u), 0); }
    shift_down = 0;
}

static void quit_now(int code) __attribute__((noreturn));
static void quit_now(int code)
{
    if (main_loop_started) M_SaveDefaults();     /* default.cfg -> save folder */
    I_ShutdownSound(); I_ShutdownMusic();
    pin_exit(code);
}

/* Drain kernel events: keys into the queue, lifecycle handled here. */
static void pump(void)
{
    struct pin_event e;
    while (pin_input_poll(&e)) {
        switch (e.type) {
        case PIN_EV_KEY_DOWN:
            if (e.code == 0xE1 || e.code == 0xE5) shift_down = 1;
            if (e.value != 0) break;                         /* Doom repeats nothing itself */
            if (e.code < 256) held[e.code] = 1;
            push(ev_keydown, hid_to_doom(e.code), pin_key_to_ascii((int)e.code, shift_down));
            break;
        case PIN_EV_KEY_UP:
            if (e.code == 0xE1 || e.code == 0xE5) shift_down = 0;
            if (e.code < 256) held[e.code] = 0;
            push(ev_keyup, hid_to_doom(e.code), 0);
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

/* Called from I_GetEvent (i_input.c) once per tic. */
void I_PinGetEvents(void)
{
    pump();
    while (qh != qt) {
        D_PostEvent(&q[qh]);
        qh = (qh + 1) % QSIZE;
    }
}

int DG_GetKey(int *pressed, unsigned char *key) { (void)pressed; (void)key; return 0; }

/* ------------------------------------------------------------ video */
static int scr_w = 1920, scr_h = 1080;
static int dst_x, dst_y, dst_w, dst_h;           /* 4:3 rectangle on the screen */
static struct pin_bo bo[2];
static int buf_w, buf_h, buf_pitch;              /* pixels */
static int cur;
static int video_ok;
#if !DOOM_SCALE_HVS
static uint16_t xmap[4096];                      /* dst column -> src column */
#endif

void DG_Init(void)
{
    pin_screen_size(&scr_w, &scr_h);
    if (scr_w <= 0 || scr_h <= 0) { scr_w = 1920; scr_h = 1080; }
    /* 4:3, as tall as the screen, centred */
    dst_h = scr_h;
    dst_w = scr_h * 4 / 3;
    if (dst_w > scr_w) { dst_w = scr_w; dst_h = scr_w * 3 / 4; }
    dst_x = (scr_w - dst_w) / 2;
    dst_y = (scr_h - dst_h) / 2;
#if DOOM_SCALE_HVS
    buf_w = SRC_W; buf_h = SRC_H;
#else
    buf_w = scr_w; buf_h = scr_h;
    if (dst_w > 4096) pin_panic("doom: screen too wide");
    for (int x = 0; x < dst_w; x++) xmap[x] = (uint16_t)(x * SRC_W / dst_w);
#endif
    buf_pitch = (buf_w + 3) & ~3;
    for (int i = 0; i < 2; i++) {
        int r = pin_abi()->gpu_bo_create((uint64_t)buf_pitch * buf_h * 4, PIN_BO_SCANOUT | PIN_BO_CACHED, &bo[i]);
        if (r < 0) pin_panic("doom: no scanout buffer (%d)", r);
        memset(bo[i].map, 0, (size_t)buf_pitch * buf_h * 4);  /* black pillarbox bars, once */
        pin_cache_clean(bo[i].map, (size_t)bo[i].size);
    }
    video_ok = 1;
    pin_log("doom: screen %dx%d, picture %dx%d at %d,%d (%s scaling)", scr_w, scr_h, dst_w, dst_h,
            dst_x, dst_y, DOOM_SCALE_HVS ? "HVS nearest" : "CPU nearest");
}

void DG_DrawFrame(void) { }

/* Called by I_FinishUpdate (i_video.c) with Doom's screen and palette. */
void DG_PresentPal8(const uint8_t *src, const uint32_t *pal)
{
    if (!video_ok) return;
    struct pin_bo *b = &bo[cur];
    uint32_t *base = (uint32_t *)b->map;
    struct pin_plane p;
    memset(&p, 0, sizeof p);
#if DOOM_SCALE_HVS
    for (int y = 0; y < SRC_H; y++) {
        const uint8_t *s = src + y * SRC_W;
        uint32_t *d = base + (size_t)y * buf_pitch;
        for (int x = 0; x < SRC_W; x++) d[x] = pal[s[x]];
    }
    pin_cache_clean(base, (size_t)buf_pitch * SRC_H * 4);
    p.dst_x = dst_x; p.dst_y = dst_y;
    p.dst_w = (uint32_t)dst_w; p.dst_h = (uint32_t)dst_h;
#else
    int prev = -1;
    uint32_t *first = 0;
    for (int y = 0; y < dst_h; y++) {
        int sy = y * SRC_H / dst_h;
        uint32_t *d = base + (size_t)(dst_y + y) * buf_pitch + dst_x;
        if (sy == prev) { memcpy(d, first, (size_t)dst_w * 4); continue; }
        const uint8_t *s = src + sy * SRC_W;
        for (int x = 0; x < dst_w; x++) d[x] = pal[s[xmap[x]]];
        prev = sy;
        first = d;
    }
    pin_cache_clean(base + (size_t)dst_y * buf_pitch, (size_t)buf_pitch * dst_h * 4);
    /* full screen at unity: dst 0,0 = fit (same size, so no scaling) */
#endif
    p.bo_handle = b->handle;
    p.format = PIN_FMT_XRGB8888;
    p.pitch = (uint32_t)buf_pitch * 4;
    p.src_w = (uint32_t)buf_w;
    p.src_h = (uint32_t)buf_h;
    p.alpha = 255;
    p.filter = PIN_FILTER_NEAREST;
    pin_abi()->display_commit(&p, 1, PIN_COMMIT_WAIT);
    cur ^= 1;
    pump();
}

/* ------------------------------------------------------------ WAD */
/* The WAD to play: -iwad from the launcher, else manifest.json "content"[0]
 * of the launched game (PLATFORM_PLAN.md 6d), else the first *.wad in the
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
        if (pin_key_pressed(PIN_KEY_ESCAPE) || pin_key_pressed(PIN_KEY_ENTER)) break;
        pin_fb_clear(&fb, PIN_RGB(24, 8, 8));
        pin_fb_text(&fb, 40, 120, 3, PIN_RGB(230, 60, 40), "DOOM ENGINE");
        pin_fb_text(&fb, 40, 170, 2, PIN_RGB(220, 220, 220), "Runs Doom WAD games.");
        pin_fb_text(&fb, 40, 200, 2, PIN_RGB(220, 220, 220), "Start one from the dashboard.");
        pin_fb_text(&fb, 40, 260, 1, PIN_RGB(150, 150, 150), "Esc or Enter: back");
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

    doomgeneric_Create(n, args);
    for (;;)
        doomgeneric_Tick();
    return 0;
}
