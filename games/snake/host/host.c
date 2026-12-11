/*
 * host.c - run Snake on a PC for screenshots and quick tests: the pin_*
 * calls the game uses, a software gfx backend (the same quads pgl would
 * draw, rasterised on the CPU) and a virtual 60 Hz clock.
 *
 *   snakehost <outdir> <frames> [cap=F,F,...] [key=F:HID,...] [seed=N]
 *
 * Frames listed in cap= are written as <outdir>/frame_<F>.ppm. key=F:HID
 * presses (and next frame releases) a HID key at frame F. The save file
 * lives in <outdir>/snake.sav. Build: host/build_host.sh.
 *
 * SPDX-License-Identifier: MIT
 */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <pinstant/pin.h>
#include "../src/gfx.h"

static const char *outdir;
static int frame, nframes;
static int caps[64], ncaps;
static struct { int frame, key; } keys[256];
static int nkeys;
static uint8_t down[256], pressed[256];

void (*pin_input_event_hook)(const struct pin_event *ev);
static const struct pin_abi abi;      /* no audio */
const struct pin_abi *pin_abi(void) { return &abi; }
uint64_t pin_time_us(void) { return 1000000ull + (uint64_t)frame * 16667ull; }
int pin_quit_requested(void) { return frame >= nframes; }
int pin_key_pressed(int k) { return pressed[k & 255]; }
int pin_key_down(int k) { return down[k & 255]; }

void pin_log(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
}

void pin_input_update(void)
{
    memset(pressed, 0, sizeof pressed);
    for (int i = 0; i < nkeys; i++) {
        if (keys[i].frame == frame) { pressed[keys[i].key] = 1; down[keys[i].key] = 1; }
        if (keys[i].frame + 1 == frame) down[keys[i].key] = 0;
    }
}

static void save_path(char *buf, size_t n, const char *p) { snprintf(buf, n, "%s/%s", outdir, p); }

int pin_save_write(const char *path, const void *data, size_t len)
{
    char p[512];
    save_path(p, sizeof p, path);
    FILE *f = fopen(p, "wb");
    if (!f) return -1;
    fwrite(data, 1, len, f);
    fclose(f);
    return 0;
}

int64_t pin_save_read(const char *path, void *buf, size_t cap)
{
    char p[512];
    save_path(p, sizeof p, path);
    FILE *f = fopen(p, "rb");
    if (!f) return -1;
    int64_t n = (int64_t)fread(buf, 1, cap, f);
    fclose(f);
    return n;
}

/* ---------------------------------------------------------------- software gfx */
static uint8_t *tex;          /* alpha only: the colour channels are white */
static int tw, th;
static float *fb;             /* RGB float */
static int capturing;

void gfxb_init(const uint8_t *rgba, int w, int h)
{
    tw = w; th = h;
    tex = malloc((size_t)w * h);
    for (int i = 0; i < w * h; i++) tex[i] = rgba[i * 4 + 3];
    fb = malloc(sizeof(float) * 3 * SCREEN_W * SCREEN_H);
}

static int want_capture(int f)
{
    for (int i = 0; i < ncaps; i++) if (caps[i] == f) return 1;
    return 0;
}

void gfxb_begin(rgba_t c)
{
    capturing = want_capture(frame);
    if (!capturing) return;
    for (int i = 0; i < SCREEN_W * SCREEN_H; i++) {
        fb[i * 3 + 0] = ((c >> 16) & 255) / 255.0f;
        fb[i * 3 + 1] = ((c >> 8) & 255) / 255.0f;
        fb[i * 3 + 2] = (c & 255) / 255.0f;
    }
}

