/* pin_dynres.h - dynamic resolution: render fewer pixels when frames are slow,
 * and let the display hardware scale the picture up to the full screen.
 * docs/dynamic-resolution.md.
 *
 * The game renders into a target of the FULL size, but only into its top-left
 * w x h corner, and shows that corner as the source rectangle of its display
 * plane: the HVS scales it to the screen at no GPU cost (pin_plane src_w/src_h
 * with the full target's pitch; pin_vk_present takes the same three numbers).
 *
 *   struct pin_dynres dr;
 *   struct pin_dynres_config c = { .full_w = 1280, .full_h = 720 };   // the rest: defaults
 *   pin_dynres_init(&dr, &c);
 *   for (;;) {
 *       pin_input_update();
 *       if (pin_engine_settings_changed()) pin_dynres_apply_settings(&dr);   // "dynres", "dynres_min"
 *       struct pin_dynres_size s = pin_dynres_begin_frame(&dr);
 *       ... render s.w x s.h (viewport and scissor), present that rectangle ...
 *       pin_dynres_end_frame(&dr, work_ms, PIN_DYNRES_WORK_TIME);
 *   }
 *
 * Off (the default) begin_frame always returns the full size and nothing else
 * changes. The controller drops quickly (two slow frames of the last four, a
 * step sized from how slow they were; at the start, with work times, the first
 * slow frame jumps straight to the predicted size) and climbs slowly (a small
 * step after a second of frames with headroom; longer after a climb that had to
 * be undone). With config.floor_pct it may go below min_pct to keep 30 fps.
 *
 * Pure C: the controller makes no OS calls. pin_dynres_apply_settings reads the
 * engine settings (pin_engine.h) and pin_dynres_begin_frame tells the OS the
 * scale for the performance overlay (the PDR1 side table, pin_dynres_abi.h);
 * an OS without it ignores that.
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 The Pinstant SDK authors
 */
#ifndef PINSTANT_PIN_DYNRES_H
#define PINSTANT_PIN_DYNRES_H
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The standard settings (manifest "dynamic_resolution" adds them; docs/dynamic-resolution.md). */
#define PIN_DYNRES_SETTING      "dynres"        /* toggle: Dynamic resolution */
#define PIN_DYNRES_SETTING_MIN  "dynres_min"    /* range: lowest resolution, percent */

/* What end_frame is given. */
#define PIN_DYNRES_WORK_TIME 0  /* CPU + GPU time the frame took, without the wait for the display:
                                   shows headroom, so the controller can predict a climb */
#define PIN_DYNRES_INTERVAL  1  /* time between presented frames (vsync-quantised: 16.7, 33.3 ms);
                                   no headroom is visible, so climbs are tried and undone */
#define PIN_DYNRES_GPU_TIME  2  /* the GPU's busy time for the frame (pin_dynres_gpu_us): what the
                                   resolution actually changes. Drops over 87 % of the budget, climbs
                                   under 70 %. Prefer pin_dynres_end_frame_gpu, which also spots
                                   CPU-bound frames */

struct pin_dynres_config {
    uint32_t full_w, full_h;  /* 100 %: the size the game renders without dynamic resolution */
    uint32_t min_pct;         /* lowest scale, percent of the full width (0 = 50; 10..100) */
    uint32_t align;           /* sizes are multiples of this many pixels in width (0 = 16);
                                 the height follows the aspect ratio */
    float    target_ms;       /* frame budget (0 = 16.667, 60 Hz); or pin_dynres_set_target_fps */
    /* Automatic floor (0 = off: never below min_pct). When even min_pct misses floor_ms
     * (0 = twice target_ms: 30 fps), the lowest scale moves down to the size predicted to
     * meet floor_ms, but never below floor_pct percent of the width (1..100). For content
     * whose cost is unknown in advance, such as shaders at the display's size. */
    uint32_t floor_pct;
    float    floor_ms;
};

struct pin_dynres_size { uint32_t w, h; };

/* All private; sized so it can live on the stack or in a static. */
struct pin_dynres {
    struct pin_dynres_config c;
    int      on;
    uint32_t uw, uh;          /* size of one step (exact-aspect mode) or uw = align, uh = 0 */
    uint32_t k, kmin, kmax;   /* current, lowest and full size, in steps */
    uint32_t klow, kfloor;    /* lowest size now (kmin, or lower by the automatic floor), hard floor */
    int      converging;      /* no frame has fitted yet since the start: one slow frame drops at once */
    uint32_t hist;            /* bit i = frame i ago missed its budget */
    uint32_t hist_floor;      /* bit i = frame i ago missed floor_ms */
    int      cpu_bound;       /* the last frame missed its budget with the GPU mostly idle */
    uint32_t interval;        /* display refreshes per frame (1 = every vblank; set_target_fps) */
    float    refresh_ms;      /* one display refresh */
    int      floor_auto;      /* floor_ms was 0: it follows the target (twice it) */
    uint64_t latch_us;        /* when the last present was shown (pin_dynres_presented) */
    float    frame_avg;       /* recent time between frames (GPU_TIME; the overlay's busy share) */
    float    gpu_avg;         /* recent GPU time per frame, all sizes (GPU_TIME only; for the overlay) */
    uint32_t stall;           /* frames in a row far slower than this size's average (a stall, not the picture) */
    uint32_t since_change;    /* frames since the size last changed */
    uint32_t stable, hold;    /* frames with headroom, frames needed before a climb */
    uint32_t base_hold;
    uint32_t since_up;        /* frames since the last climb (a drop soon after it doubles hold) */
    uint32_t calm;            /* frames without a drop (halves hold back towards base) */
    uint32_t k_before_up;     /* the size before the last climb */
    uint32_t ceiling, ceiling_left;   /* a size that did not fit, kept out of reach this many frames */
    float    avg_ms;          /* recent work time */
    float    fix_ms;          /* the part of a frame's cost that does not shrink with the size (fitted) */
    float    prev_ms;         /* average at the size before this one ... */
    uint32_t prev_k;          /* ... which was this (0 = none yet) */
    uint32_t ceiling_len;     /* how long the next block lasts (doubles when the same size fails again) */
    int      fitted;          /* fix_ms comes from two measured sizes (until then a climb is tried under 80 %) */
    uint32_t reported_w, reported_h, report_age;
    int      reported_on;
    uint32_t drops, climbs;   /* counters, for logs and tests */
};

