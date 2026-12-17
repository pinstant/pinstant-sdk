/* dynres.c - dynamic resolution controller (pin_dynres.h, docs/dynamic-resolution.md).
 *
 * The size is an integer number of steps k (kmin..kmax). A step keeps the
 * aspect ratio exactly where it can: 1920x1080 with align 16 steps by 16x9,
 * so every size is a multiple of 16 wide and exactly 16:9.
 *
 * Down, fast: once at least 3 frames have run at the current size, two slow
 * frames among the last four drop the size. With work times the new size is
 * sized from the slow frame (time ~ pixels, aimed at 85 % of the budget), with
 * intervals by 15 % of the width; at least ~8 % either way.
 * Up, slowly: `hold` frames in a row with headroom (work time: the next step
 * is predicted to stay under 90 % of the budget; intervals: no missed frame),
 * then one small step (~4 %). A drop within 2 s of a climb goes back to the
 * size before the climb, keeps the size that failed out of reach for 20 s and
 * doubles `hold` (up to 8 s); 10 s without a drop halves `hold` again.
 *
 * Start (work times only): until a frame has fitted, a single slow frame
 * jumps straight to the size predicted from it, so content far too heavy for
 * the full size converges in a few frames instead of a few seconds.
 * Automatic floor (config.floor_pct): when frames at the lowest size still miss
 * floor_ms (30 fps) - one frame while converging, else two of the last four -
 * the lowest size moves down to the size predicted to meet it.
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 The Pinstant SDK authors
 */
#include <pinstant/pin_dynres.h>
#include <stddef.h>
#include <string.h>
void pin_dynres_end_frame_gpu(struct pin_dynres *d, float gpu_ms, float frame_ms)
{
    if (!d->on || !(gpu_ms >= 0)) return;
    const float t = d->c.target_ms;
    if (frame_ms > 0) d->frame_avg = d->frame_avg > 0 ? d->frame_avg * 0.9f + frame_ms * 0.1f : frame_ms;
    d->cpu_bound = frame_ms > t * 1.25f && gpu_ms < t * 0.5f;
    if (d->cpu_bound) {                                 /* smaller would not help: leave it */
        d->gpu_avg = d->gpu_avg > 0 ? d->gpu_avg * 0.9f + gpu_ms * 0.1f : gpu_ms;
        d->stable = 0;                                  /* and no climb counted from such frames */
        return;
    }
    pin_dynres_end_frame(d, gpu_ms, PIN_DYNRES_GPU_TIME);
}

#ifndef PIN_DYNRES_NO_OS
#include <pinstant/pin.h>
#include <pinstant/pin_engine.h>
#include <pinstant/pin_dynres_abi.h>
#endif

#define BASE_HOLD     60u     /* frames with headroom before a climb (1 s at 60 fps) */
#define MAX_HOLD      480u    /* after climbs that had to be undone (8 s) */
#define SETTLE        3u      /* frames at a new size before it is judged (the pipeline is 1-2 deep) */
#define OSC_WINDOW    120u    /* a drop this soon after a climb means the climb did not fit */
#define CALM_FRAMES   600u    /* 10 s without a drop: hold halves again */
#define CEILING_MS    20000.0f  /* a climb that did not fit is not tried again for 20 s (in frames at
                                   the target rate: 1200 at 60 fps, 600 at 30) */
#define GPU_DROP      0.87f   /* GPU time: drop over 87 % of the budget (14.5 ms of 16.7) ... */
#define GPU_AIM       0.78f   /* ... to the size predicted to take 78 % ... */
#define GPU_CLIMB     0.85f   /* ... and climb to a size predicted under 85 % (fixed + scaling model) */
#define GPU_TRY       0.80f   /* no model yet: a GPU under 80 % tries a climb */
/* At 30 fps and below (budget >= 25 ms) the same margins in ms are 2x larger than needed: a
 * frame has 4-5 ms of slack at 93 %, so drop over 93 %, aim at 86 %, climb under 90 %. */
