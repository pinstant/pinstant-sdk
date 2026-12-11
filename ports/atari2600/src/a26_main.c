#include "../../common/stream_output.h"
/*
 * a26_main.c - the Pinstant front end of the Atari 2600 engine: pin_main,
 * loading the cartridge of the launched game (PLATFORM_PLAN.md 6d),
 * keyboard (and, when the ABI has them, gamepad) input, console switches,
 * presenting the TIA picture, TIA sound, save states and the overlay tab.
 *
 * Picture: the TIA makes 160 pixels per scan line. NTSC shows 216 lines
 * (5x = 1080 screen rows), PAL 256 lines (4x). A TIA pixel is 12/7 of a
 * scan line wide on a real TV (3.58 MHz colour clock vs. the 12.27 MHz
 * square-pixel rate of a 240-line field), so the picture is 1371x1080 for
 * NTSC, pillarboxed, nearest-neighbour (sharp) scaling:
 *   A26_SCALE_HVS=1  the 160xN frame goes to the display as a plane with a
 *                    destination rectangle and PIN_FILTER_NEAREST; the HVS
 *                    does the scaling.
 *   A26_SCALE_HVS=0  the CPU expands it to a screen-sized buffer (only the
 *                    lines that changed since that buffer was last shown),
 *                    for kernels that stretch the first plane to the whole
 *                    screen and ignore dst rect/filter (the v1 kernel).
 * One emulated frame per vblank for 60 Hz (NTSC) games; PAL (50 Hz) games
 * run at their own rate on the 60 Hz display (5 frames per 6 vblanks).
 *
 * Copyright (C) 2026 The Pinstant authors. Part of the GPL-2.0 Atari 2600
 * engine (ports/atari2600), based on z26 by John Saeger and contributors.
 *
 * This program is free software; you can redistribute it and/or modify it
 * under the terms of the GNU General Public License version 2 as published
 * by the Free Software Foundation.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <pinstant/pin.h>
#include <pinstant/pin_engine.h>

#include "a26.h"
#include "sdl_keys.h"

#ifndef A26_SCALE_HVS
#define A26_SCALE_HVS 0
#endif

#define SRC_W 160
#define MAX_LINES 256

void a26_log(const char *fmt, ...)
{
    char b[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(b, sizeof b, fmt, ap);
    va_end(ap);
    pin_log("%s", b);
}

/* ------------------------------------------------------------ settings
 * Per game, in the game's save folder: console switches. */
#define SET_MAGIC 0x53363241u   /* "A26S" */
struct a26_settings {
    uint32_t magic, version;
    uint8_t color, p0_hard, p1_hard, tall;   /* tall: the game draws more than 216 NTSC lines */
    uint8_t win_off, win_known, _pad[2];      /* first line of the 216-line NTSC window */
};
static struct a26_settings set = { SET_MAGIC, 1, 1, 0, 0, 0, 12, 0, {0, 0} };
static int set_dirty;

static void settings_load(void)
{
    struct a26_settings s;
    if (pin_save_read("a26.cfg", &s, sizeof s) == (int64_t)sizeof s && s.magic == SET_MAGIC && s.version == 1)
        set = s;
}
static void settings_save(void)
{
    if (!set_dirty) return;
    if (pin_save_write("a26.cfg", &set, sizeof set) == 0) set_dirty = 0;
}
static void apply_switches(void) { a26_set_switches(set.color, set.p0_hard, set.p1_hard); }

/* ------------------------------------------------------------ video */
static int scr_w = 1920, scr_h = 1080;
static int show_first, show_lines, scale_y;      /* rows of the z26 buffer shown */
static int dst_x, dst_y, dst_w, dst_h;
static struct pin_bo bo[2];
static int buf_w, buf_h, buf_pitch;
static int cur, video_ok, video_pal = -1;
static uint32_t pal32[128];
#if !A26_SCALE_HVS
static uint16_t xmap[4096];
static uint8_t shown[2][MAX_LINES][SRC_W];       /* what each buffer shows, per line */
static uint8_t shown_valid[2][MAX_LINES];
#endif

static void palette_update(void)
{
    const uint8_t *p = a26_palette();
    for (int i = 0; i < 128; i++)
        pal32[i] = 0xFF000000u | ((uint32_t)p[3 * i] << 16) | ((uint32_t)p[3 * i + 1] << 8) | p[3 * i + 2];
}

