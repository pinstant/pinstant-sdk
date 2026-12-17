/*
 * i_video.c - Crispy Doom's video interface (i_video.h) on Pinstant.
 *
 * Crispy draws a paletted SCREENWIDTH x SCREENHEIGHT picture (320x200, 640x400
 * hi-res, or wider for widescreen). Each frame is expanded through the palette
 * into a buffer of exactly that size and handed to the display as a plane
 * with a destination rectangle: the Pi's display scaler (HVS) does all the
 * scaling, sharp (nearest) or smooth (polyphase), with no CPU upscaling.
 * Presents wait for vblank, so with Crispy's uncapped, interpolated frame
 * rate the game shows a new frame every 60 Hz refresh.
 *
 * Replaces Crispy Doom's SDL i_video.c (GPL-2.0-or-later, (C) 1993-1996 id
 * Software, (C) 2005-2014 Simon Howard, Fabian Greffrath and contributors);
 * the gamma and palette code below is theirs. Copyright (C) 2026 The Pinstant
 * authors. Part of the GPL-2.0 Doom engine port (ports/doom).
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 */

#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pinstant/pin.h>

#include "crispy.h"
#include "doomtype.h"
#include "deh_str.h"
#include "i_system.h"
#include "i_timer.h"
#include "i_video.h"
#include "net_client.h"
#include "m_config.h"
#include "m_misc.h"
#include "tables.h"
#include "v_diskicon.h"
#include "v_video.h"
#include "w_wad.h"
#include "z_zone.h"

/* i_pin.c */
void I_PinGetEvents(void);
void I_PinStartDisplay(void);
void I_PinVideoSettings(int *shape, int *smooth);   /* PIN_SHAPE_*, 0/1 */
void I_PinPump(void);
#define PIN_SHAPE_4X3     0
#define PIN_SHAPE_SQUARE  1
#define PIN_SHAPE_STRETCH 2

int SCREENWIDTH, SCREENHEIGHT, SCREENHEIGHT_4_3;
int NONWIDEWIDTH;
int WIDESCREENDELTA;

int usemouse = 1;
int png_screenshots = 0;
char *video_driver = "";
char *window_position = "center";
int fullscreen = true;
int aspect_ratio_correct = 1;
int smooth_pixel_scaling = 0;
int integer_scaling = false;
int vga_porch_flash = false;
int force_software_renderer = false;
int screen_width, screen_height;
pixel_t *I_VideoBuffer = NULL;
boolean screensaver_mode = false;
boolean screenvisible = true;
int usegamma = 0;
unsigned int joywait = 0;
fixed_t fractionaltic;
byte gamma2table[18][256];

/* unused desktop options, kept so the config file round-trips */
static int video_display, startup_delay = 1000, fullscreen_width, fullscreen_height;
static int max_scaling_buffer_pixels = 16000000, window_width = 800, window_height = 600, grabmouse = 1;

static boolean initialized;
static boolean display_fps_dots;
static uint32_t pal[256];
static struct { uint8_t r, g, b; } palrgb[256];

static int scr_w = 1920, scr_h = 1080;
static struct pin_bo bo[2];
static int cur;

static const float gammalevels[9] =
{
    // Darker
    0.50f, 0.55f, 0.60f, 0.65f, 0.70f, 0.75f, 0.80f, 0.85f, 0.90f,
};

void I_SetGammaTable(void)
{
    int i, j, k;

    for (i = 0; i < 9; ++i)
        for (j = 0; j < 256; ++j)
            gamma2table[i][j] = (byte)(pow(j / 255.0, 1.0 / gammalevels[i]) * 255.0 + 0.5);

    // [crispy] 5 original gamma levels
    for (i = 9, k = 0; i < 18 && k < 5; i += 2, k++)
        memcpy(gamma2table[i], gammatable[k], 256);

    // [crispy] 4 intermediate gamma levels
    for (i = 10, k = 0; i < 18 && k < 4; i += 2, k++)
        for (j = 0; j < 256; j++)
            gamma2table[i][j] = (gammatable[k][j] + gammatable[k + 1][j]) / 2;
}

void I_SetPalette(byte *doompalette)
{
    for (int i = 0; i < 256; ++i) {
        // the PC VGA controller only had 6 bits per channel
        palrgb[i].r = gamma2table[crispy->gamma][*doompalette++] & ~3;
        palrgb[i].g = gamma2table[crispy->gamma][*doompalette++] & ~3;
        palrgb[i].b = gamma2table[crispy->gamma][*doompalette++] & ~3;
        pal[i] = 0xFF000000u | (uint32_t)palrgb[i].r << 16 | (uint32_t)palrgb[i].g << 8 | palrgb[i].b;
    }
}

int I_GetPaletteIndex(int r, int g, int b)
{
    int best = 0, best_diff = INT_MAX;
    for (int i = 0; i < 256; ++i) {
        int diff = (r - palrgb[i].r) * (r - palrgb[i].r) + (g - palrgb[i].g) * (g - palrgb[i].g)
                 + (b - palrgb[i].b) * (b - palrgb[i].b);
        if (diff < best_diff) { best = i; best_diff = diff; }
        if (diff == 0) break;
    }
    return best;
}