#define SLOW(t)       ((t) >= 25.0f)
#define L_DROP(t)     (SLOW(t) ? 0.93f : GPU_DROP)
#define L_AIM(t)      (SLOW(t) ? 0.86f : GPU_AIM)
#define L_CLIMB(t)    (SLOW(t) ? 0.90f : GPU_CLIMB)
#define L_TRY(t)      (SLOW(t) ? 0.86f : GPU_TRY)
#define MODEL_FRAMES  12u     /* frames at a size before its average is trusted for the model */
#define STALL_RATIO   3.0f    /* a frame this many times this size's average is a stall ... */
#define STALL_FRAMES  30u     /* ... ignored unless it lasts this many frames (then it is the picture) */
#define REPORT_EVERY  30u     /* frames between reports to the OS while nothing changes (the overlay
                                 forgets a report after 3 s: 1 s at 30 fps leaves room for a hitch) */

static uint32_t gcd(uint32_t a, uint32_t b) { while (b) { uint32_t t = a % b; a = b; b = t; } return a; }

static uint32_t isqrt_ratio_k(uint32_t k, float ratio)
{
    /* floor(k * sqrt(ratio)) for 0 < ratio < 1, without libm */
    float x = ratio, r = 1;
    for (int i = 0; i < 12; i++) r = 0.5f * (r + x / r);
    float v = (float)k * r;
    return v <= 0 ? 0 : (uint32_t)v;
}

/* Cost model: ms = fix + per_pixel * pixels (pixels grow with k^2). A frame has a part that
 * does not shrink with the size (job setup, the probe, tile overheads); fitted from the
 * averages at two sizes. Predicting with all of it scaling overstates a climb from a small
 * size (and understates the drop needed from a big one). */
static float predict(const struct pin_dynres *d, float ms, uint32_t from, uint32_t to)
{
    float f = d->fix_ms < ms * 0.9f ? d->fix_ms : ms * 0.9f;
    if (f < 0) f = 0;
    return f + (ms - f) * ((float)to * to) / ((float)from * from);
}
static uint32_t k_for(const struct pin_dynres *d, float ms, float want)
{
    float f = d->fix_ms < ms * 0.9f ? d->fix_ms : ms * 0.9f;
    if (f < 0) f = 0;
    if (want <= f) return 0;
    return isqrt_ratio_k(d->k, (want - f) / (ms - f));
}
static void leaving(struct pin_dynres *d)      /* remember this size's cost before the size changes */
{
    if (d->avg_ms > 0 && d->since_change > MODEL_FRAMES) { d->prev_k = d->k; d->prev_ms = d->avg_ms; }
}
static void fit(struct pin_dynres *d)
{
    if (!d->prev_k || d->prev_k == d->k || !(d->avg_ms > 0) || d->since_change <= MODEL_FRAMES) return;
    float a = (float)d->k * d->k, b = (float)d->prev_k * d->prev_k;
    if ((a > b ? a - b : b - a) < 0.1f * a) return;
    float slope = (d->avg_ms - d->prev_ms) / (a - b);
    if (!(slope > 0)) return;
    float f = d->avg_ms - slope * a, lim = 0.9f * (d->avg_ms < d->prev_ms ? d->avg_ms : d->prev_ms);
    d->fix_ms = f < 0 ? 0 : f > lim ? lim : f;
    d->fitted = 1;
}

static void clamp_k(struct pin_dynres *d)
{
    if (d->k > d->kmax) d->k = d->kmax;
    if (d->k < d->klow) d->k = d->klow;
}

static void restart(struct pin_dynres *d)
{
    d->k = d->kmax;
    d->klow = d->kmin;
    d->converging = 1;
    d->hist = 0;
    d->hist_floor = 0;
    d->since_change = 0;
    d->stable = 0;
    d->hold = d->base_hold;
    d->since_up = OSC_WINDOW;
    d->calm = 0;
    d->avg_ms = 0;
    d->k_before_up = d->kmax;
    d->ceiling = d->kmax + 1;
    d->ceiling_left = 0;
    d->ceiling_len = 0;
}

static uint32_t refresh_mhz(void);
uint32_t pin_dynres_set_target_fps(struct pin_dynres *d, uint32_t fps)
{
    uint32_t r = refresh_mhz();                         /* 60000 = 60 Hz */
    if (!r) r = 60000;
    if (!fps) fps = 60;
    uint32_t n = (r + fps * 500) / (fps * 1000);        /* refreshes per frame, rounded */
    if (n < 1) n = 1;
    d->interval = n;
    d->refresh_ms = 1e6f / (float)r;
    d->c.target_ms = d->refresh_ms * (float)n;
    if (d->floor_auto) d->c.floor_ms = 2 * d->c.target_ms;
    d->gpu_avg = d->frame_avg = 0;
    d->fix_ms = 0; d->fitted = 0; d->prev_k = 0;
    restart(d);
    return (uint32_t)((r + n * 500) / (n * 1000));
}
uint32_t pin_dynres_interval(const struct pin_dynres *d) { return d->interval ? d->interval : 1; }

