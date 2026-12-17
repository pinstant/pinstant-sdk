// SPDX-License-Identifier: MIT
// Host test of the dynamic resolution controller (runtime/libpin/dynres.c):
// drops fast, climbs slowly, does not oscillate, clamps, keeps the aspect.
// Built and run by run_dynres.py.
#include <stdio.h>
#include <string.h>
#define PIN_DYNRES_NO_OS
#include "../../runtime/libpin/dynres.c"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

// A GPU-bound frame: cost grows with the pixel count, plus a fixed part.
static float cost(const struct pin_dynres *d, float full_ms, float fixed_ms)
{
    struct pin_dynres_size s = pin_dynres_size(d);
    return fixed_ms + full_ms * (float)s.w * s.h / ((float)d->c.full_w * d->c.full_h);
}
// What a vsynced present shows: the next whole 60 Hz frame.
static float interval(float work) { int n = (int)(work / 16.667f) + 1; return 16.667f * n; }

static struct pin_dynres make(uint32_t w, uint32_t h, uint32_t min)
{
    struct pin_dynres d;
    struct pin_dynres_config c = { .full_w = w, .full_h = h, .min_pct = min };
    pin_dynres_init(&d, &c);
    pin_dynres_enable(&d, 1);
    return d;
}

static void test_off(void)
{
    struct pin_dynres d;
    struct pin_dynres_config c = { .full_w = 1920, .full_h = 1080 };
    pin_dynres_init(&d, &c);
    for (int i = 0; i < 300; i++) {
        struct pin_dynres_size s = pin_dynres_begin_frame(&d);
        CHECK(s.w == 1920 && s.h == 1080, "off: %ux%u", s.w, s.h);
        pin_dynres_end_frame(&d, 40, PIN_DYNRES_WORK_TIME);
    }
    CHECK(pin_dynres_scale_x10(&d) == 1000, "off: scale %u", pin_dynres_scale_x10(&d));
}

static void test_sizes(void)
{
    struct pin_dynres d = make(1920, 1080, 50);
    CHECK(d.uw == 16 && d.uh == 9 && d.kmax == 120 && d.kmin == 60, "1080p steps %ux%u k %u..%u", d.uw, d.uh, d.kmin, d.kmax);
    for (uint32_t k = d.kmin; k <= d.kmax; k++) {
        d.k = k;
        struct pin_dynres_size s = pin_dynres_size(&d);
        CHECK(s.w % 16 == 0 && s.h % 2 == 0 && (s.w * 9 == s.h * 16 || s.w * 9 + 16 == s.h * 16), "k %u: %ux%u", k, s.w, s.h);
    }
    for (uint32_t k = 1; k <= d.kmax; k++) {           // heights are even at every step (112x63 -> 112x64)
        d.k = k;
        struct pin_dynres_size s = pin_dynres_size(&d);
        CHECK(s.h % 2 == 0 && s.h <= 1080, "k %u: %ux%u odd", k, s.w, s.h);
    }
    struct pin_dynres e = make(640, 400, 50);         // Doom's 16:10
    e.k = e.kmin;
    struct pin_dynres_size s = pin_dynres_size(&e);
    CHECK(s.w == 320 && s.h == 200, "640x400 at 50%%: %ux%u", s.w, s.h);
    struct pin_dynres f = make(1366, 768, 50);        // no small exact step: width steps, height rounded
    f.k = f.kmin;
    s = pin_dynres_size(&f);
    CHECK(s.w % 16 == 0 && s.h % 2 == 0 && s.h > 370 && s.h < 400, "1366x768 at 50%%: %ux%u", s.w, s.h);
    f.k = f.kmax;
    s = pin_dynres_size(&f);
    CHECK(s.w == 1366 && s.h == 768, "1366x768 full: %ux%u", s.w, s.h);
    struct pin_dynres g = make(192, 108, 50);         // a shader's internal size
    CHECK(g.kmax == 12 && g.kmin == 6, "192x108 k %u..%u", g.kmin, g.kmax);
}