static void video_layout(int pal)
{
    video_pal = pal;
    /* lines of the z26 buffer (it starts at z26's CFirst line) */
    if (pal)           { show_first = 0;  show_lines = 256; }
    else if (set.tall) { show_first = 0;  show_lines = 240; }
    else               { show_first = set.win_off; show_lines = 216; }
    scale_y = scr_h / show_lines;
    if (scale_y < 1) scale_y = 1;
    dst_h = show_lines * scale_y;
    /* pixel aspect: NTSC 12/7, PAL 2.08 (colour clock vs square pixels) */
    dst_w = pal ? (SRC_W * scale_y * 208 + 50) / 100 : (SRC_W * scale_y * 12 + 3) / 7;
    if (dst_w > scr_w) dst_w = scr_w;
    dst_x = (scr_w - dst_w) / 2;
    dst_y = (scr_h - dst_h) / 2;
#if !A26_SCALE_HVS
    for (int x = 0; x < dst_w; x++) xmap[x] = (uint16_t)(x * SRC_W / dst_w);
    memset(shown_valid, 0, sizeof shown_valid);
    for (int i = 0; i < 2; i++) if (bo[i].map) {
        memset(bo[i].map, 0, (size_t)buf_pitch * buf_h * 4);
        pin_cache_clean(bo[i].map, (size_t)buf_pitch * buf_h * 4);
    }
#endif
    palette_update();
    pin_log("a26: %s, %d lines from %d x%d -> %dx%d at %d,%d (%s)", pal ? "PAL" : "NTSC", show_lines, show_first, scale_y,
            dst_w, dst_h, dst_x, dst_y, A26_SCALE_HVS ? "HVS nearest" : "CPU nearest");
}

static void video_init(void)
{
    pin_screen_size(&scr_w, &scr_h);
    if (scr_w <= 0 || scr_h <= 0 || scr_w > 4096) { scr_w = 1920; scr_h = 1080; }
#if A26_SCALE_HVS
    buf_w = SRC_W; buf_h = MAX_LINES;
#else
    buf_w = scr_w; buf_h = scr_h;
#endif
    buf_pitch = (buf_w + 3) & ~3;
    for (int i = 0; i < 2; i++) {
        int r = pin_abi()->gpu_bo_create((uint64_t)buf_pitch * buf_h * 4, PIN_BO_SCANOUT | PIN_BO_CACHED, &bo[i]);
        if (r < 0) pin_panic("a26: no scanout buffer (%d)", r);
        memset(bo[i].map, 0, (size_t)buf_pitch * buf_h * 4);
        pin_cache_clean(bo[i].map, (size_t)bo[i].size);
    }
    video_ok = 1;
}

/* the current frame as XRGB, src lines [show_first, +show_lines) -> callback per line */
static const uint8_t *frame_line(const uint8_t *fb, int width, int line)
{
    return fb + (size_t)line * width;            /* z26 stores each TIA pixel twice */
}

/* PAL timing (50 Hz, 312 lines) vs NTSC/PAL60 (60 Hz, 262 lines): by the
 * game's line count, not by its palette */
static int pal_state, pal_count;
static void pal_update(void)                      /* once per emulated frame */
{
    int p = a26_lines_in_frame() > 287;
    if (p == pal_state) { pal_count = 0; return; }
    if (++pal_count >= 20) { pal_state = p; pal_count = 0; }   /* ignore start-up glitches */
}
static int pal_timing(void) { return pal_state; }

/* NTSC games are shown 216 lines tall (5x = 1080 rows). The window over
 * z26's 240 NTSC lines follows what the game draws: a frame whose picture
 * (non-black rows) sticks out of the window for 10 frames in a row moves the
 * window to cover it, or, if it is taller than 216 lines, switches to all 240
 * lines at 4x. Expand-only and remembered per game, so it settles at once. */
