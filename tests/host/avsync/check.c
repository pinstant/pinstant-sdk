/* Deterministic scheduling, discontinuity and exact producer checks. MIT. */
#include "timeline.h"
#include <assert.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static unsigned char accepted[192000];
static uint32_t used, calls;
static int mode;
static int64_t write_pcm(void *u, const void *p, uint32_t bytes) {
    (void)u;
    calls++;
    if (mode == 1)
        return 0;
    if (mode == 2)
        return -7;
    if (mode == 3)
        return 1;
    if (calls % 3 == 2)
        return 0;
    if (bytes > 28)
        bytes = 28;
    assert(used + bytes <= sizeof accepted);
    memcpy(accepted + used, p, bytes);
    used += bytes;
    return bytes;
}
static int64_t queued(void *u) {
    (void)u;
    return 0;
}
int main(void) {
    struct av_sync s;
    struct av_frame f = {0};
    av_init(&s);
    for (unsigned i = 0; i < 60; i++) {
        uint64_t now = (uint64_t)i * 1000000 / 60;
        int r = av_tick(&s, now, (uint64_t)i * 800, 1, 0, &f);
        if (r == 1) {
            assert(f.index == i / 2);
            assert(!av_presented(&s, &f, now + 1000));
        }
    }
    assert(s.shown == 30 && !s.dropped && !s.late && s.drift_us == 0);
    assert(s.present_skew_us == -1000);
    av_init(&s);
    for (unsigned i = 0; i <= 600; i++) {
        uint64_t now = (uint64_t)i * 1000000 / 60;
        uint64_t mixed = now * 48 * 1001 / 1000000;
        assert(av_tick(&s, now, mixed, 1, 0, &f) >= 0);
    }
    assert(s.drift_us >= 9970 && s.drift_us <= 10000);
    av_init(&s);
    assert(av_tick(&s, 0, 0, 1, 0, &f) == 1);
    assert(av_tick(&s, 100000, 4800, 1, 0, &f) == 1 && f.index == 3 && s.dropped == 2);
    assert(!av_presented(&s, &f, 150000) && s.late == 1 && s.max_late_us == 50000);
    assert(av_tick(&s, 200000, 9600, 0, 0, &f) == 0);
    assert(av_tick(&s, 2200000, 9600, 1, 0, &f) == 1 && s.reanchors == 1 && s.drift_us == 0 && f.index == 6);
    assert(av_tick(&s, 1000, 9600, 1, 0, &f) == 0 && s.reanchors == 2 &&
           s.drift_us == 0); // reboot/suspend clock discontinuity
    assert(av_tick(&s, 2000, 0, 1, 0, &f) == 1 && f.index == 0 && s.reanchors == 3);
    assert(av_tick(&s, 3000, 0, 1, -5000, &f) == 0);
    assert(av_tick(&s, 4000, UINT64_MAX, 1, 0, &f) == -1);
    assert(av_tick(&s, 4000, 0, 1, 100001, &f) == -1);
    av_init(&s);
    assert(av_tick(&s, 100000, 4800, 1, -50000, &f) == 1);
    assert(!av_presented(&s, &f, 101000) && !s.late);
    av_init(&s);
    assert(av_tick(&s, 100000, 4800, 1, 50000, &f) == 1);
    assert(!av_presented(&s, &f, 101000) && !s.late);
    static int16_t reference[48000 * 2], chunked[48000 * 2];
    av_generate(reference, 0, 48000);
    for (unsigned at = 0; at < 48000; at += AV_CHUNK)
        av_generate(chunked + 2 * at, at, AV_CHUNK);
    assert(!memcmp(reference, chunked, sizeof reference));
    assert(!reference[0] && reference[480] && reference[2 * 1600] == 0);
    for (unsigned i = 0; i < 48000; i++) {
        assert(reference[i * 2] == reference[i * 2 + 1]);
        assert(abs(reference[i * 2]) <= 4000);
        if (i >= 1600)
            assert(!reference[i * 2]);
    }
    struct av_audio a = {0};
    while (a.accepted_frames < 4800) {
        unsigned before = calls;
        assert(!av_feed(&a, write_pcm, queued, 0));
        assert(calls - before <= 16);
    }
    assert(!memcmp(accepted, reference, used));
    uint64_t generated = a.generated_frames, frames = a.accepted_frames;
    uint32_t offset = a.offset;
    mode = 1;
    unsigned before = calls;
    assert(!av_feed(&a, write_pcm, queued, 0) && calls == before + 1 && a.generated_frames == generated &&
           a.accepted_frames == frames && a.offset == offset);
    mode = 2;
    assert(av_feed(&a, write_pcm, queued, 0) == -7);
    mode = 3;
    assert(av_feed(&a, write_pcm, queued, 0) == -1);
    puts("A/V timeline: rational30/60Hz,1000ppm drift, dropped/late frames, pause/reboot anchors, bounded "
         "exact PCM partial writes and pulse alignment passed");
    return 0;
}