void pin_dynres_init(struct pin_dynres *d, const struct pin_dynres_config *c);
/* Turn it on or off. Off: begin_frame returns the full size. Either way the
 * controller starts again from the full size. */
void pin_dynres_enable(struct pin_dynres *d, int on);
int  pin_dynres_enabled(const struct pin_dynres *d);
/* Lowest scale, percent of the full width (clamped to 10..100). */
void pin_dynres_set_min_pct(struct pin_dynres *d, uint32_t pct);
/* Frame-rate target (default 60). Rounded to a whole number of display refreshes
 * (60 Hz: 60, 30, 20, 15 ...): the budget becomes that many refreshes (30 fps =
 * 33.3 ms) and the drop and climb lines, the automatic floor's aim and the overlay's
 * GPU figure follow it. The controller restarts from the full size. Returns the
 * fps it chose. Pace your presents to it with pin_dynres_pace / pin_dynres_presented
 * (or present every pin_dynres_interval() vblanks yourself). */
uint32_t pin_dynres_set_target_fps(struct pin_dynres *d, uint32_t fps);
uint32_t pin_dynres_interval(const struct pin_dynres *d);   /* display refreshes per frame */
/* Pacing for a target under the refresh rate (does nothing at 1 refresh per frame).
 * pace: call just before presenting; sleeps until this frame is due, so it shows
 * interval refreshes after the last one (a late frame is not held back further).
 * presented: call just after a present that waits for its display latch
 * (pin_vk_present, pin_fb_present); notes the latch's time. With a queued present
 * (PIN_COMMIT_NOWAIT), wait for the latch (display_wait_vsync) before calling it. */
void pin_dynres_pace(struct pin_dynres *d);
void pin_dynres_presented(struct pin_dynres *d);
/* Read the standard settings "dynres" (on/off) and "dynres_min" (percent) and
 * apply them. Call it where you handle pin_engine_settings_changed(). Returns
 * 1 if it is on. A program without those settings stays as it was. */
int  pin_dynres_apply_settings(struct pin_dynres *d);

/* The size to render this frame (the full size while off). */
struct pin_dynres_size pin_dynres_begin_frame(struct pin_dynres *d);
/* This frame's cost in milliseconds (kind PIN_DYNRES_WORK_TIME or _INTERVAL). */
void pin_dynres_end_frame(struct pin_dynres *d, float ms, int kind);
/* The GPU drives it: gpu_ms = the frame's GPU busy time, frame_ms = time since the last
 * frame started. A frame late (over 1.25 budgets) while the GPU was busy under half the
 * budget is CPU-bound: the size is left alone (smaller would not help) and the overlay
 * says so. Otherwise end_frame(gpu_ms, PIN_DYNRES_GPU_TIME). */
void pin_dynres_end_frame_gpu(struct pin_dynres *d, float gpu_ms, float frame_ms);
/* The GPU's busy time so far in microseconds (from the OS; only grows). 1 = *us is set,
 * 0 = the OS cannot tell (older OS, no GPU): use PIN_DYNRES_WORK_TIME instead. */
int pin_dynres_gpu_us(uint64_t *us);

/* The current scale in tenths of a percent of the full width (1000 = full). */
uint32_t pin_dynres_scale_x10(const struct pin_dynres *d);
/* The current size without starting a frame. */
struct pin_dynres_size pin_dynres_size(const struct pin_dynres *d);
/* Start from this width instead of the full size (rounded to a step; for a size
 * remembered from an earlier run). Below min_pct it also lowers the floor (down
 * to floor_pct), as if the automatic floor had found it. Call after enable. */
void pin_dynres_start_at(struct pin_dynres *d, uint32_t w);
/* The lowest width in use now (min_pct, or lower if the automatic floor moved it). */
uint32_t pin_dynres_floor_w(const struct pin_dynres *d);

/* Tell the OS the scale for the performance overlay now (begin_frame does it
 * when the size changes and every couple of seconds). Off reports "not in use". */
void pin_dynres_report(struct pin_dynres *d);

#ifdef __cplusplus
}
#endif
#endif