static int win_lo = 999, win_hi = -1, win_miss;
static void window_track(const uint8_t *fb, int w)
{
    int lo = -1, hi = -1;
    for (int y = 0; y < 240; y++) {
        const uint8_t *s = frame_line(fb, w, y);
        for (int x = 0; x < SRC_W * 2; x += 2) if (s[x] & 127) { if (lo < 0) lo = y; hi = y; break; }
    }
    if (lo < 0) return;
    if (lo >= set.win_off && hi < set.win_off + 216) { win_miss = 0; return; }
    if (++win_miss < 10) return;
    win_miss = 0;
    if (lo < win_lo) win_lo = lo;
    if (hi > win_hi) win_hi = hi;
    if (win_hi - win_lo + 1 > 216) set.tall = 1;
    else {
        int off = (win_lo + win_hi + 1) / 2 - 108;
        if (off < 0) off = 0;
        if (off > 24) off = 24;
        if (off > win_lo) off = win_lo;
        if (off + 216 <= win_hi) off = win_hi - 215;
        set.win_off = (uint8_t)off;
    }
    set_dirty = 1;
    video_pal = -1;                               /* re-layout */
}

static void present(void)
{
    int w, lines, first;
    const uint8_t *fb = a26_frame(&w, &lines, &first);
    int pal = pal_timing();
    if (!pal && !set.tall && w > 0) window_track(fb, w);
    if (pal != video_pal) video_layout(pal);
    palette_update();
    struct pin_bo *b = &bo[cur];
    uint32_t *base = (uint32_t *)b->map;
    struct pin_plane p;
    memset(&p, 0, sizeof p);
#if A26_SCALE_HVS
    for (int y = 0; y < show_lines; y++) {
        const uint8_t *s = frame_line(fb, w, show_first + y);
        uint32_t *d = base + (size_t)y * buf_pitch;
        for (int x = 0; x < SRC_W; x++) d[x] = pal32[s[2 * x] & 127];
    }
    pin_cache_clean(base, (size_t)buf_pitch * show_lines * 4);
    p.src_w = SRC_W; p.src_h = (uint32_t)show_lines;
    p.dst_x = dst_x; p.dst_y = dst_y; p.dst_w = (uint32_t)dst_w; p.dst_h = (uint32_t)dst_h;
#else
    uint8_t row[SRC_W];
    for (int y = 0; y < show_lines; y++) {
        const uint8_t *s = frame_line(fb, w, show_first + y);
        for (int x = 0; x < SRC_W; x++) row[x] = s[2 * x] & 127;
        if (shown_valid[cur][y] && !memcmp(shown[cur][y], row, SRC_W)) continue;
        memcpy(shown[cur][y], row, SRC_W);
        shown_valid[cur][y] = 1;
        uint32_t *d0 = base + (size_t)(dst_y + y * scale_y) * buf_pitch + dst_x;
        for (int x = 0; x < dst_w; x++) d0[x] = pal32[row[xmap[x]]];
        for (int r = 1; r < scale_y; r++) memcpy(d0 + (size_t)r * buf_pitch, d0, (size_t)dst_w * 4);
        pin_cache_clean(d0, ((size_t)(scale_y - 1) * buf_pitch + dst_w) * 4);
    }
    p.src_w = (uint32_t)buf_w; p.src_h = (uint32_t)buf_h;
#endif
    p.bo_handle = b->handle;
    p.format = PIN_FMT_XRGB8888;
    p.pitch = (uint32_t)buf_pitch * 4;
    p.alpha = 255;
    p.filter = PIN_FILTER_NEAREST;
    pin_abi()->display_commit(&p, 1, PIN_COMMIT_WAIT);
    cur ^= 1;
}

/* Thumbnail for save states: the picture at its TV aspect, 180 tall. */
#define THUMB_H 180
static uint32_t thumb[320 * THUMB_H];
static int thumb_w;
static void make_thumb(void)
{
    int w, lines, first;
    const uint8_t *fb = a26_frame(&w, &lines, &first);
    thumb_w = dst_w * THUMB_H / dst_h;
    if (thumb_w > 320) thumb_w = 320;
    for (int y = 0; y < THUMB_H; y++) {
        const uint8_t *s = frame_line(fb, w, show_first + y * show_lines / THUMB_H);
        for (int x = 0; x < thumb_w; x++) thumb[y * thumb_w + x] = pal32[s[2 * (x * SRC_W / thumb_w)] & 127];
    }
}

