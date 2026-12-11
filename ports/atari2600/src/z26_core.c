/*
 * z26_core.c - the z26 Atari 2600 emulation core (z26/, John Saeger and
 * contributors, GPL-2.0) built as one translation unit without its SDL
 * front end, GUI, command line or sound output. The Pinstant front end
 * (a26_main.c) drives it through the small API in a26.h.
 *
 * z26 is a "unity build": its .c files include each other and share globals.
 * This file includes the emulation files in z26's original order and
 * supplies the few service functions the core expects from its front end
 * (status messages, sound queue, mouse, Kid Vid, ...). The upstream files in
 * z26/ are unmodified copies of z26 4.07 (see z26/UPSTREAM).
 *
 * Copyright (C) 2026 The Pinstant authors. Part of the GPL-2.0 Atari 2600
 * engine (ports/atari2600). z26 is Copyright 1997-2019 by John Saeger and
 * contributors.
 *
 * This program is free software; you can redistribute it and/or modify it
 * under the terms of the GNU General Public License version 2 as published
 * by the Free Software Foundation.
 */
#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <time.h>
#include <math.h>
#include <stdint.h>

#include "sdl_keys.h"   /* SDLK_* names used by controls.c, mapped to HID usages */
#include "a26.h"

typedef unsigned long long int  dq;
typedef unsigned int            dd;
typedef unsigned short int      dw;
typedef unsigned char           db;

/* ---- front-end services the core calls ---- */
void QueueSoundBytes(void);
void position_game(void);
void srv_print(char *msg);
void set_status(char *status);
static void SDL_Delay(int ms) { (void)ms; }

int srv_micky_x, srv_micky_y, srv_mouse_button;   /* no mouse */
char z26cli[16], z26gui[16], z26home[16], z26log[16], z26wav[16];   /* cli.c: unused files */
FILE *zlog;
void draw_trace_column_headers(void);
void Init_SoundQ(void);
static int a26_status_frames;
static char a26_status[64];

void set_status(char *status)
{
    snprintf(a26_status, sizeof a26_status, "%s", status);
    a26_status_frames = 90;
}
void srv_print(char *m) { a26_log("z26: %s", m); }
static void srv_Events(void) { }
static void srv_SetVideoMode(void) { GeneratePalette_hook(); }
static void srv_reset_timing(void) { }
static void gui(void) { }
static void SDL_Quit(void) { }
static void srv_CopyScreen(void) { }
static void srv_get_mouse_movement(void) { }
static void ClearScreenBuffers(void) { }
static void srv_SetPalette(void);

#define dirent dirent_unused_
#include "../z26/globals.c"
#include "../z26/palette.c"
#include "../z26/vcs_slot.c"
#include "../z26/ct.c"
#include "../z26/carts.c"
#include "../z26/cli.c"
#include "../z26/kidvid.c"
#include "../z26/controls.c"
#include "../z26/position.c"

/* 2600core.c's include list, minus c_soundq.c (sound goes to a26_audio) */
void SetStarpath(void);
void SetPitfallII(void);
#include "../z26/z_tiatab.c"
#include "../z26/z_tiavars.c"
#include "../z26/c_trace.c"
#include "../z26/c_riot.c"
#include "../z26/z_defs.c"
#include "../z26/c_tiasnd.c"
#include "../z26/z_tiawrite.c"
#include "../z26/z_tialine.c"
#include "../z26/c_cpuhand.c"
#include "../z26/c_banks.c"
#include "../z26/c_pitfall2.c"
#include "../z26/c_starpath.c"
#include "../z26/c_cpujam.c"
#include "../z26/c_cpu.c"
#include "../z26/c_init.c"

/* ---- sound: two TIA samples per scan line (31.4 kHz NTSC) ---- */
void Init_SoundQ(void) { }
void QueueSoundBytes(void)
{
    uint8_t s0 = TIA_Sound_Byte();
    uint8_t s1 = TIA_Sound_Byte();
    a26_audio_push(s0, s1);
}

/* ---- from 2600core.c (z26 4.07), unchanged apart from names ---- */
static void BlankBufferEnd(void)
{
    db *PTR = (db *)DisplayPointer;
    if (LinesInFrame > 100)
        while (PTR < ScreenBuffer + MaxLines * tiawidth) *PTR++ = 0;
}