// Too slow at full size: it must drop within a few frames and settle where it fits.
static void test_drops_fast(void)
{
    struct pin_dynres d = make(1920, 1080, 50);
    int first_drop = -1;
    for (int i = 0; i < 60 * 30; i++) {
        pin_dynres_begin_frame(&d);
        float ms = cost(&d, 30, 1);
        pin_dynres_end_frame(&d, ms, PIN_DYNRES_WORK_TIME);
        if (first_drop < 0 && d.drops) first_drop = i;
    }
    CHECK(first_drop >= 0 && first_drop <= 6, "first drop at frame %d", first_drop);
    float ms = cost(&d, 30, 1);
    CHECK(ms <= 16.667f, "settled at %u%% costing %.1f ms", pin_dynres_scale_x10(&d) / 10, ms);
    CHECK(pin_dynres_scale_x10(&d) >= 650, "settled too low: %u", pin_dynres_scale_x10(&d));
    printf("  30 ms at full: first drop at frame %d, settled at %.1f%% (%.1f ms), %u drops, %u climbs in 30 s\n",
           first_drop, pin_dynres_scale_x10(&d) / 10.0, ms, d.drops, d.climbs);
}

// The load goes away: it climbs back, one small step at a time, no sooner than a second apart.
static void test_climbs_slowly(void)
{
    struct pin_dynres d = make(1920, 1080, 50);
    d.k = d.kmin;
    int last_change = -1, min_gap = 1 << 30, frames_to_full = -1;
    uint32_t k = d.k;
    for (int i = 0; i < 60 * 60; i++) {
        pin_dynres_begin_frame(&d);
        pin_dynres_end_frame(&d, cost(&d, 10, 1), PIN_DYNRES_WORK_TIME);
        if (d.k != k) {
            CHECK(d.k > k && d.k - k <= 5, "climb %u -> %u", k, d.k);
            if (last_change >= 0 && i - last_change < min_gap) min_gap = i - last_change;
            last_change = i;
            k = d.k;
        }
        if (frames_to_full < 0 && d.k == d.kmax) frames_to_full = i;
    }
    CHECK(d.drops == 0, "%u drops with a light load", d.drops);
    CHECK(frames_to_full > 0, "never reached full size");
    CHECK(min_gap >= 60, "climbs %d frames apart", min_gap);
    printf("  10 ms at full, from 50%%: full size after %.1f s, climbs at least %d frames apart\n", frames_to_full / 60.0, min_gap);
}

// A size near the edge: the controller must not keep flipping between two sizes.
static void test_no_oscillation(void)
{
    struct pin_dynres d = make(1920, 1080, 50);
    uint32_t k = d.k;
    int changes_late = 0;
    for (int i = 0; i < 60 * 120; i++) {
        pin_dynres_begin_frame(&d);
        // 17.5 ms at full, with +-0.6 ms noise
        float noise = (float)((i * 7919) % 13 - 6) * 0.1f;
        pin_dynres_end_frame(&d, cost(&d, 16.5f, 1) + noise, PIN_DYNRES_WORK_TIME);
        if (d.k != k) { if (i > 60 * 20) changes_late++; k = d.k; }
    }
    CHECK(changes_late <= 6, "%d size changes in the last 100 s", changes_late);
    printf("  17.5 ms at full with noise: %u drops, %u climbs, %d changes after 20 s, at %.1f%%\n",
           d.drops, d.climbs, changes_late, pin_dynres_scale_x10(&d) / 10.0);
}

// Interval-only feedback (vsync-quantised): climbs are tried, undone, and tried less often.
static void test_interval(void)
{
    struct pin_dynres d = make(1920, 1080, 50);
    uint32_t k = d.k;
    int changes_late = 0;
    for (int i = 0; i < 60 * 120; i++) {
        pin_dynres_begin_frame(&d);
        pin_dynres_end_frame(&d, interval(cost(&d, 24, 1)), PIN_DYNRES_INTERVAL);
        if (d.k != k) { if (i > 60 * 30) changes_late++; k = d.k; }
    }
    float ms = cost(&d, 24, 1);
    CHECK(d.drops >= 1, "no drop");
    CHECK(changes_late <= 20, "%d changes in the last 90 s", changes_late);
    printf("  intervals, 25 ms at full: %u drops, %u climbs, %d changes after 30 s, hold %u frames, at %.1f%% (%.1f ms)\n",
           d.drops, d.climbs, changes_late, d.hold, pin_dynres_scale_x10(&d) / 10.0, ms);
}