/* ------------------------------------------------------------ audio
 * The TIA makes 2 samples per scan line (31.4 kHz NTSC, 31.25 kHz PAL).
 * They are resampled (linear) to the kernel's rate, mono -> stereo S16.
 * The step is trimmed by +-0.5% to keep the queue near its target. */
static int audio_ok;
static struct port_stream output = { .voice = PIN_E_NOSYS };
static uint32_t audio_rate = 48000;
static int16_t tia_buf[4096];
static int tia_n;
static int16_t out_buf[2 * 4096];
static uint32_t phase;                            /* 16.16 position in tia_buf */
static int16_t last_sample;

/* The TIA output is unipolar (0 = silence); a DC-blocking high-pass
 * (~20 Hz) centres it. */
static int32_t hp_x, hp_y;
static int16_t dc_block(int x)
{
    int32_t y = x * 256 - hp_x + hp_y - (hp_y >> 8);
    hp_x = x * 256;
    hp_y = y;
    y >>= 8;
    return (int16_t)(y > 32767 ? 32767 : y < -32768 ? -32768 : y);
}

void a26_audio_push(uint8_t s0, uint8_t s1)
{
    if (!audio_ok || tia_n > (int)(sizeof tia_buf / sizeof tia_buf[0]) - 2) return;
    tia_buf[tia_n++] = dc_block(s0 * 96);
    tia_buf[tia_n++] = dc_block(s1 * 96);
}

static void audio_init(void)
{
    if (!port_stream_open(&output, 48000)) { pin_log("a26: no stream audio (%d), running silent", output.voice); return; }
    audio_rate = 48000;
    audio_ok = 1;
    pin_log("a26: audio %u Hz, stereo", audio_rate);
}

static void audio_flush(void)
{
    if (!audio_ok) { tia_n = 0; return; }
    if (!port_stream_flush(&output)) { audio_ok = 0; tia_n = 0; return; }
    if (PORT_PCM_FRAMES - output.frames < 4096 || tia_n < 2) return;
    double tia_rate = 2.0 * 15699.6;             /* scan lines per second x 2 (NTSC colour clock / 228) */
    if (pal_timing()) tia_rate = 2.0 * 15556.0; /* PAL: 3.546894 MHz / 228 */
    double step = tia_rate / audio_rate;
    int q = port_stream_queued(&output);
    if (q < 0) { audio_ok = 0; return; }
    int target = (int)(audio_rate / 20);          /* 50 ms */
    if (q > target + target / 2) step *= 1.005;
    else if (q >= 0 && q < target / 2) step *= 0.995;
    uint32_t st = (uint32_t)(step * 65536.0);
    int n = 0;
    while ((phase >> 16) + 1 < (uint32_t)tia_n && n < 4096) {
        uint32_t i = phase >> 16, f = phase & 0xffff;
        int v = (tia_buf[i] * (int)(65536 - f) + tia_buf[i + 1] * (int)f) >> 16;
        out_buf[2 * n] = out_buf[2 * n + 1] = (int16_t)v;
        n++;
        phase += st;
    }
    uint32_t used = phase >> 16;
    if (used > (uint32_t)tia_n) used = (uint32_t)tia_n;
    memmove(tia_buf, tia_buf + used, (size_t)(tia_n - (int)used) * sizeof tia_buf[0]);
    tia_n -= (int)used;
    phase &= 0xffff;
    if (n) { port_stream_append(&output, out_buf, (unsigned)n); last_sample = out_buf[2 * (n - 1)]; }
}

/* ------------------------------------------------------------ input
 * Keyboard (HID usages) -> z26's key table (sdl_keys.h names):
 *   left joystick:  arrows, fire = Space / Left Ctrl / Z
 *   right joystick: W A S D, fire = Left Shift / Q
 *   paddles (left port): Left/Right = paddle A, Up/Down = paddle B,
 *                   Space / Z = A's button, X / Right Shift = B's button
 *   console: F1 or Enter = Reset, F2 or Tab = Select (held),
 *            F3 = colour / B&W, F4 = left difficulty A/B, F5 = right difficulty A/B
 *   save states: F6 = save slot 1, F7 = load slot 1 (the overlay has 4 slots) */