#define BAILOUT_LINE 400
static void ScanFrame(void)
{
    DisplayPointer = ScreenBuffer;
    do {
        nTIALineTo();
        ScanLine++;
        RClock -= CYCLESPERSCANLINE;
        if (!(VBlank & 0x80))
            if (ChargeCounter < 0x80000000) ChargeCounter++;
        if (ScanLine >= BAILOUT_LINE) {
            PrevLinesInFrame = LinesInFrame;
            LinesInFrame = ScanLine - 1;
            Frame++;
            ScanLine = 1;
        }
        if (VSyncCount > 500) { ++Frame; VSyncCount = 0; }
        if (ExitEmulator) break;
    } while (Frame == PrevFrame);
    BlankBufferEnd();
    PrevFrame = Frame;
}

/* ---- the a26.h API ---- */
static void srv_SetPalette(void) { GeneratePalette(); }

static uint8_t key_state[KEYTABLESIZE];

void GeneratePalette_hook(void)
{
    GeneratePalette();
    position_game();
}

int a26_load(const void *rom, size_t len, const char *name)
{
    if (len == 0 || len > sizeof CartRom) return -1;
    def_LoadDefaults();
    snprintf(FileName, sizeof FileName, "%s", name ? name : "game.a26");
    memset(CartRom, 0, sizeof CartRom);
    memcpy(CartRom, rom, len);
    CartSize = (int)len;
    crc = 0;
    for (size_t i = 0; i < len; i++) ucrc(((const uint8_t *)rom)[i]);
    /* cli_LoadROM's post-processing, without re-reading the file */
    if (CartSize == 2048)
        for (int i = 0; i < 2048; i++) CartRom[2048 + i] = CartRom[i];
    if (CartSize == 6144 || CartSize % 8448 == 0) {
        return -2;   /* Starpath Supercharger tapes: not supported by this engine yet */
    }
    if (Lookup(BLACKLIST)) return -3;

    ScreenBuffer = RealScreenBuffer1;
    ScreenBufferPrev = RealScreenBuffer2;
    MaxLines = 256;
    tiawidth = 160 * 2;
    memset(RealScreenBuffer1, 0, sizeof RealScreenBuffer1);
    memset(RealScreenBuffer2, 0, sizeof RealScreenBuffer2);
    quiet = 0;
    JoystickEnabled = 0;
    MouseEnabled = 0;
    KeyboardEnabled = 1;
    ROMLoaded = 1;
    a26_reset();
    return 0;
}

void a26_reset(void)
{
    ResetEmulator = 0;
    InitData();
    RecognizeCart();
    SetupBanks();
    Reset();
    srv_SetVideoMode();
    memcpy(KeyTable, key_state, sizeof KeyTable);
    Controls();
}

void a26_set_key(int code, int down)
{
    if (code >= 0 && code < KEYTABLESIZE) key_state[code] = down ? 0x80 : 0;
}

void a26_set_axis(int pad, int axis, int value)
{
    if (pad >= 0 && pad < 16 && axis >= 0 && axis < 6) JoystickAxis[pad][axis] = value;
}
void a26_set_button(int pad, int button, int down)
{
    if (pad >= 0 && pad < 16 && button >= 0 && button < 32) JoystickButton[pad][button] = down ? 0x80 : 0;
}
void a26_use_pads(int on) { JoystickEnabled = on; }

void a26_set_switches(int color, int p0_hard, int p1_hard)
{
    IOPortB = (db)((IOPortB & ~0xc8) | (color ? 0x08 : 0) | (p0_hard ? 0x40 : 0) | (p1_hard ? 0x80 : 0));
}

void a26_run_frame(void)
{
    if (ResetEmulator) a26_reset();
    ScanFrame();
    memcpy(KeyTable, key_state, sizeof KeyTable);
    Controls();
    if (a26_status_frames > 0) a26_status_frames--;
}

const uint8_t *a26_frame(int *width, int *lines, int *first_line)
{
    *width = tiawidth;
    *lines = (int)MaxLines;
    *first_line = (int)CFirst;
    return ScreenBuffer;
}

int a26_lines_in_frame(void) { return (int)LinesInFrame; }
int a26_is_pal(void) { return PaletteNumber == 1 || PaletteNumber == 2; }
const uint8_t *a26_palette(void) { return PCXPalette; }
uint32_t a26_crc(void) { return crc; }
int a26_left_controller(void) { return LeftController; }
int a26_right_controller(void) { return RightController; }
const char *a26_status_text(void) { return a26_status_frames > 0 ? a26_status : NULL; }

#include "z26_state.inc"
