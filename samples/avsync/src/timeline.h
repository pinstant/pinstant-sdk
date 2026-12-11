/* Synthetic A/V timing and PCM producer; SPDX-License-Identifier: MIT */
#ifndef AVSYNC_TIMELINE_H
#define AVSYNC_TIMELINE_H
#include <stdint.h>
#define AV_RATE 48000u
#define AV_FPS 30u
#define AV_CHUNK 480u
#define AV_TARGET_BYTES (AV_RATE * 4u * 80u / 1000u)
struct av_frame {
    uint64_t index;
    int64_t pts_us, audio_us;
    uint64_t observed_us;
    int flash;
    int32_t offset_us;
};
struct av_sync {
    uint64_t shown, dropped, late, reanchors, last_index, last_mixed, last_now, anchor_now;
    int64_t audio_us, anchor_audio, drift_us, max_abs_drift_us, present_skew_us, max_late_us;
    int have_frame, anchored, needs_anchor;
};
struct av_audio {
    uint64_t generated_frames, accepted_frames, short_writes;
    uint32_t offset, bytes;
    int16_t pcm[AV_CHUNK * 2];
};
void av_init(struct av_sync *);
void av_reanchor(struct av_sync *);
/* mixed frames are OS source frames mixed ahead, NOT measured HDMI play-out.
 * offset shifts video PTS. Return1 for a new30fps frame,0 for hold,-1 for bounds. */
int av_tick(struct av_sync *, uint64_t now, uint64_t mixed, int playing, int32_t offset_us,
            struct av_frame *);
int av_presented(struct av_sync *, const struct av_frame *, uint64_t commit_us);
void av_generate(int16_t *stereo, uint64_t first, uint32_t frames);
/* A bounded producer retaining every partially accepted PCM suffix. */
int av_feed(struct av_audio *, int64_t (*write)(void *, const void *, uint32_t), int64_t (*queued)(void *),
            void *);
#endif