static void map_keys(void)
{
    int fire0 = pin_key_down(PIN_KEY_SPACE) || pin_key_down(PIN_KEY_LEFTCTRL) || pin_key_down(PIN_KEY_Z);
    a26_set_key(SDLK_LEFT, pin_key_down(PIN_KEY_LEFT));
    a26_set_key(SDLK_RIGHT, pin_key_down(PIN_KEY_RIGHT));
    a26_set_key(SDLK_UP, pin_key_down(PIN_KEY_UP));
    a26_set_key(SDLK_DOWN, pin_key_down(PIN_KEY_DOWN));
    a26_set_key(SDLK_LCTRL, fire0);
    a26_set_key(SDLK_RSHIFT, pin_key_down(PIN_KEY_X) || pin_key_down(PIN_KEY_RIGHTSHIFT));
    /* right joystick: z26 uses S/F/E/D + N */
    a26_set_key(SDLK_s, pin_key_down(PIN_KEY_A));
    a26_set_key(SDLK_f, pin_key_down(PIN_KEY_D));
    a26_set_key(SDLK_e, pin_key_down(PIN_KEY_W));
    a26_set_key(SDLK_d, pin_key_down(PIN_KEY_S));
    a26_set_key(SDLK_n, pin_key_down(PIN_KEY_LEFTSHIFT) || pin_key_down(PIN_KEY_Q));
}

static int reset_frames, select_frames;           /* overlay buttons hold the switch a while */
static int pad_reset, pad_select;

static void console_switches(void)
{
    int reset = pin_key_down(PIN_KEY_F1) || pin_key_down(PIN_KEY_ENTER) || reset_frames > 0 || pad_reset;
    int select = pin_key_down(PIN_KEY_F2) || pin_key_down(PIN_KEY_TAB) || select_frames > 0 || pad_select;
    a26_set_key(SDLK_F1, reset);
    a26_set_key(SDLK_F2, select);
    if (reset_frames > 0) reset_frames--;
    if (select_frames > 0) select_frames--;
    if (pin_key_pressed(PIN_KEY_F3)) { set.color ^= 1; set_dirty = 1; }
    if (pin_key_pressed(PIN_KEY_F4)) { set.p0_hard ^= 1; set_dirty = 1; }
    if (pin_key_pressed(PIN_KEY_F5)) { set.p1_hard ^= 1; set_dirty = 1; }
    apply_switches();
}

/* Gamepads: PIN_EV_PAD_* are "(later)" in ABI 1.0-rc3; the codes below are
 * used once pin_abi.h defines them (🟥F). Pad 0 -> left port, pad 1 -> right
 * port; left stick or d-pad = joystick, stick X = paddle, A/B = fire,
 * Start = Reset, Back/Select = Select. */
static int pads_seen;
static void on_event(const struct pin_event *ev)
{
    int pad = ev->device > 0 ? (ev->device - 1) & 1 : 0;
    if (ev->type == PIN_EV_PAD_AXIS) {
        if (!pads_seen) { pads_seen = 1; a26_use_pads(1); }
        a26_set_axis(pad, ev->code & 1, ev->value);
    } else if (ev->type == PIN_EV_PAD_BUTTON) {
        if (!pads_seen) { pads_seen = 1; a26_use_pads(1); }
#ifdef PIN_PAD_A
        int c = ev->code;
        if (c == PIN_PAD_A) a26_set_button(pad, 0, ev->value);
        else if (c == PIN_PAD_B) a26_set_button(pad, 1, ev->value);
#ifdef PIN_PAD_START
        else if (c == PIN_PAD_START) pad_reset = ev->value != 0;
#endif
#ifdef PIN_PAD_BACK
        else if (c == PIN_PAD_BACK) pad_select = ev->value != 0;
#endif
#else
        a26_set_button(pad, ev->code & 1, ev->value);
#endif
    }
}

/* ------------------------------------------------------------ save states */
#define NSLOTS 4
static char slots_text[NSLOTS * 24];
static uint8_t *state_buf;
static size_t state_cap;