void pin_dynres_set_min_pct(struct pin_dynres *d, uint32_t pct)
{
    if (pct < 10) pct = 10;
    if (pct > 100) pct = 100;
    d->c.min_pct = pct;
    uint32_t old = d->kmin;
    d->kmin = (d->kmax * pct + 99) / 100;
    if (d->kmin < 1) d->kmin = 1;
    if (d->kmin > d->kmax) d->kmin = d->kmax;
    /* a floor the automatic floor found stays (if it is lower than the new minimum) */
    if (d->klow >= old || !d->c.floor_pct || d->klow > d->kmin) d->klow = d->kmin;
    clamp_k(d);
}

void pin_dynres_init(struct pin_dynres *d, const struct pin_dynres_config *c)
{
    memset(d, 0, sizeof *d);
    d->c = *c;
    if (!d->c.full_w) d->c.full_w = 1;
    if (!d->c.full_h) d->c.full_h = 1;
    if (!d->c.align) d->c.align = 16;
    if (!(d->c.target_ms > 0)) d->c.target_ms = 1000.0f / 60.0f;
    uint32_t g = gcd(d->c.full_w, d->c.full_h), ax = d->c.full_w / g, ay = d->c.full_h / g;
    if (ax <= d->c.align * 4) {                     /* exact aspect: steps of (ax, ay) x m */
        uint32_t m = (d->c.align + ax - 1) / ax;
        d->uw = ax * m;
        d->uh = ay * m;
    } else {                                        /* an awkward ratio: width steps, rounded height */
        d->uw = d->c.align;
        d->uh = 0;
    }
    d->kmax = d->c.full_w / d->uw;
    if (d->kmax < 1) { d->kmax = 1; d->uw = d->c.full_w; d->uh = d->c.full_h; }
    d->base_hold = BASE_HOLD;
    if (d->c.floor_pct > 100) d->c.floor_pct = 100;
    d->floor_auto = !(d->c.floor_ms > 0);
    if (d->floor_auto) d->c.floor_ms = 2 * d->c.target_ms;
    d->refresh_ms = 1000.0f / 60.0f;
    d->interval = (uint32_t)(d->c.target_ms / d->refresh_ms + 0.5f);
    if (d->interval < 1) d->interval = 1;
    d->kfloor = d->c.floor_pct ? (d->kmax * d->c.floor_pct + 99) / 100 : 0;
    if (d->c.floor_pct && d->kfloor < 1) d->kfloor = 1;
    pin_dynres_set_min_pct(d, d->c.min_pct ? d->c.min_pct : 50);
    restart(d);
}

void pin_dynres_enable(struct pin_dynres *d, int on)
{
    on = !!on;
    if (on != d->on) restart(d);
    d->on = on;
}

int pin_dynres_enabled(const struct pin_dynres *d) { return d->on; }

struct pin_dynres_size pin_dynres_size(const struct pin_dynres *d)
{
    struct pin_dynres_size s = { d->c.full_w, d->c.full_h };
    if (!d->on || d->k >= d->kmax) return s;       /* the top step is always the exact full size */
    s.w = d->k * d->uw;
    if (d->uh) {
        /* exact-aspect steps (16x9 for 1080p) are odd in height at odd steps (112x63). Odd
         * heights put a pixel row's centre exactly on the middle line, where shaders that
         * build a view ray from (p - res / 2) get a ray of exactly zero height: procedural-
         * ocean drew a black row along the horizon. One more row keeps heights even (the
         * aspect is off by at most 1/64, which the full-screen scale-up hides). */
        s.h = d->k * d->uh;
        if ((s.h & 1) && s.h < d->c.full_h) s.h++;
    } else {
        s.h = (uint32_t)(((uint64_t)d->c.full_h * s.w + d->c.full_w / 2) / d->c.full_w) & ~1u;
        if (s.h < 2) s.h = 2;
    }
    return s;
}

