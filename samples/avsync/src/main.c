/* Original synthetic A/V timestamp sample; SPDX-License-Identifier: MIT */
#include "timeline.h"
#include <pinstant/pin.h>
#include <pinstant/pin_audio.h>
#include <stdio.h>
#include <string.h>
#define WIDTH 640
#define HEIGHT 360
static int64_t audio_write(void *u, const void *data, uint32_t bytes) {
    return pin_stream_write(*(pin_voice_t *)u, data, bytes);
}
static int64_t audio_queued(void *u) {
    return pin_stream_queued(*(pin_voice_t *)u);
}
static int pressed(int key, int pad) {
    if (pin_key_pressed(key))
        return 1;
    for (int i = 0; i < PIN_PAD_SLOTS; i++)
        if (pin_pad_pressed(i, pad))
            return 1;
    return 0;
}
static pin_voice_t start_audio(struct av_audio *audio, struct av_sync *sync) {
    struct pin_audio_fmt format = {.rate = AV_RATE, .channels = 2, .format = PIN_AUDIO_S16};
    pin_voice_t h = pin_stream_create(&format, 250, 35, PIN_STREAM_RESUME);
    if (h >= 0) {
        memset(audio, 0, sizeof *audio);
        av_init(sync);
    }
    return h;
}
/* Unlike the void convenience present helper, this records the actual
 * display_commit result and timestamp after its vblank wait. */
