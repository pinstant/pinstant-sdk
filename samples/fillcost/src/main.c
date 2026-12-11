// fillcost - Pinstant SDK measuring tool: what does a pixel cost on the V3D GPU?
//
// pgl's cost estimates for interface effects come from two models that
// disagree by a factor of five. This program measures instead. For pgl's
// fixed texture shader and each pgl effect program it draws a growing area
// (1/8 of the screen, 1/4, ... up to 8 screens of overdraw), reads the GPU
// time of each frame from pgl (submit to job done), and fits milliseconds
// per megapixel. Then it measures what an extra off-screen job costs, and one
// frame shaped like the dashboard with effects on.
//
// Results go to the log as lines starting "FILLCOST" (pinctl logs) and stay on
// screen as bars until Esc. A sweep stops growing when a frame passes 33 ms,
// so no job comes near the GPU's 2 second limit.
//
//   Enter  run again        Esc  exit
//
// SPDX-License-Identifier: MIT
#include <pinstant/pin.h>
#include <GL/gl.h>
#include <pgl/pgl.h>
#include <pgl/pgl_fx.h>
#include <stdio.h>
#include <string.h>

#define W 1920
#define H 1080
#define SETTLE 20           // frames ignored after a change
#define SAMPLE 60           // frames averaged
#define STOP_MS 33.0f

enum { C_COLOR, C_TEX, C_TEX_BLEND, C_GLASS, C_BLUR_DOWN, C_BLUR_UP, C_PORTAL, C_COUNT };
static const char *const cname[C_COUNT] = { "color", "tex", "tex_blend", "glass", "blur_down", "blur_up", "portal" };
static const int cinstr[C_COUNT] = { 0, 17, 17, 25, 57, 96, 115 };      // QPU instructions (0 = not counted here)
static const float area[] = { 0.125f, 0.25f, 0.5f, 1, 2, 4, 8 };        // screens
#define NAREA ((int)(sizeof area / sizeof area[0]))

static GLuint tex_art, tex_noise, tex_mask;
static float result_ms[C_COUNT][NAREA];      // average GPU ms, < 0 = not run
static float slope[C_COUNT], base_ms;        // ms per megapixel; empty frame
static float job_ms, dash_ms[3];

static float gpu_ms_now(void)                // "gpu 12.3ms ..." from pgl's stats line
{
    int a = 0, b = 0;
    if (sscanf(pgl_hud, "gpu %d.%dms", &a, &b) != 2) return 0;
    return (float)a + (float)b * 0.1f;
}

static GLuint make_tex(int n, int kind)
{
    static uint8_t px[256 * 256 * 4];
    if (kind == 1) pgl_fx_noise_rgba(px, n);
    else for (int y = 0; y < n; y++)
        for (int x = 0; x < n; x++) {
            uint8_t *p = &px[(y * n + x) * 4];
            p[0] = (uint8_t)(x * 255 / n); p[1] = (uint8_t)(y * 255 / n); p[2] = (uint8_t)(((x ^ y) & 16) ? 200 : 60);
            p[3] = kind == 2 ? 255 : 160;
        }
    GLuint t;
    glGenTextures(1, &t);
    glBindTexture(GL_TEXTURE_2D, t);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, n, n, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
    return t;
}

static void begin2d(void)
{
    glViewport(0, 0, W, H);
    glClearColor(0.04f, 0.04f, 0.06f, 1);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glDisable(GL_DEPTH_TEST); glDisable(GL_CULL_FACE); glDisable(GL_ALPHA_TEST);
    glMatrixMode(GL_PROJECTION); glLoadIdentity(); glOrtho(0, W, H, 0, -1, 1);
    glMatrixMode(GL_MODELVIEW); glLoadIdentity();
}

// One rectangle of the case's shader. uv/col carry what each program expects.
static void rect(int c, float x, float y, float w, float h)
{
    float u0 = 0, v0 = 0, u1 = 1, v1 = 1;
    float col[4] = { 1, 1, 1, 1 };
    if (c == C_TEX_BLEND) col[3] = 0.1f;
    if (c == C_GLASS) { col[2] = 0.08f; col[3] = 0.0f; }             // v_col = (backdrop u, v, opacity, light)
    if (c == C_PORTAL) { u1 = 1; v0 = -4; v1 = 90; col[0] = 0; col[1] = 0.15f; col[2] = 1; col[3] = 1; }
    glBegin(GL_QUADS);
    if (c == C_GLASS) glColor4f(x / W, y / H, col[2], col[3]); else glColor4f(col[0], col[1], col[2], col[3]);
    glTexCoord2f(u0, v0); glVertex2f(x, y);
    if (c == C_GLASS) glColor4f((x + w) / W, y / H, col[2], col[3]);
    glTexCoord2f(u1, v0); glVertex2f(x + w, y);
    if (c == C_GLASS) glColor4f((x + w) / W, (y + h) / H, col[2], col[3]);
    glTexCoord2f(u1, v1); glVertex2f(x + w, y + h);
    if (c == C_GLASS) glColor4f(x / W, (y + h) / H, col[2], col[3]);
    glTexCoord2f(u0, v1); glVertex2f(x, y + h);
    glEnd();
}