void pin_dynres_start_at(struct pin_dynres *d, uint32_t w)
{
    uint32_t k = (w + d->uw / 2) / d->uw;
    if (k > d->kmax) k = d->kmax;
    if (k < 1) k = 1;
    if (k < d->klow && d->c.floor_pct) d->klow = k < d->kfloor ? d->kfloor : k;
    d->k = k;
    clamp_k(d);
    d->since_change = 0;
}

uint32_t pin_dynres_floor_w(const struct pin_dynres *d)
{
    struct pin_dynres t = *d;
    t.on = 1;
    t.k = d->klow;
    return pin_dynres_size(&t).w;
}

uint32_t pin_dynres_scale_x10(const struct pin_dynres *d)
{
    struct pin_dynres_size s = pin_dynres_size(d);
    return (uint32_t)(((uint64_t)s.w * 1000 + d->c.full_w / 2) / d->c.full_w);
}

static int popcount4(uint32_t v) { v &= 15; return (int)((v & 1) + ((v >> 1) & 1) + ((v >> 2) & 1) + ((v >> 3) & 1)); }

void pin_dynres_end_frame(struct pin_dynres *d, float ms, int kind)
{
    if (!d->on || !(ms >= 0)) return;
    const float t = d->c.target_ms;
    const int gpu = kind == PIN_DYNRES_GPU_TIME;
    const int work = kind != PIN_DYNRES_INTERVAL;      /* a measured cost (work or GPU time): headroom is visible */
    int miss = gpu ? ms > t * L_DROP(t) : work ? ms > t : ms > t * 1.25f;
    if (gpu) d->gpu_avg = d->gpu_avg > 0 ? d->gpu_avg * 0.9f + ms * 0.1f : ms;
    if (d->since_change < 0xFFFFu) d->since_change++;
    if (d->since_up < 0xFFFFu) d->since_up++;
    /* frames of the old size may still be in flight; a work time measured to the frame's
     * fence (as the shader engine does) needs only the first frame skipped */
    if (d->since_change <= (work && d->converging ? 1u : SETTLE)) { d->avg_ms = 0; return; }
    /* A stall: frames suddenly far slower than this size has been (the system busy - a game
     * installing, the card, a slow chore delaying the GPU's completion - not the picture).
     * They do not move the size or the floor unless the slowness lasts; then it is real. */
    if (work && !d->converging && d->avg_ms > 0 && ms > d->avg_ms * STALL_RATIO && ms > t) {
        if (++d->stall < STALL_FRAMES) return;
        d->avg_ms = 0;                                  /* it lasted: judge it as the new normal */
    }
    d->stall = 0;
    d->hist = (d->hist << 1) | (uint32_t)miss;
    d->hist_floor = (d->hist_floor << 1) | (uint32_t)(ms > d->c.floor_ms);
    d->avg_ms = d->avg_ms > 0 ? d->avg_ms * 0.75f + ms * 0.25f : ms;   /* of the current size only */
    if (work) fit(d);
    int fast = work && d->converging && miss;          /* the start: one slow frame is enough */
    if (!miss) d->converging = 0;

    /* the automatic floor: the lowest size still misses its aim. GPU time aims at the
     * budget itself (60 fps: below min_pct, down to floor_pct, rather than settle for
     * 30 fps at a size a little under min_pct - infinite-chocolate held 30 fps at 26 %
     * while 18 % makes 60); work time and intervals cannot see the GPU, so they aim at
     * floor_ms (30 fps) */
    const int floor_miss = gpu ? miss && (fast || popcount4(d->hist) >= 2)
                               : ms > d->c.floor_ms && (fast || popcount4(d->hist_floor) >= 2);
    const float floor_aim = gpu ? t * L_AIM(t) : d->c.floor_ms * 0.85f;
    if (d->c.floor_pct && d->k <= d->klow && d->klow > d->kfloor && work && floor_miss) {
        uint32_t nk = k_for(d, ms, floor_aim);
        if (nk >= d->k) nk = d->k - 1;
        leaving(d);
        d->klow = nk < d->kfloor ? d->kfloor : nk;
        d->k = d->klow;
        d->hist = d->hist_floor = 0;
        d->since_change = 0;
        d->stable = 0;
        d->calm = 0;
        d->drops++;
        return;
    }
    if ((fast || popcount4(d->hist) >= 2) && d->k > d->klow) {
        uint32_t step = d->kmax / 12 ? d->kmax / 12 : 1, nk;
        if (gpu) nk = k_for(d, ms, t * L_AIM(t));
        else if (work && ms > t) nk = k_for(d, ms, t * 0.85f);
        else nk = d->k * 85 / 100;
        if (nk + step > d->k) nk = d->k > step ? d->k - step : 0;
        if (fast && d->c.floor_pct && nk < d->klow) {
            /* far too heavy even at the lowest size: lower the floor at once (to the aim above) */
            uint32_t nf = k_for(d, ms, floor_aim);
            if (nf < d->klow) d->klow = nf < d->kfloor ? d->kfloor : nf;
        }
        if (d->since_up < OSC_WINDOW && d->k_before_up < d->k) {
            /* the last climb did not fit: back to the size before it, keep this one out of
             * reach for a while, and wait longer before the next climb */
            /* the same size failing again is kept out of reach twice as long (up to 8x) */
            uint32_t base = (uint32_t)(CEILING_MS / d->c.target_ms + 0.5f);
            d->ceiling_len = d->ceiling == d->k && d->ceiling_len ? d->ceiling_len * 2 : base;
            if (d->ceiling_len > base * 8) d->ceiling_len = base * 8;
            d->ceiling = d->k;
            d->ceiling_left = d->ceiling_len;
            nk = d->k_before_up;
            d->hold *= 2;
            if (d->hold > MAX_HOLD) d->hold = MAX_HOLD;
        }
        leaving(d);
        d->k = nk;
        clamp_k(d);
        d->since_up = OSC_WINDOW;
        d->hist = d->hist_floor = 0;
        d->since_change = 0;
        d->stable = 0;
        d->calm = 0;
        d->drops++;
        return;
    }
    if (++d->calm >= CALM_FRAMES) {
        d->calm = 0;
        if (d->hold > d->base_hold) d->hold /= 2;
        if (d->hold < d->base_hold) d->hold = d->base_hold;
    }
    if (d->ceiling_left) d->ceiling_left--;     /* then the size is tried again; failing again doubles the wait */
    uint32_t top = d->ceiling_left && d->ceiling <= d->kmax ? d->ceiling - 1 : d->kmax;
    if (d->k >= top) { d->stable = 0; return; }
    /* a climb adds about a quarter of the pixels (k/8 steps: (9/8)^2), at most kmax/25 steps:
     * a fixed step would multiply a small size's pixels several times over and never fit */
    uint32_t up = d->k / 8, cap = d->kmax / 25 ? d->kmax / 25 : 1;
    if (up < 1) up = 1;
    if (up > cap) up = cap;
    uint32_t nk = d->k + up > top ? top : d->k + up;
    int room = !miss;
    if (work) {
        float worst = ms > d->avg_ms ? ms : d->avg_ms;
        room = predict(d, worst, d->k, nk) <= t * (gpu ? L_CLIMB(t) : 0.90f);
        /* GPU time without a model yet (one size measured): how much of the cost is fixed is
         * unknown, so a GPU under 80 % tries the next size; if it does not fit, the bounce
         * rule takes it back and the two sizes fit the model */
        if (gpu && !room && !d->fitted && worst <= t * L_TRY(t)) room = 1;
    }
    d->stable = room ? d->stable + 1 : 0;
    if (d->stable >= d->hold) {
        leaving(d);
        d->k_before_up = d->k;
        d->k = nk;
        d->stable = 0;
        d->since_change = 0;
        d->since_up = 0;
        d->hist = 0;
        d->climbs++;
    }
}