enum { IT_SLOTS = 1, IT_HDR, IT_RESET, IT_SELECT, IT_COLOR, IT_P0, IT_P1, IT_HELP };
static struct pin_overlay_item items[] = {
    { .id = IT_SLOTS, .kind = PIN_OVI_SLOTS, .max = NSLOTS, .label = "Save states", .text = slots_text },
    { .id = IT_HDR, .kind = PIN_OVI_HEADER, .label = "Console" },
    { .id = IT_RESET, .kind = PIN_OVI_BUTTON, .flags = PIN_OVF_RESUMES, .label = "Game Reset", .text = "F1 / Enter" },
    { .id = IT_SELECT, .kind = PIN_OVI_BUTTON, .flags = PIN_OVF_RESUMES, .label = "Game Select", .text = "F2 / Tab" },
    { .id = IT_COLOR, .kind = PIN_OVI_CHOICE, .label = "TV type (F3)", .text = "B&W\nColour" },
    { .id = IT_P0, .kind = PIN_OVI_CHOICE, .label = "Left difficulty (F4)", .text = "B (easy)\nA (hard)" },
    { .id = IT_P1, .kind = PIN_OVI_CHOICE, .label = "Right difficulty (F5)", .text = "B (easy)\nA (hard)" },
    { .id = IT_HELP, .kind = PIN_OVI_INFO, .label = "Keys", .text = "Arrows + Space: joystick; WASD + Shift: player 2" },
};
#define NITEMS (sizeof items / sizeof items[0])
static int overlay_ok;

static void slots_refresh(void)
{
    char *p = slots_text;
    for (int i = 0; i < NSLOTS; i++)
        p += sprintf(p, "%s%s", i ? "\n" : "", pin_state_exists(i) ? "Saved" : "");
}

static void overlay_sync(void)
{
    if (!overlay_ok) return;
    items[4].value = set.color; items[5].value = set.p0_hard; items[6].value = set.p1_hard;
    for (unsigned i = 0; i < NITEMS; i++) pin_overlay_update(&items[i]);
}

static int state_save(int slot)
{
    size_t need = a26_state_size();
    if (need > state_cap) { free(state_buf); state_buf = malloc(need); state_cap = state_buf ? need : 0; }
    if (!state_buf) return -1;
    size_t n = a26_state_save(state_buf, state_cap);
    if (!n) return -1;
    make_thumb();
    int r = pin_state_write(slot, state_buf, n, thumb, (uint32_t)thumb_w, THUMB_H);
    pin_log("a26: state %d saved (%u bytes): %d", slot, (unsigned)n, r);
    slots_refresh();
    if (overlay_ok) { pin_overlay_update(&items[0]); pin_state_show_thumb(IT_SLOTS, slot); }
    return r;
}

static int state_load(int slot)
{
    size_t len;
    void *d = pin_state_load(slot, &len);
    if (!d) return -1;
    int r = a26_state_load(d, len);
    free(d);
    pin_log("a26: state %d load: %d", slot, r);
    if (r == 0) { apply_switches(); video_pal = -1; }
    return r;
}

static void overlay_init(const char *title)
{
    slots_refresh();
    items[4].value = set.color; items[5].value = set.p0_hard; items[6].value = set.p1_hard;
    overlay_ok = pin_overlay_set(title, items, NITEMS) >= 0;
    if (!overlay_ok) { pin_log("a26: no overlay tab on this kernel"); return; }
    for (int i = 0; i < NSLOTS; i++) if (pin_state_exists(i)) pin_state_show_thumb(IT_SLOTS, i);
}

static void overlay_events(void)
{
    struct pin_event ev;
    while (pin_overlay_next(&ev)) {
        if (ev.type == PIN_EV_OVERLAY_ACTIVATE) {
            if (ev.code == IT_SLOTS) {
                if (ev.value2 == PIN_OVSLOT_SAVE) state_save(ev.value);
                else if (ev.value2 == PIN_OVSLOT_LOAD) state_load(ev.value);
                else if (ev.value2 == PIN_OVSLOT_DELETE) {
                    pin_state_delete(ev.value);
                    pin_abi()->overlay_slot_image(IT_SLOTS, (uint32_t)ev.value, NULL, 0, 0, 0);
                    slots_refresh();
                    pin_overlay_update(&items[0]);
                }
            } else if (ev.code == IT_RESET) reset_frames = 6;
            else if (ev.code == IT_SELECT) select_frames = 6;
        } else if (ev.type == PIN_EV_OVERLAY_CHANGE) {
            if (ev.code == IT_COLOR) set.color = ev.value != 0;
            else if (ev.code == IT_P0) set.p0_hard = ev.value != 0;
            else if (ev.code == IT_P1) set.p1_hard = ev.value != 0;
            set_dirty = 1;
            apply_switches();
        }
    }
}