static int case_begin(int c)                 // 0 = this case cannot run here
{
    static const float gp[4] = { 0.02f, 0.02f, 0.03f, 0.9f }, bp[2] = { 1.0f / 256, 1.0f / 256 };
    static float pp[32];
    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, tex_art);
    glDisable(GL_BLEND);
    switch (c) {
    case C_COLOR: glDisable(GL_TEXTURE_2D); return 1;
    case C_TEX: return 1;
    case C_TEX_BLEND: glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA); return 1;
    case C_GLASS:
        glEnable(GL_BLEND); glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
        glBindTexture(GL_TEXTURE_2D, tex_mask);
        if (!pgl_fx_begin(PGL_FX_GLASS, gp, 4)) return 0;
        pgl_fx_tex2(tex_art);
        return 1;
    case C_BLUR_DOWN: return pgl_fx_begin(PGL_FX_BLUR_DOWN, bp, 2);
    case C_BLUR_UP: return pgl_fx_begin(PGL_FX_BLUR_UP, bp, 2);
    case C_PORTAL: {
        struct pgl_fx_portal p;
        pgl_fx_portal_defaults(&p);
        p.time = (float)(pin_time_us() % 600000000ull) * 1e-6f;
        p.perimeter = 2.0f * W;
        pgl_fx_portal_pack(&p, pp);
        glEnable(GL_BLEND); glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
        glBindTexture(GL_TEXTURE_2D, tex_noise);
        return pgl_fx_begin(PGL_FX_PORTAL, pp, 32);
    }
    }
    return 0;
}

// `screens` of overdraw with case c: whole screens first, then a strip.
static int draw_area(int c, float screens)
{
    if (!case_begin(c)) return 0;
    while (screens >= 1.0f) { rect(c, 0, 0, W, H); screens -= 1.0f; }
    if (screens > 0) rect(c, 0, 0, W, H * screens);
    pgl_fx_end();
    return 1;
}

// Run `frames` frames of draw(arg); average GPU ms of the last SAMPLE.
static int quit;
static float measure(void (*draw)(int, float), int a, float b)
{
    float sum = 0;
    for (int f = 0; f < SETTLE + SAMPLE && !quit; f++) {
        pin_input_update();
        if (pin_quit_requested() || pin_key_pressed(PIN_KEY_ESCAPE)) quit = 1;
        begin2d();
        draw(a, b);
        pgl_swap();                          // pgl_hud now holds the previous frame's GPU time
        if (f >= SETTLE) sum += gpu_ms_now();
    }
    return sum / SAMPLE;
}
static int case_ok;
static void d_area(int c, float screens) { case_ok = draw_area(c, screens); }
static void d_empty(int c, float s) { (void)c; (void)s; }
// k extra off-screen jobs: backdrops of a 32 x 32 pixel corner are 4 jobs each
static void d_jobs(int k, float s)
{
    (void)s;
    for (int i = 0; i < k; i++) pgl_fx_backdrop(i, 0, 0, 32, 32, 0);
}
// A frame shaped like the dashboard: background, artwork with overdraw 2,
// then (level 1) a frosted bar and buttons over a full backdrop and a ring
// in a half-size layer, or (level 2) the same without the layer.
static void d_dash(int level, float s)
{
    (void)s;
    draw_area(C_TEX, 1);
    draw_area(C_TEX_BLEND, 1);
    if (!level) return;
    unsigned bd = pgl_fx_backdrop(0, 0, 0, W, H, 0);
    static const float gp[4] = { 0.05f, 0.04f, 0.06f, 0.75f };
    glEnable(GL_BLEND); glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    glEnable(GL_TEXTURE_2D); glBindTexture(GL_TEXTURE_2D, tex_mask);
    if (bd && pgl_fx_begin(PGL_FX_GLASS, gp, 4)) {
        pgl_fx_tex2(bd);
        rect(C_GLASS, 500, 20, 920, 68);                      // tab bar
        rect(C_GLASS, 1640, 26, 232, 56);                     // status
        for (int i = 0; i < 3; i++) rect(C_GLASS, 76.0f + 180 * i, 200, 160, 56);   // buttons
        for (int i = 0; i < 11; i++) rect(C_GLASS, 48.0f + 90 * i, 300, 80, 32);    // chips
        pgl_fx_end();
    }
    struct pgl_fx_portal p;
    pgl_fx_portal_defaults(&p);
    p.time = (float)(pin_time_us() % 600000000ull) * 1e-6f;
    int lay = level == 1 && pgl_fx_layer_begin(0, 0, 500, 640, 480, 0);
    glBindTexture(GL_TEXTURE_2D, tex_noise);
    pgl_fx_portal_ring(&p, 128, 628, 384, 216, 16, 96, 1, 0, 0, 0);
    if (lay) {
        unsigned lt = pgl_fx_layer_end();
        glBindTexture(GL_TEXTURE_2D, lt);
        glColor4f(1, 1, 1, 1);
        glBegin(GL_QUADS);
        glTexCoord2f(0, 0); glVertex2f(0, 500); glTexCoord2f(1, 0); glVertex2f(640, 500);
        glTexCoord2f(1, 1); glVertex2f(640, 980); glTexCoord2f(0, 1); glVertex2f(0, 980);
        glEnd();
    }
}

