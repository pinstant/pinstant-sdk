/* Run the production sample plus real libpin framebuffer/audio wrappers against
 * deterministic fake display/audio devices. No sound or hardware. MIT. */
#include "timeline.h"
#include <assert.h>
#include <pinstant/pin.h>
#include <pinstant/pin_audio.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
int pin_main(int, char **);
static struct pin_abi abi;
const struct pin_abi *__pin_abi = &abi;
static struct {
    void *bo[2];
    uint64_t now, remainder;
    unsigned frame, limit, fail_display, audio_unavailable;
    unsigned created, destroyed, cleans, presents, white, colored, writes, partial, logs, bound;
    pin_voice_t handle;
    const unsigned char *ring;
    uint32_t ring_bytes, queued;
    uint64_t accepted, mixed;
    uint32_t underruns;
    int priming, paused;
} host;
static int overlay(void) {
    return host.frame >= 60 && host.frame < 66;
}
static void advance(uint64_t us) {
    host.now += us;
    if (host.handle >= 0 && !host.paused && !overlay()) {
        if (host.priming && host.queued >= 35 * 48 * 4)
            host.priming = 0;
        if (!host.priming) {
            uint64_t scaled = us * AV_RATE + host.remainder;
            uint64_t frames = scaled / 1000000;
            host.remainder = scaled % 1000000;
            uint32_t available = host.queued / 4;
            if (frames > available) {
                frames = available;
                host.underruns++;
                host.priming = 1;
            }
            host.mixed += frames;
            host.queued -= (uint32_t)frames * 4;
        }
    }
}
uint64_t pin_time_us(void) {
    return host.now;
}
void pin_sleep_us(uint64_t us) {
    advance(us);
}
void pin_yield(void) {}
void pin_input_update(void) {}
int pin_key_pressed(int key) {
    return (key == PIN_KEY_ENTER && (host.frame == 5 || host.frame == 185)) ||
           (key == PIN_KEY_SPACE && (host.frame == 90 || host.frame == 100)) ||
           (key == PIN_KEY_L && host.frame == 130) || (key == PIN_KEY_R && host.frame == 180) ||
           (key == PIN_KEY_RIGHT && host.frame == 150) || (key == PIN_KEY_LEFT && host.frame == 160);
}
int pin_pad_pressed(int slot, int key) {
    (void)slot;
    (void)key;
    return 0;
}
int pin_quit_requested(void) {
    return host.frame >= host.limit;
}
int pin_paused(void) {
    return overlay();
}
int pin_suspending(void) {
    return 0;
}
void pin_log(const char *fmt, ...) {
    char text[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(text, sizeof text, fmt, ap);
    va_end(ap);
    host.logs++;
}
void pin_cache_clean(const void *p, size_t n) {
    assert(p && n);
    assert((p == host.bo[0] || p == host.bo[1]) && n == 640 * 360 * 4);
    host.cleans++;
}
static int create_bo(uint64_t n, uint32_t flags, struct pin_bo *out) {
    for (unsigned i = 0; i < 2; i++)
        if (!host.bo[i]) {
            host.bo[i] = calloc(1, (size_t)n);
            assert(host.bo[i]);
            *out = (struct pin_bo){.handle = i + 1, .size = n, .map = host.bo[i], .flags = flags};
            return 0;
        }
    return PIN_E_NOMEM;
}
static int free_bo(uint32_t h) {
    assert(h >= 1 && h <= 2 && host.bo[h - 1]);
    assert(!host.bound);
    free(host.bo[h - 1]);
    host.bo[h - 1] = 0;
    return 0;
}
static int display(const struct pin_plane *p, uint32_t n, uint32_t flags) {
    assert(flags == PIN_COMMIT_WAIT);
    if (!n) {
        assert(!p);
        host.bound = 0;
        return 0;
    }
    assert(n == 1 && p && p->format == PIN_FMT_XRGB8888 && p->src_w == 640 && p->src_h == 360 &&
           p->pitch == 2560 && p->alpha == 255);
    assert(p->bo_handle >= 1 && p->bo_handle <= 2 && host.bo[p->bo_handle - 1] && host.cleans);
    if (host.frame < 5)
        assert(host.handle < 0 && !host.created && !host.writes);
    uint32_t pixel = ((uint32_t *)host.bo[p->bo_handle - 1])[180 * 640 + 320];
    if (pixel == 0xffffffffu)
        host.white++;
    else
        host.colored++;
    if (host.fail_display && host.frame == host.fail_display)
        return PIN_E_IO;
    host.bound = p->bo_handle;
    host.presents++;
    host.frame++;
    advance(host.frame % 3 == 0 ? 16666 : 16667);
    return 0;
}
static pin_voice_t create_stream(const struct pin_stream_cfg *c) {
    if (host.audio_unavailable)
        return PIN_E_NOSYS;
    assert(host.handle < 0 && c->fmt.rate == AV_RATE && c->fmt.channels == 2 &&
           c->fmt.format == PIN_AUDIO_S16 && c->flags == PIN_STREAM_RESUME && c->low_water_ms == 35);
    assert(c->ring && c->ring_bytes == 48000);
    host.handle = 2048 + (pin_voice_t)host.created++;
    host.ring = (const unsigned char *)(uintptr_t)c->ring;
    host.ring_bytes = c->ring_bytes;
    host.queued = 0;
    host.mixed = host.accepted = host.remainder = 0;
    host.priming = 1;
    host.paused = 0;
    host.underruns = 0;
    return host.handle;
}
static int destroy_stream(pin_voice_t h) {
    assert(h == host.handle);
    host.handle = -1;
    host.ring = 0;
    host.destroyed++;
    return 0;
}
static int64_t write_stream(pin_voice_t h, const void *data, uint32_t bytes) {
    assert(h == host.handle && bytes % 4 == 0);
    host.writes++;
    if (host.writes % 17 == 0) {
        host.partial++;
        return 0;
    }
    uint32_t room = host.ring_bytes - host.queued;
    if (bytes > room)
        bytes = room;
    if (host.writes < 20 && bytes > 452) {
        bytes = 452;
        host.partial++;
    }
    const int16_t *input = data;
    int16_t want[2];
    for (unsigned i = 0; i < bytes / 4; i++) {
        av_generate(want, host.accepted + i, 1);
        assert(input[2 * i] == want[0] && input[2 * i + 1] == want[1]);
    }
    host.accepted += bytes / 4;
    host.queued += bytes;
    return bytes;
}
static int64_t queue_stream(pin_voice_t h) {
    assert(h == host.handle);
    return host.queued;
}
static int voice_state(pin_voice_t h, struct pin_voice_state *out) {
    assert(h == host.handle);
    *out = (struct pin_voice_state){.state = host.paused    ? PIN_VSTATE_PAUSED
                                             : host.priming ? PIN_VSTATE_STARTING
                                                            : PIN_VSTATE_PLAYING,
                                    .queued_bytes = host.queued,
                                    .frames_played = host.mixed,
                                    .underruns = host.underruns};
    return 0;
}
static int voice_ctl(pin_voice_t h, uint32_t op, int32_t value, uint32_t ramp) {
    (void)value;
    (void)ramp;
    assert(h == host.handle);
    if (op == PIN_VOICE_OP_PAUSE)
        host.paused = 1;
    else if (op == PIN_VOICE_OP_RESUME)
        host.paused = 0;
    else
        assert(0);
    return 0;
}
static void setup(void) {
    assert(!host.bo[0] && !host.bo[1]);
    memset(&host, 0, sizeof host);
    host.handle = -1;
    host.limit = 240;
    host.now = 1000000;
    abi = (struct pin_abi){.size = sizeof abi,
                           .gpu_bo_create = create_bo,
                           .gpu_bo_free = free_bo,
                           .display_commit = display,
                           .audio_stream_create = create_stream,
                           .audio_stream_write = write_stream,
                           .audio_stream_queued = queue_stream,
                           .audio_voice_destroy = destroy_stream,
                           .audio_voice_state = voice_state,
                           .audio_voice_ctl = voice_ctl};
}
int main(void) {
    setup();
    assert(pin_main(0, 0) == 0);
    assert(host.created == 2 && host.destroyed == 2 && host.white && host.colored && host.partial &&
           host.logs && host.presents == 240 && !host.bo[0] && !host.bo[1]);
    setup();
    host.fail_display = 10;
    assert(pin_main(0, 0) == 1 && host.created == host.destroyed && !host.bo[0] && !host.bo[1]);
    setup();
    host.audio_unavailable = 1;
    host.limit = 20;
    assert(pin_main(0, 0) == 1 && host.created == 0 && host.destroyed == 0 && !host.bo[0] && !host.bo[1]);
    puts("A/V sample device tour: real libpin wrappers, display planes, silent start, PCM prefixes, "
         "controls/overlay/stall/reset and error cleanup passed");
    return 0;
}
