/* Stereo S16 output retained across OS backpressure. SPDX-License-Identifier: MIT */
#ifndef PORT_STREAM_OUTPUT_H
#define PORT_STREAM_OUTPUT_H
#include <pinstant/pin_audio.h>
#include <string.h>
#define PORT_PCM_FRAMES 8192u
struct port_stream { pin_voice_t voice; unsigned frames; int16_t pcm[PORT_PCM_FRAMES * 2]; };
static void port_stream_close(struct port_stream *s)
{
    if (s->voice >= 0) pin_voice_destroy(s->voice);
    s->voice = PIN_E_NOSYS; s->frames = 0;
}
static int port_stream_open(struct port_stream *s, unsigned rate)
{
    struct pin_audio_fmt f = { .rate = rate, .channels = 2, .format = PIN_AUDIO_S16 };
    s->frames = 0;
    s->voice = pin_stream_create(&f, 100, 40, PIN_STREAM_RESUME);
    return s->voice >= 0;
}
static int port_stream_flush(struct port_stream *s)
{
    if (s->voice < 0) return 0;
    if (!s->frames) return 1;
    unsigned bytes = s->frames * 4;
    int64_t n = pin_stream_write(s->voice, s->pcm, bytes);
    if (n == 0 || n == PIN_E_AGAIN) return 1;
    if (n < 0 || (uint64_t)n > bytes || n % 4) { port_stream_close(s); return 0; }
    s->frames -= (unsigned)n / 4;
    memmove(s->pcm, s->pcm + n / 2, s->frames * 4);
    return 1;
}
/* Returns complete frames retained, never silently advances past unwritten PCM. */
static unsigned port_stream_append(struct port_stream *s, const int16_t *pcm, unsigned frames)
{
    if (s->voice < 0) return 0;
    unsigned room = PORT_PCM_FRAMES - s->frames;
    if (frames > room) frames = room;
    memcpy(s->pcm + s->frames * 2, pcm, frames * 4); s->frames += frames;
    return frames;
}
static int port_stream_queued(struct port_stream *s)
{
    if (s->voice < 0) return -1;
    int64_t n = pin_stream_queued(s->voice);
    if (n < 0 || n % 4 || n / 4 > 0x7fffffff - s->frames) { port_stream_close(s); return -1; }
    return (int)(n / 4 + s->frames);
}
#endif
