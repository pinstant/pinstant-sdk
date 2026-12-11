/* Synthetic clock scheduler and soft-edged triangle pulse, no media assets.
 * SPDX-License-Identifier: MIT */
#include "timeline.h"
#include <limits.h>
#include <string.h>
void av_init(struct av_sync *s) {
    memset(s, 0, sizeof *s);
    s->needs_anchor = 1;
}
void av_reanchor(struct av_sync *s) {
    s->needs_anchor = 1;
}
static int frame_time(uint64_t frame, int64_t *out) {
    uint64_t whole = frame / AV_RATE;
    if (whole > (uint64_t)(INT64_MAX - 999999) / 1000000)
        return -1;
    *out = (int64_t)(whole * 1000000 + (frame % AV_RATE) * 1000000 / AV_RATE);
    return 0;
}
int av_tick(struct av_sync *s, uint64_t now, uint64_t mixed, int playing, int32_t offset,
            struct av_frame *f) {
    int64_t audio;
    if (!s || !f || offset < -100000 || offset > 100000 || frame_time(mixed, &audio))
        return -1;
    if (s->anchored && (now < s->last_now || now - s->last_now > 250000))
        s->needs_anchor = 1;
    if (mixed < s->last_mixed) {
        s->needs_anchor = 1;
        s->have_frame = 0;
    }
    s->last_now = now;
    s->last_mixed = mixed;
    s->audio_us = audio;
    if (!playing) {
        s->needs_anchor = 1;
        return 0;
    }
    if (s->needs_anchor) {
        if (s->anchored)
            s->reanchors++;
        s->anchor_now = now;
        s->anchor_audio = audio;
        s->anchored = 1;
        s->needs_anchor = 0;
    }
    uint64_t elapsed = now - s->anchor_now;
    if (elapsed > (uint64_t)INT64_MAX)
        return -1;
    /* Difference of elapsed intervals avoids overflow from a long boot time. */
    s->drift_us = (audio - s->anchor_audio) - (int64_t)elapsed;
    int64_t magnitude = s->drift_us < 0 ? -s->drift_us : s->drift_us;
    if (magnitude > s->max_abs_drift_us)
        s->max_abs_drift_us = magnitude;
    if (offset > 0 && audio > INT64_MAX - offset)
        return -1;
    /* Keep the rational sample phase until frame selection. Converting to
     * truncated microseconds first would delay exact30fps boundaries by one
     * display refresh (1600 samples ->33333us ->frame0 instead of frame1). */
    uint64_t seconds = mixed / AV_RATE;
    int64_t phase = (int64_t)(mixed % AV_RATE) * 1000000 + (int64_t)offset * AV_RATE;
    if (phase < 0) {
        if (seconds) {
            seconds--;
            phase += (int64_t)AV_RATE * 1000000;
        } else
            phase = 0;
    }
    if (phase >= (int64_t)AV_RATE * 1000000) {
        seconds++;
        phase -= (int64_t)AV_RATE * 1000000;
    }
    uint64_t index = seconds * AV_FPS + (uint64_t)phase * AV_FPS / ((uint64_t)AV_RATE * 1000000);
    if (s->have_frame && index <= s->last_index)
        return 0;
    if (s->have_frame && index > s->last_index + 1)
        s->dropped += index - s->last_index - 1;
    s->have_frame = 1;
    s->last_index = index;
    s->shown++;
    *f = (struct av_frame){index,
                           (int64_t)((index / AV_FPS) * 1000000 + (index % AV_FPS) * 1000000 / AV_FPS),
                           audio,
                           now,
                           index % AV_FPS == 0,
                           offset};
    return 1;
}
int av_presented(struct av_sync *s, const struct av_frame *f, uint64_t commit) {
    if (!s || !f || f->pts_us < 0 || f->audio_us < 0 || f->offset_us < -100000 || f->offset_us > 100000)
        return -1;
    if (commit < f->observed_us || commit - f->observed_us > 250000) {
        av_reanchor(s);
        return 0;
    }
    int64_t delta = (int64_t)(commit - f->observed_us);
    if (f->audio_us > INT64_MAX - delta)
        return -1;
    s->present_skew_us = f->pts_us - (f->audio_us + delta);
    int64_t late = -s->present_skew_us + f->offset_us; // calibrated deadline; skew itself stays observable
    if (late > 33334) {
        s->late++;
        if (late > s->max_late_us)
            s->max_late_us = late;
    }
    return 0;
}
void av_generate(int16_t *pcm, uint64_t first, uint32_t frames) {
    for (uint32_t i = 0; i < frames; i++) {
        uint32_t at = (uint32_t)((first % AV_RATE + i) % AV_RATE);
        int32_t sample = 0;
        /* One33.333ms880Hz pulse per second, with5ms fades. The visible flash
         * occupies frame0 of the same exact one-second30fps timestamp cycle. */
        if (at < 1600) {
            int32_t phase = (int32_t)((uint64_t)at * 880 % AV_RATE);
            int32_t triangle =
                phase < 24000 ? -32767 + phase * 65534 / 24000 : 32767 - (phase - 24000) * 65534 / 24000;
            int32_t envelope = at < 240 ? (int32_t)at : at >= 1360 ? 1600 - (int32_t)at : 240;
            sample = (int32_t)((int64_t)triangle * 4000 * envelope / (32768 * 240));
        }
        pcm[2 * i] = pcm[2 * i + 1] = (int16_t)sample;
    }
}
int av_feed(struct av_audio *a, int64_t (*write)(void *, const void *, uint32_t), int64_t (*queued)(void *),
            void *u) {
    if (!a || !write || !queued || a->bytes > sizeof a->pcm || a->offset > a->bytes || a->offset % 4 ||
        a->bytes % 4)
        return -1;
    for (unsigned work = 0; work < 16; work++) {
        int64_t q = queued(u);
        if (q < 0)
            return (int)q;
        if (q >= AV_TARGET_BYTES)
            return 0;
        if (!a->bytes) {
            av_generate(a->pcm, a->generated_frames, AV_CHUNK);
            a->generated_frames += AV_CHUNK;
            a->offset = 0;
            a->bytes = sizeof a->pcm;
        }
        uint32_t left = a->bytes - a->offset;
        int64_t n = write(u, (const uint8_t *)a->pcm + a->offset, left);
        if (n < 0)
            return (int)n;
        if ((uint64_t)n > left || n % 4)
            return -1;
        if ((uint64_t)n < left)
            a->short_writes++;
        a->offset += (uint32_t)n;
        a->accepted_frames += (uint64_t)n / 4;
        if (a->offset == a->bytes)
            a->bytes = a->offset = 0;
        if (!n)
            return 0;
    }
    return 0;
}