void I_GetScreenDimensions(void)
{
    int w = 16, h = 9, ah;

    SCREENWIDTH = ORIGWIDTH << crispy->hires;
    SCREENHEIGHT = ORIGHEIGHT << crispy->hires;
    NONWIDEWIDTH = SCREENWIDTH;
    ah = (aspect_ratio_correct == 1) ? (6 * SCREENHEIGHT / 5) : SCREENHEIGHT;

    if (scr_w * ah >= scr_h * SCREENWIDTH) { w = scr_w; h = scr_h; }   /* really widescreen? */

    if (crispy->widescreen && aspect_ratio_correct == 1) {
        switch (crispy->widescreen) {
        case RATIO_16_10: w = 16; h = 10; break;
        case RATIO_16_9:  w = 16; h = 9;  break;
        case RATIO_21_9:  w = 21; h = 9;  break;
        default: break;   /* RATIO_MATCH_SCREEN: the display's own */
        }
        SCREENWIDTH = w * ah / h;
        SCREENWIDTH = (SCREENWIDTH + (crispy->hires ? 0 : 3)) & (int)~3;
        SCREENWIDTH = MIN(SCREENWIDTH, MAXWIDTH);
    }
    WIDESCREENDELTA = ((SCREENWIDTH - NONWIDEWIDTH) >> crispy->hires) / 2;
    SCREENHEIGHT_4_3 = (ORIGHEIGHT_4_3 << crispy->hires);
}

static void alloc_buffer(void)
{
    if (I_VideoBuffer) Z_Free(I_VideoBuffer);
    I_VideoBuffer = Z_Malloc(SCREENWIDTH * SCREENHEIGHT * sizeof(*I_VideoBuffer), PU_STATIC, NULL);
    memset(I_VideoBuffer, 0, SCREENWIDTH * SCREENHEIGHT * sizeof(*I_VideoBuffer));
    V_RestoreBuffer();
}

void I_InitGraphics(void)
{
    byte *doompal;

    pin_screen_size(&scr_w, &scr_h);
    if (scr_w <= 0 || scr_h <= 0) { scr_w = 1920; scr_h = 1080; }
    screen_width = scr_w; screen_height = scr_h;

    I_GetScreenDimensions();
    V_Init();
    for (int i = 0; i < 2; i++) {
        /* the largest picture Crispy can draw (MAXWIDTH x MAXHEIGHT), XRGB */
        int r = pin_abi()->gpu_bo_create((uint64_t)MAXWIDTH * MAXHEIGHT * 4, PIN_BO_SCANOUT | PIN_BO_CACHED, &bo[i]);
        if (r < 0) I_Error("doom: no scanout buffer (%d)", r);
    }
    alloc_buffer();

    doompal = W_CacheLumpName(DEH_String("PLAYPAL"), PU_CACHE);
    I_SetPalette(doompal);

    initialized = true;
    pin_log("doom: rendering %dx%d (hires %d, widescreen %d)", SCREENWIDTH, SCREENHEIGHT,
            crispy->hires, crispy->widescreen);
}

void I_ReInitGraphics(int reinit)
{
    if (reinit & REINIT_FRAMEBUFFERS) {
        I_GetScreenDimensions();
        V_Init();
        alloc_buffer();
        pin_log("doom: rendering %dx%d (hires %d, widescreen %d)", SCREENWIDTH, SCREENHEIGHT,
                crispy->hires, crispy->widescreen);
    }
}

void I_ShutdownGraphics(void) { initialized = false; }
void I_GraphicsCheckCommandLine(void) { }
void I_ToggleVsync(void) { }          /* presents always wait for vblank */
void I_CheckIsScreensaver(void) { }
void I_SetGrabMouseCallback(grabmouse_callback_t func) { (void)func; }
void I_DisplayFPSDots(boolean dots_on) { display_fps_dots = dots_on; }
void I_SetWindowTitle(const char *title) { pin_log("doom: %s", title); }
void I_InitWindowTitle(void) { }
void I_RegisterWindowIcon(const unsigned int *icon, int width, int height) { (void)icon; (void)width; (void)height; }
void I_InitWindowIcon(void) { }
void I_GetWindowPosition(int *x, int *y, int w, int h) { (void)w; (void)h; *x = *y = 0; }
void I_UpdateNoBlit(void) { }
void I_BeginRead(void) { }
void I_StartFrame(void) { }

void I_StartTic(void)
{
    if (!initialized) return;
    I_PinGetEvents();
}

void I_UpdateFracTic(void)
{
    fractionaltic = I_GetFracRealTime();
}

void I_StartDisplay(void)
{
    I_PinStartDisplay();
}

void I_ReadScreen(pixel_t *scr)
{
    memcpy(scr, I_VideoBuffer, SCREENWIDTH * SCREENHEIGHT * sizeof(*scr));
}