#ifndef PIN_DYNRES_NO_OS
static const struct pin_dynres_api *dr_api(void)
{
    static const struct pin_dynres_api *api;
    static int looked;
    if (!looked) {
        const struct pin_boot *b = pin_boot_info();
        looked = 1;
        /* ask for the first version's size: an OS with report2 says so in api->size */
        if (b && b->get_abi) api = (const struct pin_dynres_api *)b->get_abi(PIN_DYNRES_ABI, offsetof(struct pin_dynres_api, report2));
        /* minor 2 adds report3 and gpu_us: used only when api->size covers them */
    }
    return api;
}

static uint32_t refresh_mhz(void)
{
    const struct pin_abi *a = pin_abi();
    struct pin_display_info di;
    memset(&di, 0, sizeof di);
    di.size = sizeof di;
    return a && a->display_info && a->display_info(&di) == 0 ? di.refresh_mhz : 0;
}
void pin_dynres_pace(struct pin_dynres *d)
{
    if (pin_dynres_interval(d) < 2 || !d->latch_us) return;
    /* due a little before the interval-th refresh after the last latch: the present
     * then latches on that refresh */
    uint64_t due = d->latch_us + (uint64_t)((float)(d->interval - 1) * d->refresh_ms * 1000.0f) - 2000u;
    uint64_t now = pin_time_us();
    if (now < due) pin_sleep_us(due - now);
}
void pin_dynres_presented(struct pin_dynres *d)
{
    /* after a present that waits for its latch (pin_vk_present, pin_fb_present: display
     * commits with PIN_COMMIT_WAIT), now is that latch; waiting for another vblank here
     * held every frame one refresh longer (20 fps instead of 30) */
    if (pin_dynres_interval(d) < 2) return;
    d->latch_us = pin_time_us();
}