// Never below the minimum, whatever the cost; the minimum can be changed.
static void test_clamps(void)
{
    struct pin_dynres d = make(1920, 1080, 50);
    for (int i = 0; i < 600; i++) {
        pin_dynres_begin_frame(&d);
        pin_dynres_end_frame(&d, 200, PIN_DYNRES_WORK_TIME);
        CHECK(d.k >= d.kmin && d.k <= d.kmax, "k %u", d.k);
    }
    CHECK(pin_dynres_scale_x10(&d) == 500, "at %u, not 50%%", pin_dynres_scale_x10(&d));
    pin_dynres_set_min_pct(&d, 75);
    CHECK(pin_dynres_scale_x10(&d) == 750, "min 75: at %u", pin_dynres_scale_x10(&d));
    pin_dynres_set_min_pct(&d, 5);
    CHECK(d.c.min_pct == 10, "min clamps to 10, got %u", d.c.min_pct);
    for (int i = 0; i < 6000; i++) {
        pin_dynres_begin_frame(&d);
        pin_dynres_end_frame(&d, 1, PIN_DYNRES_WORK_TIME);
        CHECK(d.k <= d.kmax, "k %u above max", d.k);
    }
    CHECK(pin_dynres_scale_x10(&d) == 1000, "light load: at %u", pin_dynres_scale_x10(&d));
}

// A single hitch (a load, a GC) is not a reason to drop.
static void test_spike(void)
{
    struct pin_dynres d = make(1920, 1080, 50);
    for (int i = 0; i < 600; i++) {
        pin_dynres_begin_frame(&d);
        pin_dynres_end_frame(&d, i % 100 == 50 ? 80 : 12, PIN_DYNRES_WORK_TIME);
    }
    CHECK(d.drops == 0 && d.k == d.kmax, "single spikes dropped it to %u", d.k);
    // Off again: the full size at once.
    d.k = d.kmin;
    pin_dynres_enable(&d, 0);
    struct pin_dynres_size s = pin_dynres_begin_frame(&d);
    CHECK(s.w == 1920 && s.h == 1080, "off: %ux%u", s.w, s.h);
}

// Small sizes climb too (procedural-ocean on the Pi sat at 64x36 at 3.8 ms with a 16.7 ms
// budget: a fixed step of kmax/25 would have quadrupled its pixels, which never fitted).
static void test_small_climbs(void)
{
    struct pin_dynres d;
    struct pin_dynres_config c = { .full_w = 1920, .full_h = 1080, .min_pct = 35, .floor_pct = 3 };
    pin_dynres_init(&d, &c);
    pin_dynres_enable(&d, 1);
    d.klow = d.k = 4;                                   // 64x36, the learned floor
    d.converging = 0;
    for (int i = 0; i < 60 * 30; i++) {
        pin_dynres_begin_frame(&d);
        pin_dynres_end_frame(&d, cost(&d, 2600, 2.0f), PIN_DYNRES_WORK_TIME);   // ~1.25 us a pixel + 2 ms
    }
    struct pin_dynres_size s = pin_dynres_size(&d);
    float ms = cost(&d, 2600, 2.0f);
    CHECK(d.k > 6 && ms <= d.c.target_ms, "stuck at %ux%u (%.1f ms)", s.w, s.h, ms);
    printf("  from 64x36, 1.25 us/px + 2 ms: %ux%u (%.1f ms) after 30 s, %u climbs %u drops\n", s.w, s.h, ms, d.climbs, d.drops);
}