/* ------------------------------------------------------------ lifecycle */
static volatile int want_flush;
static void (*prev_hook)(const struct pin_event *);
static void lifecycle_hook(const struct pin_event *ev)
{
    if (ev->type == PIN_EV_SUSPENDING || ev->type == PIN_EV_QUIT_REQUEST) want_flush = 1;
    on_event(ev);
    if (prev_hook) prev_hook(ev);
}

/* ------------------------------------------------------------ no game */
static int about_screen(void)
{
    struct pin_fb fb;
    if (pin_fb_init(&fb, 640, 360) < 0) return 0;
    while (!pin_quit_requested()) {
        pin_input_update();
        if (pin_key_pressed(PIN_KEY_ESCAPE) || pin_key_pressed(PIN_KEY_ENTER)) break;
        pin_fb_clear(&fb, PIN_RGB(24, 16, 8));
        pin_fb_text(&fb, 40, 60, 3, PIN_RGB(240, 200, 120), "Atari 2600 engine");
        pin_fb_text(&fb, 40, 130, 1, PIN_RGB(220, 220, 220), "Start an Atari 2600 game from the dashboard.");
        pin_fb_text(&fb, 40, 160, 1, PIN_RGB(160, 160, 160), "Based on z26 by John Saeger and contributors (GPL-2.0).");
        pin_fb_text(&fb, 40, 300, 1, PIN_RGB(160, 160, 160), "Enter / Esc: back");
        pin_fb_present(&fb);
    }
    pin_fb_free(&fb);
    return 0;
}

static const char *base_name(const char *p)
{
    const char *s = strrchr(p, '/');
    return s ? s + 1 : p;
}

int pin_main(int argc, char **argv)
{
    (void)argc; (void)argv;
    const char *rom_path = NULL;
    if (pin_engine_launch() && pin_engine_content_count() > 0) rom_path = pin_engine_content(0);
    if (!rom_path) return about_screen();

    size_t len = 0;
    void *rom = pin_game_load(rom_path, &len);
    if (!rom) pin_panic("a26: cannot read %s", rom_path);
    int r = a26_load(rom, len, base_name(rom_path));
    free(rom);
    if (r < 0) pin_panic("a26: %s: unsupported cartridge (%d)", rom_path, r);
    pin_log("a26: %s, %u bytes, crc %08x, controllers %d/%d", rom_path, (unsigned)len, a26_crc(),
            a26_left_controller(), a26_right_controller());

    settings_load();
    apply_switches();
    video_init();
    video_layout(0);
    audio_init();
    char title[64];
    if (pin_engine_manifest_str("title", title, sizeof title) <= 0) snprintf(title, sizeof title, "Atari 2600");
    overlay_init(title);
    prev_hook = pin_input_event_hook;
    pin_input_event_hook = lifecycle_hook;

    uint32_t acc = 0;                             /* emulated frames, in 1/1000 per vblank */
    while (!pin_quit_requested()) {
        pin_input_update();
        overlay_events();
        if (want_flush) { settings_save(); want_flush = 0; }
        if (pin_paused()) { present(); continue; }   /* blocks until resumed or an overlay event */
        map_keys();
        console_switches();
        if (pin_key_pressed(PIN_KEY_F6)) state_save(0);
        if (pin_key_pressed(PIN_KEY_F7)) state_load(0);
        /* game frame rate from its line count: 15699.6 lines/s NTSC, 15556 PAL */
        int lines = a26_lines_in_frame();
        if (lines < 200 || lines > 400) lines = 262;
        uint32_t fps_milli = (uint32_t)((pal_timing() ? 15556000.0 : 15699600.0) / lines);
        if (fps_milli > 59000 && fps_milli < 61000) fps_milli = 60000;   /* lock NTSC to the display */
        acc += fps_milli;
        int ran = 0;
        while (acc >= 60000) { a26_run_frame(); pal_update(); acc -= 60000; ran = 1; if (acc > 120000) acc = 0; }
        audio_flush();
        (void)ran;
        present();
        settings_save();
    }
    settings_save();
    port_stream_close(&output);
    return 0;
}