void I_RenderReadPixels(byte **data, int *w, int *h, int *p)
{
    *data = NULL; *w = *h = *p = 0;
}

/* The picture's rectangle on the screen. Crispy's pixels are 1.2 times as
 * tall as wide (aspect_ratio_correct); "square" keeps them square. */
static void dest_rect(int shape, int *x, int *y, int *w, int *h)
{
    int pw = SCREENWIDTH, ph = SCREENHEIGHT;
    if (shape == PIN_SHAPE_STRETCH) { *x = *y = 0; *w = scr_w; *h = scr_h; return; }
    if (shape == PIN_SHAPE_4X3) ph = 6 * SCREENHEIGHT / 5;
    *h = scr_h;
    *w = (int)((int64_t)scr_h * pw / ph);
    if (*w > scr_w) { *w = scr_w; *h = (int)((int64_t)scr_w * ph / pw); }
    *x = (scr_w - *w) / 2;
    *y = (scr_h - *h) / 2;
}

void I_FinishUpdate(void)
{
    static int lasttic;
    int shape, smooth, x, y, w, h;

    if (!initialized) return;

    if (display_fps_dots) {
        int i = I_GetTime(), tics = i - lasttic;
        lasttic = i;
        if (tics > 20) tics = 20;
        for (i = 0; i < tics * 4; i += 4) I_VideoBuffer[(SCREENHEIGHT - 1) * SCREENWIDTH + i] = 0xff;
        for (; i < 20 * 4; i += 4) I_VideoBuffer[(SCREENHEIGHT - 1) * SCREENWIDTH + i] = 0x0;
    }

    {   // [crispy] [AM] real FPS counter
        static int lastmili, fpscount;
        int mili, now = (int)I_GetTimeMS();
        fpscount++;
        mili = now - lastmili;
        if (mili >= 1000) { crispy->fps = (fpscount * 1000) / mili; fpscount = 0; lastmili = now; }
    }

    V_DrawDiskIcon();

    struct pin_bo *b = &bo[cur];
    uint32_t *d = (uint32_t *)b->map;
    const pixel_t *s = I_VideoBuffer;
    int n = SCREENWIDTH * SCREENHEIGHT;
    for (int i = 0; i < n; i++) d[i] = pal[s[i]];
    pin_cache_clean(d, (size_t)n * 4);

    I_PinVideoSettings(&shape, &smooth);
    /* Duo can switch halves while running. Keep the same render buffers
     * and fit the view in the new rectangle with the hardware scaler. */
    if (net_client_connected) {
        pin_screen_size(&scr_w, &scr_h);
        /* Stretch is for a full TV. Applying it to the half-screen would
         * double or halve the aspect ratio each time layout changes. */
        if (shape == PIN_SHAPE_STRETCH) shape = PIN_SHAPE_4X3;
    }
    dest_rect(shape, &x, &y, &w, &h);
    struct pin_plane p;
    memset(&p, 0, sizeof p);
    p.bo_handle = b->handle;
    p.format = PIN_FMT_XRGB8888;
    p.pitch = (uint32_t)SCREENWIDTH * 4;
    p.src_w = (uint32_t)SCREENWIDTH;
    p.src_h = (uint32_t)SCREENHEIGHT;
    p.dst_x = x; p.dst_y = y;
    p.dst_w = (uint32_t)w; p.dst_h = (uint32_t)h;
    p.alpha = 255;
    p.filter = smooth ? PIN_FILTER_SMOOTH : PIN_FILTER_NEAREST;
    pin_abi()->display_commit(&p, 1, PIN_COMMIT_WAIT);
    cur ^= 1;
    I_PinPump();

    V_RestoreDiskBackground();
}

void I_BindVideoVariables(void)
{
    M_BindIntVariable("use_mouse",                 &usemouse);
    M_BindIntVariable("fullscreen",                &fullscreen);
    M_BindIntVariable("video_display",             &video_display);
    M_BindIntVariable("aspect_ratio_correct",      &aspect_ratio_correct);
    M_BindIntVariable("integer_scaling",           &integer_scaling);
    M_BindIntVariable("smooth_pixel_scaling",      &smooth_pixel_scaling);
    M_BindIntVariable("vga_porch_flash",           &vga_porch_flash);
    M_BindIntVariable("startup_delay",             &startup_delay);
    M_BindIntVariable("fullscreen_width",          &fullscreen_width);
    M_BindIntVariable("fullscreen_height",         &fullscreen_height);
    M_BindIntVariable("force_software_renderer",   &force_software_renderer);
    M_BindIntVariable("max_scaling_buffer_pixels", &max_scaling_buffer_pixels);
    M_BindIntVariable("window_width",              &window_width);
    M_BindIntVariable("window_height",             &window_height);
    M_BindIntVariable("grabmouse",                 &grabmouse);
    M_BindStringVariable("video_driver",           &video_driver);
    M_BindStringVariable("window_position",        &window_position);
    M_BindIntVariable("usegamma",                  &usegamma);
    M_BindIntVariable("png_screenshots",           &png_screenshots);
}