// A stall (the system busy, not the picture): half a second of 70 ms frames at a size that
// costs 8 ms must not drop it or lower the floor; slowness that lasts is real and does.
static void test_stall(void)
{
    struct pin_dynres d;
    struct pin_dynres_config c = { .full_w = 1920, .full_h = 1080, .min_pct = 35, .floor_pct = 3 };
    pin_dynres_init(&d, &c);
    pin_dynres_enable(&d, 1);
    d.klow = d.k = 6;
    d.converging = 0;
    for (int i = 0; i < 200; i++) { pin_dynres_begin_frame(&d); pin_dynres_end_frame(&d, i >= 100 && i < 125 ? 70 : 8, PIN_DYNRES_WORK_TIME); }
    CHECK(d.drops == 0 && d.klow == 6, "a stall dropped it: k %u floor %u, %u drops", d.k, d.klow, d.drops);
    uint32_t k0 = d.k;
    for (int i = 0; i < 120; i++) { pin_dynres_begin_frame(&d); pin_dynres_end_frame(&d, 8 * 6.0f, PIN_DYNRES_WORK_TIME); }
    CHECK(d.drops > 0 && d.k < k0, "lasting slowness ignored: k %u", d.k);
}

// GPU time drives it: settles where the GPU takes 70-87 % of the budget; frames late while
// the GPU idles (CPU-bound) leave the size alone, however late they are.
static void test_gpu_time(void)
{
    struct pin_dynres d = make(1920, 1080, 35);
    for (int i = 0; i < 60 * 30; i++) {
        pin_dynres_begin_frame(&d);
        float g = cost(&d, 30, 0.5f);
        pin_dynres_end_frame_gpu(&d, g, g > 16.7f ? g : 16.7f);
    }
    float g = cost(&d, 30, 0.5f);
    CHECK(g <= d.c.target_ms * 0.87f && g >= d.c.target_ms * 0.5f && !d.cpu_bound, "GPU %.1f ms at k %u", g, d.k);
    printf("  GPU 30 ms at full: %.1f%% (%.1f ms GPU, %.0f%% of the budget), %u drops %u climbs\n",
           pin_dynres_scale_x10(&d) / 10.0, g, g * 100 / d.c.target_ms, d.drops, d.climbs);
    uint32_t k = d.k, dr = d.drops;
    for (int i = 0; i < 600; i++) { pin_dynres_begin_frame(&d); pin_dynres_end_frame_gpu(&d, 4.0f, 40.0f); }
    CHECK(d.k == k && d.drops == dr && d.cpu_bound, "CPU-bound frames moved it: k %u -> %u", k, d.k);
    for (int i = 0; i < 600; i++) { pin_dynres_begin_frame(&d); pin_dynres_end_frame_gpu(&d, 4.0f, 16.7f); }
    CHECK(d.k > k && !d.cpu_bound, "GPU idle and on time: no climb (k %u)", d.k);
}

// procedural-ocean as the Pi measured it: GPU ~1 ms fixed + 1.46 us a pixel, from 96x54. It
// must settle at the largest size predicted under 85 % (the climb margin below the 87 % drop
// line: 128x72 costs 86.7 %, on the line, and would bounce), and stay there.
static void test_gpu_fixed_cost(void)
{
    struct pin_dynres d;
    struct pin_dynres_config c = { .full_w = 1920, .full_h = 1080, .min_pct = 35, .floor_pct = 3 };   // as the shader engine
    pin_dynres_init(&d, &c);
    pin_dynres_enable(&d, 1);
    pin_dynres_start_at(&d, 96);
    d.converging = 0;
    const float full = 1.46e-3f * 1920 * 1080, fixed = 1.0f;
    uint32_t changes = 0, k = d.k;
    for (int i = 0; i < 60 * 60; i++) {
        pin_dynres_begin_frame(&d);
        float n = (float)((i * 7919) % 13) * 0.05f - 0.3f;              // +-0.3 ms of noise
        pin_dynres_end_frame_gpu(&d, cost(&d, full, fixed) + n, 16.7f);
        if (i >= 60 * 30 && d.k != k) changes++;
        k = d.k;
    }
    float g = cost(&d, full, fixed);
    uint32_t kk = d.k; d.k = kk + 1; float up = cost(&d, full, fixed); d.k = kk;
    struct pin_dynres_size s = pin_dynres_size(&d);
    CHECK(g <= d.c.target_ms * 0.85f && up > d.c.target_ms * 0.85f && changes <= 2,
          "ocean: %ux%u at %.0f%% (next %.0f%%), %u changes in the last 30 s, fix %.2f ms", s.w, s.h,
          g * 100 / d.c.target_ms, up * 100 / d.c.target_ms, changes, d.fix_ms);
    printf("  ocean (1 ms + 1.46 us/px) from 96x54: %ux%u at %.0f%% GPU (next size %.0f%%), fitted fixed %.2f ms, %u climbs %u drops\n",
           s.w, s.h, g * 100 / d.c.target_ms, up * 100 / d.c.target_ms, d.fix_ms, d.climbs, d.drops);
}

