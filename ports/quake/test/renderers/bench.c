// SPDX-License-Identifier: GPL-2.0-only
// The linker wraps Quake's frame boundary. No engine or game data edits.
#include "quakedef.h"
#include <pinstant/pin.h>
#include <pgl/pgl.h>
extern int pglb_presented;
void __real_pgl_swap(void);

enum { WARM = 60, SAMPLES = 360 };
static unsigned work[SAMPLES], duration[SAMPLES];

// Time the same boundaries for both renderers. Forward all calls through
// the original table. Only this test process sees the three timing hooks.
static const struct pin_abi *original;
static struct pin_abi observed;
static uint64_t frame_start;
unsigned bench_updates;
static unsigned extra, extra_slow, updates, update_slow, extra_updates;
static unsigned active_us, wait_us, submits, commits, wait_total, submit_total;
static unsigned arm_min = ~0u, arm_max, gpu_min = ~0u, gpu_max, throttle;

static int64_t on_submit(const struct pin_v3d_submit_cl *cl)
{
    ++submits;
    return original->gpu_submit_cl(cl);
}

static int on_wait(int64_t fence, uint64_t timeout)
{
    uint64_t before = pin_time_us();
    int rc = original->gpu_wait(fence, timeout);
    wait_us += (unsigned)(pin_time_us() - before);
    return rc;
}

static int on_commit(const struct pin_plane *planes, uint32_t n, uint32_t flags)
{
    if (n) {
        ++commits;
        active_us = (unsigned)(pin_time_us() - frame_start);
    }
    return original->display_commit(planes, n, flags);
}

void __real_Host_Frame(float dt);
void __wrap_Host_Frame(float dt)
{
    if (!original) {
        original = pin_abi();
        unsigned size = original->size < sizeof observed ? original->size : sizeof observed;
        memcpy(&observed, original, size);
        observed.size = size;
        observed.gpu_submit_cl = on_submit;
        observed.gpu_wait = on_wait;
        observed.display_commit = on_commit;
        __pin_abi = &observed;
    }
    active_us = wait_us = submits = commits = bench_updates = 0;
    frame_start = pin_time_us();
    // Each host step consumes the same demo message independent of wall time.
    __real_Host_Frame(1.0f / 60.0f);
}

static void clocks(void)
{
    struct pin_sys_info info = { .size = sizeof info };
    if (pin_abi()->sys_info(&info) < 0) return;
    if (info.arm_mhz < arm_min) arm_min = info.arm_mhz;
    if (info.arm_mhz > arm_max) arm_max = info.arm_mhz;
    if (info.v3d_mhz < gpu_min) gpu_min = info.v3d_mhz;
    if (info.v3d_mhz > gpu_max) gpu_max = info.v3d_mhz;
    throttle |= info.throttled & 15;
}

static int compare(const void *a, const void *b)
{
    unsigned x = *(const unsigned *)a, y = *(const unsigned *)b;
    return (x > y) - (x < y);
}

void __wrap_pgl_swap(void)
{
    static unsigned frames, total, samples, slow, sum, previous_draws, previous_verts;
    static uint64_t start, last;
    __real_pgl_swap();
    uint64_t now = pin_time_us();
    if (!pglb_presented || pgl_stats.dropped) {
        pin_log("QBENCH invalid dropped=%u presented=%d", pgl_stats.dropped, pglb_presented);
        pin_exit(2);
    }
    if (!cls.timedemo || cls.signon != SIGNONS) {
        if (++total > 240 || frames) {
            pin_log("QBENCH invalid demo state %d signon %d", cls.timedemo, cls.signon);
            pin_exit(3);
        }
        return;
    }
    if (++frames < WARM) return;
    if (frames == WARM) {
        clocks();
        start = last = now;
        previous_draws = pgl_stats.draws;
        previous_verts = pgl_stats.verts;
        pin_log("QBENCH start %s %dx%d demo1", BENCH_NAME, pgl_width(), pgl_height());
        return;
    }
    duration[samples] = (unsigned)(now - last);
    if (commits != 1 || !submits || !active_us) {
        pin_log("QBENCH invalid sample commits %u jobs %u", commits, submits);
        pin_exit(5);
    }
    if (samples % 30 == 29) clocks();
    work[samples] = active_us;
    wait_total += wait_us;
    submit_total += submits;
    sum += work[samples];
    int late = now - last > 25000;
    slow += late;
    if (submits > 1) {
        extra++;
        extra_slow += late;
        extra_updates += !!bench_updates;
    }
    if (bench_updates) {
        updates++;
        update_slow += late;
    }
    last = now;
    if (++samples < SAMPLES) return;

    qsort(work, SAMPLES, sizeof *work, compare);
    qsort(duration, SAMPLES, sizeof *duration, compare);
    pin_log("QBENCH %s frames %u elapsed_us %u slow %u", BENCH_NAME, samples,
            (unsigned)(now - start), slow);
    pin_log("QBENCH work_us mean %u median %u p95 %u", sum / SAMPLES, work[SAMPLES/2], work[SAMPLES*95/100-1]);
    pin_log("QBENCH interval_us p50 %u p95 %u max %u", duration[SAMPLES/2], duration[SAMPLES*95/100-1], duration[SAMPLES-1]);
    pin_log("QBENCH multi %u late %u updated %u", extra, extra_slow, extra_updates);
    pin_log("QBENCH changed after draw %u late %u", updates, update_slow);
    pin_log("QBENCH wait_us %u jobs %u", wait_total / SAMPLES, submit_total);
    pin_log("QBENCH arm %u..%u gpu %u..%u flags %x", arm_min, arm_max, gpu_min, gpu_max, throttle);
    pin_log("QBENCH draws %u verts %u dropped %u", pgl_stats.draws - previous_draws,
            pgl_stats.verts - previous_verts, pgl_stats.dropped);
    // Leave the same image up for a screenshot after instrumentation has stopped.
    for (unsigned i = 0; i < 120; ++i) { pin_yield(); pin_sleep_us(50000); }
    pgl_shutdown();
    pin_exit(0);
}