static void run_all(void)
{
    memset(result_ms, 0, sizeof result_ms);
    pin_log("FILLCOST start: %dx%d, pgl_fx api %d status %d", W, H, pgl_fx_version(), pgl_fx_status());
    base_ms = measure(d_empty, 0, 0);
    pin_log("FILLCOST empty frame gpu_ms=%.2f", base_ms);
    for (int c = 0; c < C_COUNT && !quit; c++) {
        float sx = 0, sy = 0, sxx = 0, sxy = 0;
        int n = 0;
        for (int i = 0; i < NAREA && !quit; i++) {
            float ms = measure(d_area, c, area[i]);
            if (!case_ok) { result_ms[c][i] = -1; break; }
            result_ms[c][i] = ms;
            float mp = area[i] * (W * H / 1e6f);
            pin_log("FILLCOST shader=%s instr=%d megapixels=%.3f gpu_ms=%.2f", cname[c], cinstr[c], mp, ms);
            sx += mp; sy += ms; sxx += mp * mp; sxy += mp * ms; n++;
            if (ms > STOP_MS) break;         // the next step would double it
        }
        slope[c] = n >= 2 ? (n * sxy - sx * sy) / (n * sxx - sx * sx) : 0;
        if (n >= 2)
            pin_log("FILLCOST fit shader=%s ms_per_megapixel=%.3f megapixels_per_second=%.1f%s", cname[c], slope[c],
                    slope[c] > 0 ? 1000.0f / slope[c] : 0,
                    cinstr[c] && slope[c] > 0 ? "" : "");
        else pin_log("FILLCOST fit shader=%s not available (pgl_fx status %d)", cname[c], pgl_fx_status());
    }
    if (!quit) {
        float j1 = measure(d_jobs, 1, 0), j4 = measure(d_jobs, 4, 0);
        job_ms = (j4 - j1) / 12.0f;          // 4 jobs per backdrop
        pin_log("FILLCOST jobs 4=%.2fms 16=%.2fms per_extra_job_ms=%.3f", j1, j4, job_ms);
        for (int l = 0; l < 3 && !quit; l++) {
            dash_ms[l] = measure(d_dash, l, 0);
            pin_log("FILLCOST dashboard_shape %s gpu_ms=%.2f", l == 0 ? "plain" : l == 1 ? "glass+ring_half_res" : "glass+ring_full_res", dash_ms[l]);
        }
    }
    pin_log("FILLCOST done: pgl_fx status %d (0 ok, 3 fault, 4 no memory)", pgl_fx_status());
}

static void bar(float x, float y, float w, float h, float r, float g, float b)
{
    glDisable(GL_TEXTURE_2D); glDisable(GL_BLEND);
    glColor4f(r, g, b, 1);
    glBegin(GL_QUADS); glVertex2f(x, y); glVertex2f(x + w, y); glVertex2f(x + w, y + h); glVertex2f(x, y + h); glEnd();
}

int pin_main(int argc, char **argv)
{
    (void)argc; (void)argv;
    pgl_init(W, H);
    tex_art = make_tex(256, 2); tex_noise = make_tex(256, 1); tex_mask = make_tex(64, 2);
    run_all();
    // Results screen: one bar per shader, length = ms per megapixel (100 px per ms);
    // the grey tick is one 60 Hz frame's worth for a full 1080p screen (16.7 / 2.07 ms).
    while (!quit) {
        pin_input_update();
        if (pin_quit_requested() || pin_key_pressed(PIN_KEY_ESCAPE)) break;
        if (pin_key_pressed(PIN_KEY_ENTER)) { run_all(); continue; }
        begin2d();
        for (int c = 0; c < C_COUNT; c++)
            bar(60, 80.0f + 70 * c, slope[c] * 100.0f + 2, 44, 0.3f + 0.1f * c, 0.8f - 0.1f * c, 0.5f);
        bar(60 + (16.7f / 2.0736f) * 100.0f, 60, 3, 70.0f * C_COUNT + 20, 0.6f, 0.6f, 0.6f);
        for (int l = 0; l < 3; l++) bar(60, 640.0f + 70 * l, dash_ms[l] * 100.0f + 2, 44, 0.8f, 0.5f, 0.2f + 0.3f * l);
        bar(60 + 16.7f * 100.0f, 620, 3, 230, 0.9f, 0.2f, 0.2f);
        pgl_swap();
    }
    pgl_shutdown();
    return 0;
}