// A large fixed GPU cost (6 ms that no size removes + 20 ms at full that scales): from 35 %
// it climbs to about 64 % (6 + 20 * 0.41 = 14.2 ms); counting all 6 ms as scaling would
// predict every climb too big and stop near 45 %.
static void test_gpu_big_fixed(void)
{
    struct pin_dynres d = make(1920, 1080, 35);
    d.k = d.kmin;
    d.converging = 0;
    for (int i = 0; i < 60 * 90; i++) {
        pin_dynres_begin_frame(&d);
        pin_dynres_end_frame_gpu(&d, cost(&d, 20, 6), 16.7f);
    }
    float g = cost(&d, 20, 6);
    CHECK(pin_dynres_scale_x10(&d) >= 580 && g <= d.c.target_ms * 0.87f, "big fixed: %.1f%% at %.1f ms, fix %.2f",
          pin_dynres_scale_x10(&d) / 10.0, g, d.fix_ms);
    printf("  GPU 6 ms fixed + 20 ms scaling: %.1f%% at %.1f ms (%.0f%%), fitted fixed %.2f ms\n",
           pin_dynres_scale_x10(&d) / 10.0, g, g * 100 / d.c.target_ms, d.fix_ms);
}

// infinite-chocolate on the Pi: 28.4 ms of GPU at 496x280 (0.2 us a pixel), remembered floor
// 496 px (26 %, set for 30 fps). With GPU time the floor aims at 60 fps: it goes below the
// old floor to a size near 87 % and holds 60 fps; the overlay's GPU figure stays a busy share.
static void test_gpu_floor_60(void)
{
    struct pin_dynres d;
    struct pin_dynres_config c = { .full_w = 1920, .full_h = 1080, .min_pct = 35, .floor_pct = 3 };
    pin_dynres_init(&d, &c);
    pin_dynres_enable(&d, 1);
    pin_dynres_start_at(&d, 496);
    const float full = 28.4f * 1920 * 1080 / (496.0f * 280);
    for (int i = 0; i < 60 * 30; i++) {
        pin_dynres_begin_frame(&d);
        float g = cost(&d, full, 0.3f);
        pin_dynres_end_frame_gpu(&d, g, g > 16.7f ? 33.3f : 16.7f);
    }
    struct pin_dynres_size s = pin_dynres_size(&d);
    float g = cost(&d, full, 0.3f);
    CHECK(g <= d.c.target_ms * 0.87f && s.w < 496 && s.w >= 300, "chocolate: %ux%u at %.1f ms", s.w, s.h, g);
    printf("  chocolate (28.4 ms at 496x280): %ux%u (%.1f%%) at %.1f ms GPU (%.0f%%), floor %u px, %u drops %u climbs\n",
           s.w, s.h, pin_dynres_scale_x10(&d) / 10.0, g, g * 100 / d.c.target_ms, pin_dynres_floor_w(&d), d.drops, d.climbs);
}