static float sample(float u, float v)   /* GL_LINEAR, clamped */
{
    float x = u * tw - 0.5f, y = v * th - 0.5f;
    int x0 = (int)floorf(x), y0 = (int)floorf(y);
    float fx = x - x0, fy = y - y0;
    int x1 = x0 + 1, y1 = y0 + 1;
    x0 = x0 < 0 ? 0 : x0 >= tw ? tw - 1 : x0; x1 = x1 < 0 ? 0 : x1 >= tw ? tw - 1 : x1;
    y0 = y0 < 0 ? 0 : y0 >= th ? th - 1 : y0; y1 = y1 < 0 ? 0 : y1 >= th ? th - 1 : y1;
    float a = tex[y0 * tw + x0] * (1 - fx) + tex[y0 * tw + x1] * fx;
    float b = tex[y1 * tw + x0] * (1 - fx) + tex[y1 * tw + x1] * fx;
    return (a * (1 - fy) + b * fy) / 255.0f;
}

void gfxb_quad(float x0, float y0, float x1, float y1, float u0, float v0, float u1, float v1,
               rgba_t top, rgba_t bottom)
{
    if (!capturing) return;
    int ix0 = (int)ceilf(x0 - 0.5f), ix1 = (int)ceilf(x1 - 0.5f);
    int iy0 = (int)ceilf(y0 - 0.5f), iy1 = (int)ceilf(y1 - 0.5f);
    if (ix0 < 0) ix0 = 0;
    if (iy0 < 0) iy0 = 0;
    if (ix1 > SCREEN_W) ix1 = SCREEN_W;
    if (iy1 > SCREEN_H) iy1 = SCREEN_H;
    for (int y = iy0; y < iy1; y++) {
        float ty = (y + 0.5f - y0) / (y1 - y0);
        float v = v0 + (v1 - v0) * ty;
        float ca[4];
        for (int k = 0; k < 4; k++) {
            int s = k == 3 ? 24 : 16 - k * 8;
            float a = ((top >> s) & 255) / 255.0f, b = ((bottom >> s) & 255) / 255.0f;
            ca[k] = a + (b - a) * ty;
        }
        float *p = fb + ((size_t)y * SCREEN_W + ix0) * 3;
        for (int x = ix0; x < ix1; x++, p += 3) {
            float u = u0 + (u1 - u0) * ((x + 0.5f - x0) / (x1 - x0));
            float a = ca[3] * sample(u, v);
            p[0] += (ca[0] - p[0]) * a;
            p[1] += (ca[1] - p[1]) * a;
            p[2] += (ca[2] - p[2]) * a;
        }
    }
}

void gfxb_end(void)
{
    if (capturing) {
        char p[512];
        snprintf(p, sizeof p, "%s/frame_%05d.ppm", outdir, frame);
        FILE *f = fopen(p, "wb");
        fprintf(f, "P6 %d %d 255\n", SCREEN_W, SCREEN_H);
        uint8_t *row = malloc(SCREEN_W * 3);
        for (int y = 0; y < SCREEN_H; y++) {
            for (int i = 0; i < SCREEN_W * 3; i++) {
                float c = fb[(size_t)y * SCREEN_W * 3 + i];
                row[i] = (uint8_t)(c <= 0 ? 0 : c >= 1 ? 255 : c * 255 + 0.5f);
            }
            fwrite(row, 1, SCREEN_W * 3, f);
        }
        free(row);
        fclose(f);
        fprintf(stderr, "captured frame %d\n", frame);
    }
    frame++;
}

void gfxb_shutdown(void) {}

int pin_main(int argc, char **argv);

int main(int argc, char **argv)
{
    if (argc < 3) { fprintf(stderr, "usage: snakehost outdir frames [cap=..] [key=..]\n"); return 2; }
    outdir = argv[1];
    nframes = atoi(argv[2]);
    for (int i = 3; i < argc; i++) {
        char *s = argv[i];
        if (!strncmp(s, "cap=", 4)) {
            for (char *t = strtok(s + 4, ","); t && ncaps < 64; t = strtok(NULL, ",")) caps[ncaps++] = atoi(t);
        } else if (!strncmp(s, "key=", 4)) {
            for (char *t = strtok(s + 4, ","); t && nkeys < 256; t = strtok(NULL, ",")) {
                keys[nkeys].frame = atoi(t);
                char *c = strchr(t, ':');
                keys[nkeys].key = c ? (int)strtol(c + 1, NULL, 0) : 0;
                nkeys++;
            }
        }
    }
    return pin_main(0, NULL);
}