int pin_dynres_gpu_us(uint64_t *us)
{
    const struct pin_dynres_api *a = dr_api();
    return a && a->size >= sizeof *a && a->gpu_us && a->gpu_us(us) == 1;
}

void pin_dynres_report(struct pin_dynres *d)
{
    const struct pin_dynres_api *a = dr_api();
    struct pin_dynres_size s = pin_dynres_size(d);
    uint32_t sc = d->on ? pin_dynres_scale_x10(d) : 0;
    uint32_t mn = d->on ? (uint32_t)(((uint64_t)pin_dynres_floor_w(d) * 1000 + d->c.full_w / 2) / d->c.full_w) : 0;
    /* the GPU's busy share of the time between frames (as the overlay's GPU row counts it):
     * at 30 fps 28 ms of GPU is 85 % busy, not "170 %" of a 60 fps budget */
    float span = d->frame_avg > d->c.target_ms ? d->frame_avg : d->c.target_ms;
    uint32_t g = d->on && d->gpu_avg > 0 ? (uint32_t)(d->gpu_avg * 1000.0f / span + 0.5f) : 0;
    if (g > 1000) g = 1000;
    if (a && a->size >= offsetof(struct pin_dynres_api, gpu_us) && a->report3)
        a->report3(sc, s.w, s.h, mn, g > 9999 ? 9999 : g, d->on && d->cpu_bound ? PIN_DYNRES_F_CPU_BOUND : 0);
    else if (a && a->size >= offsetof(struct pin_dynres_api, report3) && a->report2)
        a->report2(sc, s.w, s.h, mn);
    else if (a && a->report) a->report(sc, s.w, s.h);
    d->reported_on = d->on;
    d->reported_w = s.w;
    d->reported_h = s.h;
    d->report_age = 0;
}

int pin_dynres_apply_settings(struct pin_dynres *d)
{
    char v[24];
    if (pin_engine_setting_get(PIN_DYNRES_SETTING, v, sizeof v) < 0) return d->on;
    int min = pin_engine_setting_int(PIN_DYNRES_SETTING_MIN, (int)d->c.min_pct);
    if (min > 0 && (uint32_t)min != d->c.min_pct) pin_dynres_set_min_pct(d, (uint32_t)min);
    pin_dynres_enable(d, !strcmp(v, "true") || !strcmp(v, "1"));
    return d->on;
}
#else
int pin_dynres_gpu_us(uint64_t *us) { (void)us; return 0; }
static uint32_t refresh_mhz(void) { return 60000; }
void pin_dynres_pace(struct pin_dynres *d) { (void)d; }
void pin_dynres_presented(struct pin_dynres *d) { (void)d; }
void pin_dynres_report(struct pin_dynres *d)
{
    struct pin_dynres_size s = pin_dynres_size(d);
    d->reported_on = d->on; d->reported_w = s.w; d->reported_h = s.h; d->report_age = 0;
}
int pin_dynres_apply_settings(struct pin_dynres *d) { return d->on; }
#endif

struct pin_dynres_size pin_dynres_begin_frame(struct pin_dynres *d)
{
    struct pin_dynres_size s = pin_dynres_size(d);
    if (d->on || d->reported_on) {
        d->report_age++;
        if (d->on != d->reported_on || s.w != d->reported_w || s.h != d->reported_h || (d->on && d->report_age >= REPORT_EVERY))
            pin_dynres_report(d);
    }
    return s;
}