// A 30 fps target (the shader screensaver): a 33.3 ms budget, two refreshes a frame; the
// lines, the floor's aim and the GPU figure follow it. infinite-chocolate (0.2 us a pixel)
// and the ocean (1 ms + 1.46 us a pixel) settle at bigger sizes than at 60.
static void test_target_30(void)
{
    struct pin_dynres d = make(1920, 1080, 35);
    CHECK(pin_dynres_interval(&d) == 1, "60: interval %u", pin_dynres_interval(&d));
    CHECK(pin_dynres_set_target_fps(&d, 30) == 30 && pin_dynres_interval(&d) == 2 &&
          d.c.target_ms > 33.2f && d.c.target_ms < 33.4f && d.c.floor_ms > 66.5f, "30: %u, %.2f ms", pin_dynres_interval(&d), d.c.target_ms);
    CHECK(pin_dynres_set_target_fps(&d, 25) == 30 && pin_dynres_set_target_fps(&d, 20) == 20 &&
          pin_dynres_set_target_fps(&d, 200) == 60 && pin_dynres_set_target_fps(&d, 0) == 60, "rounding to divisors");
    static const struct { const char *name; float full, fixed; } sh[] = {
        { "chocolate", 28.4f * 1920 * 1080 / (496.0f * 280), 0.3f },
        { "ocean", 1.46e-3f * 1920 * 1080, 1.0f } };
    for (int j = 0; j < 2; j++) {
        struct pin_dynres_size at[2];
        for (int fps = 60, m = 0; m < 2; m++, fps = 30) {
            struct pin_dynres e;
            struct pin_dynres_config c = { .full_w = 1920, .full_h = 1080, .min_pct = 35, .floor_pct = 3 };
            pin_dynres_init(&e, &c);
            pin_dynres_enable(&e, 1);
            pin_dynres_set_target_fps(&e, (uint32_t)fps);
            for (int i = 0; i < 60 * 90; i++) {
                pin_dynres_begin_frame(&e);
                float g = cost(&e, sh[j].full, sh[j].fixed);
                float f = e.c.target_ms; while (f < g) f += e.refresh_ms;
                pin_dynres_end_frame_gpu(&e, g, f);
            }
            at[m] = pin_dynres_size(&e);
            float g = cost(&e, sh[j].full, sh[j].fixed);
            CHECK(g <= e.c.target_ms * 0.87f, "%s at %d fps: %.1f ms over", sh[j].name, fps, g);
            printf("  %s at %d fps: %ux%u (%.1f%%), %.1f ms GPU (%.0f%% of %.1f ms)\n", sh[j].name, fps, at[m].w, at[m].h,
                   pin_dynres_scale_x10(&e) / 10.0, g, g * 100 / e.c.target_ms, e.c.target_ms);
        }
        CHECK(at[1].w > at[0].w, "%s: 30 fps no bigger (%u vs %u)", sh[j].name, at[1].w, at[0].w);
    }
}

