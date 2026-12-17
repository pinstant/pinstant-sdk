/* Minimal deterministic OS voice/stream sink, used with real libpin/audio.c.
 * Captures actual OPL/SFX PCM; it is not a substitute for kernel/hardware tests.
 * Copyright (C) 2026 The Pinstant authors. GPL-2.0-or-later. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "audio_host.h"
#define NSOUND 256
#define NVOICE 32
#define RATE 44100
static struct { int used; const uint8_t *data; unsigned bytes; struct pin_audio_fmt fmt; } sounds[NSOUND];
static struct host_voice {
    int used, stream, paused, ended, state;
    const uint8_t *data;
    unsigned bytes, read, write, queued, flags;
    struct pin_audio_fmt fmt;
    int volume, pan; unsigned pitch;
    double position;
    uint64_t played;
} voices[NVOICE];
static FILE *wave;
static uint64_t frames, time_remainder, music_frames, effect_frames;
static unsigned peak, short_bytes, again_every, write_calls;
static int overlay;
static void le32(FILE *f, uint32_t v)
{ for (int i = 0; i < 4; i++) fputc((int)(v >> (i * 8)) & 255, f); }
static void header(void)
{
    rewind(wave); fwrite("RIFF", 1, 4, wave); le32(wave, 36 + (uint32_t)frames * 4);
    fwrite("WAVEfmt ", 1, 8, wave); le32(wave, 16); le32(wave, 0x00020001); le32(wave, RATE);
    le32(wave, RATE * 4); le32(wave, 0x00100004); fwrite("data", 1, 4, wave); le32(wave, (uint32_t)frames * 4);
}
static struct host_voice *get(int h) { return h >= 1000 && h < 1000 + NVOICE && voices[h - 1000].used ? &voices[h - 1000] : NULL; }
static int alloc(void)
{ for (int i = 0; i < NVOICE; i++) if (!voices[i].used) { memset(&voices[i], 0, sizeof voices[i]); voices[i].used = 1; return 1000 + i; } return PIN_E_NOMEM; }
static int sound_load(const void *p, uint32_t bytes, const struct pin_audio_fmt *fmt)
{
    if (!p || !bytes || !fmt || !fmt->rate || fmt->channels < 1 || fmt->channels > 2 ||
        (fmt->format != PIN_AUDIO_S16 && fmt->format != PIN_AUDIO_U8)) return PIN_E_INVAL;
    for (int i = 0; i < NSOUND; i++) if (!sounds[i].used) {
        sounds[i].used = 1; sounds[i].data = p; sounds[i].bytes = bytes; sounds[i].fmt = *fmt; return i + 1;
    }
    return PIN_E_NOMEM;
}
static int sound_free(int h)
{
    if (h < 1 || h > NSOUND || !sounds[h - 1].used) return PIN_E_NOENT;
    for (int i = 0; i < NVOICE; i++) if (voices[i].used && !voices[i].stream && voices[i].data == sounds[h - 1].data) voices[i].used = 0;
    sounds[h - 1].used = 0; return 0;
}
static void config(struct host_voice *v, const struct pin_voice_cfg *cfg)
{ v->volume = cfg && cfg->volume ? cfg->volume : 65536; v->pan = cfg ? cfg->pan : 0; v->pitch = cfg && cfg->pitch ? cfg->pitch : 65536; v->flags = cfg ? cfg->flags : 0; v->state = PIN_VSTATE_PLAYING; }
static int play(int h, const struct pin_voice_cfg *cfg)
{
    if (h < 1 || h > NSOUND || !sounds[h - 1].used) return PIN_E_NOENT;
    int n = alloc(); if (n < 0) return n;
    struct host_voice *v = get(n); config(v, cfg); v->data = sounds[h - 1].data; v->bytes = sounds[h - 1].bytes; v->fmt = sounds[h - 1].fmt; return n;
}
static int create(const struct pin_stream_cfg *cfg)
{
    if (!cfg || !cfg->ring || cfg->fmt.format != PIN_AUDIO_S16 || cfg->fmt.channels != 2) return PIN_E_INVAL;
    int n = alloc(); if (n < 0) return n;
    struct host_voice *v = get(n); config(v, &cfg->voice); v->flags |= cfg->flags;
    v->stream = 1; v->data = (void *)(uintptr_t)cfg->ring; v->bytes = cfg->ring_bytes; v->fmt = cfg->fmt; return n;
}
static int destroy(int h) { struct host_voice *v = get(h); if (!v) return PIN_E_NOENT; v->used = 0; return 0; }
static int64_t write_stream(int h, const void *data, uint32_t bytes)
{
    struct host_voice *v = get(h); if (!v || !v->stream || !data || bytes % 4) return PIN_E_INVAL;
    write_calls++; if (again_every && !(write_calls % again_every)) return PIN_E_AGAIN;
    if (bytes > v->bytes - v->queued) bytes = v->bytes - v->queued;
    if (short_bytes && bytes > short_bytes) bytes = short_bytes;
    bytes -= bytes % 4;
    for (unsigned i = 0; i < bytes; i++) ((uint8_t *)v->data)[(v->write + i) % v->bytes] = ((const uint8_t *)data)[i];
    v->write = (v->write + bytes) % v->bytes; v->queued += bytes; return bytes;
}
static int64_t queued(int h) { struct host_voice *v = get(h); return v ? v->queued : PIN_E_NOENT; }
static int end(int h) { struct host_voice *v = get(h); if (!v) return PIN_E_NOENT; v->ended = 1; return 0; }
static int flush(int h) { struct host_voice *v = get(h); if (!v) return PIN_E_NOENT; v->queued = v->read = v->write = v->ended = 0; v->position = 0; v->state = PIN_VSTATE_PLAYING; return 0; }
static int ctl(int h, uint32_t op, int32_t value, uint32_t ramp)
{
    (void)ramp;
    struct host_voice *v = get(h); if (!v) return PIN_E_NOENT;
    if (op == PIN_VOICE_OP_PAUSE) v->paused = 1;
    else if (op == PIN_VOICE_OP_PLAY || op == PIN_VOICE_OP_RESUME) v->paused = 0;
    else if (op == PIN_VOICE_OP_STOP) v->state = PIN_VSTATE_STOPPED;
    else if (op == PIN_VOICE_OP_VOLUME) v->volume = value;
    else if (op == PIN_VOICE_OP_PAN) v->pan = value;
    else if (op == PIN_VOICE_OP_PITCH) v->pitch = (unsigned)value;
    else return PIN_E_INVAL;
    return 0;
}
static int state(int h, struct pin_voice_state *out)
{
    struct host_voice *v = get(h); if (!v || !out) return PIN_E_NOENT;
    memset(out, 0, sizeof *out); out->state = v->paused ? PIN_VSTATE_PAUSED : (unsigned)v->state;
    out->queued_bytes = v->queued; out->frames_played = v->played; return 0;
}
void host_audio_attach(struct pin_abi *abi)
{
    memset(sounds, 0, sizeof sounds); memset(voices, 0, sizeof voices);
    frames = time_remainder = music_frames = effect_frames = 0; peak = short_bytes = again_every = write_calls = 0; overlay = 0;
    abi->audio_sound_load = sound_load; abi->audio_sound_free = sound_free; abi->audio_play = play;
    abi->audio_stream_create = create; abi->audio_stream_write = write_stream; abi->audio_stream_queued = queued;
    abi->audio_stream_end = end; abi->audio_stream_flush = flush; abi->audio_voice_destroy = destroy;
    abi->audio_voice_ctl = ctl; abi->audio_voice_state = state;
}
void host_audio_output(const char *path) { assert(!wave); frames = 0; wave = fopen(path, "wb"); assert(wave); header(); }
void host_audio_short_writes(unsigned bytes, unsigned again) { short_bytes = bytes; again_every = again; }
void host_audio_overlay(int paused) { overlay = paused != 0; }
unsigned host_audio_live(void)
{ unsigned n = 0; for (int i = 0; i < NSOUND; i++) n += sounds[i].used != 0; for (int i = 0; i < NVOICE; i++) n += voices[i].used != 0; return n; }
uint64_t host_audio_music_frames(void) { return music_frames; }
uint64_t host_audio_sfx_frames(void) { return effect_frames; }
unsigned host_audio_music_peak(void) { return peak; }
static int sample(const uint8_t *p, unsigned format)
{ return format == PIN_AUDIO_U8 ? ((int)*p - 128) * 256 : (int16_t)(p[0] | (unsigned)p[1] << 8); }
void host_audio_advance(uint64_t us)
{
    uint64_t n = (us * RATE + time_remainder) / 1000000;
    time_remainder = (us * RATE + time_remainder) % 1000000;
    for (uint64_t frame = 0; frame < n; frame++) {
        int64_t mix[2] = {0};
        if (!overlay) for (int i = 0; i < NVOICE; i++) {
            struct host_voice *v = &voices[i];
            if (!v->used || v->paused || v->state != PIN_VSTATE_PLAYING) continue;
            unsigned bps = v->fmt.format == PIN_AUDIO_U8 ? 1 : 2, stride = bps * v->fmt.channels;
            unsigned at = (unsigned)v->position;
            if ((v->stream && v->queued < stride) || (!v->stream && (uint64_t)at * stride >= v->bytes)) {
                if (!v->stream || v->ended) v->state = PIN_VSTATE_DRAINED;
                continue;
            }
            for (int c = 0; c < 2; c++) {
                unsigned ch = v->fmt.channels == 1 ? 0 : (unsigned)c;
                unsigned offset = v->stream ? (v->read + ch * bps) % v->bytes : at * stride + ch * bps;
                int s = sample(v->data + offset, v->fmt.format);
                int gain = v->volume;
                if (v->pan > 0 && !c) gain = (int)((int64_t)gain * (32767 - v->pan) / 32767);
                if (v->pan < 0 && c) gain = (int)((int64_t)gain * (32768 + v->pan) / 32768);
                mix[c] += (int64_t)s * gain / 65536;
                if (v->stream && (unsigned)abs(s) > peak) peak = (unsigned)abs(s);
            }
            if (v->stream) {
                v->position += (double)v->fmt.rate / RATE;
                unsigned consumed = (unsigned)v->position; v->position -= consumed;
                if (consumed * stride > v->queued) consumed = v->queued / stride;
                v->read = (v->read + consumed * stride) % v->bytes; v->queued -= consumed * stride;
                v->played += consumed; music_frames += consumed;
            } else { v->position += (double)v->fmt.rate / RATE * v->pitch / 65536; v->played++; effect_frames++; }
        }
        int16_t out[2]; for (int c = 0; c < 2; c++) out[c] = (int16_t)(mix[c] > 32767 ? 32767 : mix[c] < -32768 ? -32768 : mix[c]);
        if (wave) fwrite(out, sizeof out, 1, wave);
        frames++;
    }
}
void host_audio_finish(void)
{ if (wave) { header(); fclose(wave); wave = NULL; } }