static int present(struct pin_fb *fb) {
    const struct pin_abi *a = pin_abi();
    struct pin_bo *b = &fb->bo[fb->cur];
    pin_cache_clean(b->map, (size_t)b->size);
    struct pin_plane plane = {0};
    plane.bo_handle = b->handle;
    plane.format = PIN_FMT_XRGB8888;
    plane.pitch = (uint32_t)fb->pitch * 4;
    plane.src_w = WIDTH;
    plane.src_h = HEIGHT;
    plane.alpha = 255;
    plane.filter = PIN_FILTER_SMOOTH;
    int r = a->display_commit(&plane, 1, PIN_COMMIT_WAIT);
    if (r >= 0) {
        fb->cur ^= 1;
        fb->pixels = fb->bo[fb->cur].map;
    }
    return r;
}
static void pattern(struct pin_fb *fb, const struct av_frame *frame, int active) {
    if (active && frame->flash) {
        pin_fb_rect(fb, 8, 110, 624, 160, PIN_RGB(255, 255, 255));
        return;
    }
    static const uint32_t colors[] = {0xff3055b0, 0xff30a070, 0xffb07830, 0xffa03c68};
    for (int i = 0; i < 4; i++)
        pin_fb_rect(fb, 8 + i * 156, 110, 156, 160, colors[i]);
    int x = 8 + (int)(frame->index % AV_FPS) * 20;
    pin_fb_rect(fb, x, 110, 8, 160, PIN_RGB(245, 245, 245));
}
int pin_main(int argc, char **argv) {
    (void)argc;
    (void)argv;
    const struct pin_abi *a = pin_abi();
    if (!a || !PIN_ABI_HAS(a, display_commit) || !a->display_commit)
        return 1;
    struct pin_fb fb;
    if (pin_fb_init(&fb, WIDTH, HEIGHT) < 0) {
        pin_log("avsync: framebuffer unavailable");
        return 1;
    }
    struct av_sync sync;
    av_init(&sync);
    struct av_audio audio = {0};
    struct av_frame frame = {0};
    pin_voice_t voice = -1;
    int paused = 0, recovering = 0, failed = 0;
    uint64_t recovery_frame = 0;
    uint32_t underruns = 0;
    int32_t offset = 0;
    uint64_t last_log = pin_time_us();
    char status[96] = "Silent. Enter / A starts the synthetic pulse.";
    while (!pin_quit_requested()) {
        pin_input_update();
        if (pin_quit_requested() || pin_key_pressed(PIN_KEY_ESCAPE))
            break;
        if (pressed(PIN_KEY_ENTER, PIN_PAD_A) || pin_key_pressed(PIN_KEY_SPACE)) {
            int r = 0;
            if (voice < 0) {
                voice = start_audio(&audio, &sync);
                r = voice < 0 ? voice : 0;
                paused = recovering = 0;
                underruns = 0;
            } else {
                paused = !paused;
                r = paused ? pin_voice_pause(voice) : pin_voice_resume(voice);
                av_reanchor(&sync);
            }
            if (r < 0) {
                if (voice >= 0) {
                    pin_voice_destroy(voice);
                    voice = -1;
                }
                paused = 0;
                snprintf(status, sizeof status, "Handle audio unavailable (%d). Enter retries.", r);
                failed = 1;
            } else
                snprintf(status, sizeof status,
                         paused ? "Paused" : "Playing synthetic33ms pulses at one-second PTS.");
        }
        if (pin_key_pressed(PIN_KEY_R)) {
            if (voice >= 0) {
                pin_voice_destroy(voice);
                voice = -1;
            }
            memset(&audio, 0, sizeof audio);
            av_init(&sync);
            frame = (struct av_frame){0};
            paused = recovering = 0;
            underruns = 0;
            snprintf(status, sizeof status, "Timeline reset. Enter / A starts.");
        }
        if (pin_key_pressed(PIN_KEY_LEFT) && offset > -100000)
            offset -= 5000;
        if (pin_key_pressed(PIN_KEY_RIGHT) && offset < 100000)
            offset += 5000;
        if (pin_key_pressed(PIN_KEY_L))
            pin_sleep_us(120000); // deliberate diagnostic stall, not decoder workload
        int overlay = pin_paused() || pin_suspending();
        if (voice >= 0 && !paused && !overlay) {
            int r = av_feed(&audio, audio_write, audio_queued, &voice);
            if (r < 0) {
                pin_log("avsync: producer error%d", r);
                snprintf(status, sizeof status, "Audio write failed (%d). Enter retries.", r);
                pin_voice_destroy(voice);
                voice = -1;
                failed = 1;
            }
        }
        struct pin_voice_state state = {0};
        if (voice >= 0) {
            int r = pin_voice_state(voice, &state);
            if (r < 0) {
                snprintf(status, sizeof status, "Audio state failed (%d). Enter retries.", r);
                pin_voice_destroy(voice);
                voice = -1;
                failed = 1;
            } else {
                if (state.underruns != underruns) {
                    underruns = state.underruns;
                    recovering = 1;
                    recovery_frame = state.frames_played;
                }
                if (recovering && state.frames_played > recovery_frame) {
                    recovering = 0;
                    av_reanchor(&sync);
                }
            }
        }
        int playing = voice >= 0 && !paused && !overlay && !recovering && state.state == PIN_VSTATE_PLAYING &&
                      state.frames_played > 0;
        uint64_t observed = pin_time_us();
        int selected = av_tick(&sync, observed, state.frames_played, playing, offset, &frame);
        if (selected < 0) {
            snprintf(status, sizeof status, "Timestamp bounds rejected; reset required.");
            failed = 1;
        }
        pin_fb_clear(&fb, PIN_RGB(14, 19, 29));
        pattern(&fb, &frame, sync.have_frame);
        uint32_t white = PIN_RGB(235, 240, 248), gray = PIN_RGB(170, 184, 205);
        pin_fb_text(&fb, 8, 8, 2, white, "Synthetic A/V sync");
        pin_fb_text(&fb, 8, 30, 1, gray, "Enter/A pause-start | R reset | L 120ms stall | Esc exit");
        pin_fb_text(&fb, 8, 46, 1, white, status);
        pin_fb_printf(&fb, 8, 64, 1, white, "Audio mixed estimate %lld us | Video PTS %lld us",
                      (long long)sync.audio_us, (long long)frame.pts_us);
        pin_fb_printf(&fb, 8, 80, 1, gray, "shown %llu | dropped %llu | late %llu | anchors %llu",
                      (unsigned long long)sync.shown, (unsigned long long)sync.dropped,
                      (unsigned long long)sync.late, (unsigned long long)sync.reanchors);
        pin_fb_printf(&fb, 8, 96, 1, gray, "wall drift %lld us | max abs %lld us", (long long)sync.drift_us,
                      (long long)sync.max_abs_drift_us);
        pin_fb_text(&fb, 8, 286, 1, white, "Mixer clock estimate; physical HDMI latency is unmeasured.");
        pin_fb_printf(&fb, 8, 302, 1, gray, "Left/Right: video PTS offset %d ms | present skew %lld us",
                      offset / 1000, (long long)sync.present_skew_us);
        pin_fb_printf(&fb, 8, 318, 1, gray, "accepted %llu frames | partial writes %llu | underruns %u",
                      (unsigned long long)audio.accepted_frames, (unsigned long long)audio.short_writes,
                      underruns);
        pin_fb_text(&fb, 8, 338, 1, gray, "Original patterns/tones only. No video decode performance claim.");
        int result = present(&fb);
        uint64_t committed = pin_time_us();
        if (result < 0) {
            pin_log("avsync: display_commit failed%d", result);
            failed = 1;
            break;
        }
        if (selected == 1 && av_presented(&sync, &frame, committed) < 0) {
            failed = 1;
            break;
        }
        if (committed < last_log || committed - last_log >= 1000000) {
            pin_log("avsync: mixed_est_us%lld video_pts_us%lld skew_us%lld drift_us%lld late%llu dropped%llu "
                    "anchors%llu short%llu underruns%u",
                    (long long)sync.audio_us, (long long)frame.pts_us, (long long)sync.present_skew_us,
                    (long long)sync.drift_us, (unsigned long long)sync.late, (unsigned long long)sync.dropped,
                    (unsigned long long)sync.reanchors, (unsigned long long)audio.short_writes, underruns);
            last_log = committed;
        }
    }
    if (voice >= 0)
        pin_voice_destroy(voice);
    if (a->display_commit(NULL, 0, PIN_COMMIT_WAIT) < 0)
        failed = 1;
    pin_fb_free(&fb);
    return failed ? 1 : 0;
}