// A shader at 1080p far too heavy for the minimum (the ocean: ~2.8 s per frame at full size):
// the first frame jumps, the floor moves down to 30 fps, and it all happens within a few frames.
static void test_auto_floor(void)
{
    struct pin_dynres d;
    struct pin_dynres_config c = { .full_w = 1920, .full_h = 1080, .min_pct = 35, .floor_pct = 3 };
    pin_dynres_init(&d, &c);
    pin_dynres_enable(&d, 1);
    int settled = -1;
    uint32_t k = d.k;
    for (int i = 0; i < 60 * 20; i++) {
        pin_dynres_begin_frame(&d);
        float ms = cost(&d, 2760, 0.5f);
        pin_dynres_end_frame(&d, ms, PIN_DYNRES_WORK_TIME);
        if (d.k != k) { settled = i; k = d.k; }
    }
    float ms = cost(&d, 2760, 0.5f);
    CHECK(settled >= 0 && settled <= 8, "last change at frame %d", settled);
    CHECK(ms <= 33.4f, "settled at %.1f%% costing %.1f ms (under 30 fps)", pin_dynres_scale_x10(&d) / 10.0, ms);
    CHECK(pin_dynres_floor_w(&d) < 1920 * 35 / 100, "floor not lowered: %u", pin_dynres_floor_w(&d));
    printf("  2.76 s at full, min 35%%: settled at %.1f%% (%.1f ms) by frame %d, floor %u px wide, %u drops\n",
           pin_dynres_scale_x10(&d) / 10.0, ms, settled, pin_dynres_floor_w(&d), d.drops);
    // Started from that size (remembered from an earlier run), it stays there
    struct pin_dynres e;
    pin_dynres_init(&e, &c);
    pin_dynres_enable(&e, 1);
    pin_dynres_start_at(&e, pin_dynres_size(&d).w);
    CHECK(e.k == d.k && e.klow <= e.k, "start_at: k %u (wanted %u), floor %u", e.k, d.k, e.klow);
    for (int i = 0; i < 600; i++) {
        pin_dynres_begin_frame(&e);
        pin_dynres_end_frame(&e, cost(&e, 2760, 0.5f), PIN_DYNRES_WORK_TIME);
    }
    CHECK(e.k <= d.k + 1 && e.k + 1 >= d.k, "remembered start moved from %u to %u", d.k, e.k);
    // Without floor_pct the minimum holds, as before
    struct pin_dynres f = make(1920, 1080, 35);
    for (int i = 0; i < 300; i++) {
        pin_dynres_begin_frame(&f);
        pin_dynres_end_frame(&f, cost(&f, 2760, 0.5f), PIN_DYNRES_WORK_TIME);
    }
    CHECK(f.k == f.kmin, "no floor_pct: k %u, kmin %u", f.k, f.kmin);
}

// Between 30 and 60 fps at the minimum: the floor does not move (it is for 30 fps only).
static void test_floor_keeps_min(void)
{
    struct pin_dynres d;
    struct pin_dynres_config c = { .full_w = 1920, .full_h = 1080, .min_pct = 35, .floor_pct = 3 };
    pin_dynres_init(&d, &c);
    pin_dynres_enable(&d, 1);
    for (int i = 0; i < 1200; i++) {
        pin_dynres_begin_frame(&d);
        pin_dynres_end_frame(&d, cost(&d, 200, 0.5f), PIN_DYNRES_WORK_TIME);   /* 35%: ~25 ms */
    }
    CHECK(d.k == d.kmin && d.klow == d.kmin, "k %u klow %u kmin %u", d.k, d.klow, d.kmin);
}

// A game targeting 30 or 20 Hz can use more of the frame budget. Ensure
// a failed climb has the same wall-clock cooldown at all three targets.
static void test_rate_margins(void)
{
    for (int fps = 60; fps >= 20; fps = fps == 60 ? 30 : fps == 30 ? 20 : 0) {
        struct pin_dynres d = make(1920, 1080, 35);
        pin_dynres_set_target_fps(&d, fps);
        unsigned start = d.k;
        for (int i=0; i<10; ++i) {
            pin_dynres_begin_frame(&d);
            pin_dynres_end_frame_gpu(&d, d.c.target_ms * 0.90f, d.c.target_ms);
        }
        CHECK(fps == 60 ? d.k < start : d.k == start, "90%% GPU at %d fps", fps);
        d.k_before_up = d.k - 1;
        d.since_up = 0;
        for (int i=0; i<4 && !d.ceiling_len; ++i) {
            pin_dynres_begin_frame(&d);
            pin_dynres_end_frame_gpu(&d, d.c.target_ms * 0.97f, d.c.target_ms);
        }
        CHECK(d.ceiling_len == (unsigned)fps * 20, "back-off at %d fps: %u", fps, d.ceiling_len);
    }
}

int main(void)
{
    test_rate_margins();
    test_off();
    test_sizes();
    test_drops_fast();
    test_climbs_slowly();
    test_no_oscillation();
    test_interval();
    test_clamps();
    test_spike();
    test_auto_floor();
    test_floor_keeps_min();
    test_small_climbs();
    test_stall();
    test_gpu_time();
    test_gpu_fixed_cost();
    test_gpu_big_fixed();
    test_gpu_floor_60();
    test_target_30();
    printf(fails ? "dynres: %d FAILED\n" : "dynres: all passed\n", fails);
    return fails != 0;
}
