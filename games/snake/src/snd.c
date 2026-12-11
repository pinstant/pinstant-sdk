/*
 * snd.c - snake's sound: the effects are synthesised once at start (square /
 * triangle with a pitch sweep and a decay) and loaded as sounds; each
 * snd_play is a voice the OS mixes (pin_audio.h, ABI rc11). The music is a
 * small generated loop streamed on PIN_EV_AUDIO_NEED. On an older kernel
 * (no rc11) the effects fall back to the one push stream (audio_open), as
 * before; with no audio output everything stays silent.
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 The Pinstant SDK authors
 */
#include <math.h>
#include <string.h>
#include <stdlib.h>
#include <pinstant/pin.h>
#include <pinstant/pin_audio.h>
#include "snd.h"

#define RATE 48000
#define NSND 6
#define NV 8
#define MUSIC_RING_BYTES (RATE * 2)                /* 1 s, mono s16 (pin_stream_create below) */

struct synth { float f0, f1, len, vol; int wave; };
static const struct synth fx[NSND][2] = {           /* per SND_*: up to two voices */
    [SND_EAT]    = { { 660, 1320, 0.09f, 0.22f, 0 }, { 990, 1980, 0.07f, 0.10f, 1 } },
    [SND_BONUS]  = { { 523, 1046, 0.10f, 0.20f, 0 }, { 784, 1568, 0.16f, 0.16f, 1 } },
    [SND_TURN]   = { { 220, 200, 0.03f, 0.05f, 1 } },
    [SND_DIE]    = { { 330, 60, 0.55f, 0.30f, 0 }, { 165, 40, 0.6f, 0.20f, 1 } },
    [SND_SELECT] = { { 880, 880, 0.05f, 0.12f, 1 } },
    [SND_START]  = { { 440, 880, 0.18f, 0.18f, 1 } },
};

struct voice { float f0, f1, t, len, vol, phase; int wave; };

static float voice_sample(struct voice *w)
{
    float u = w->t / w->len;
    float f = w->f0 + (w->f1 - w->f0) * u;
    w->phase += f / RATE;
    w->phase -= floorf(w->phase);
    float x = w->wave == 0 ? (w->phase < 0.5f ? 1.0f : -1.0f) : 4.0f * fabsf(w->phase - 0.5f) - 1.0f;
    float env = (1 - u) * (1 - u) * (u < 0.02f ? u / 0.02f : 1);
    w->t += 1.0f / RATE;
    return x * env * w->vol;
}

/* ---- rc11: sounds + a music stream -------------------------------------------- */
static int mode;                                     /* 0 silent, 1 rc11, 2 the old push stream */
static pin_sound_t sound[NSND];
static pin_voice_t music = -1;
static uint32_t music_pos;                           /* frames into the loop */

/* the music: a quiet 8-step arpeggio, 120 bpm eighths, triangle */
static void music_fill(void)
{
    static int16_t buf[4800];
    static const float notes[8] = { 220.0f, 261.6f, 329.6f, 392.0f, 329.6f, 261.6f, 196.0f, 246.9f };
    static float phase;
    for (;;) {
        int64_t q = pin_stream_queued(music);
        if (q < 0) return;
        int64_t room = (MUSIC_RING_BYTES - q) / 2;            /* frames free: write exactly that (no seams) */
        int n = room > 4800 ? 4800 : (int)room;
        if (n <= 0) return;
        for (int i = 0; i < n; i++) {
            uint32_t step = (music_pos + (uint32_t)i) / (RATE / 4);          /* an eighth at 120 bpm */
            float in = (float)((music_pos + (uint32_t)i) % (RATE / 4)) / (RATE / 4);
            phase += notes[step % 8] / RATE;
            phase -= floorf(phase);
            float x = 4.0f * fabsf(phase - 0.5f) - 1.0f;
            float env = in < 0.01f ? in / 0.01f : 1.0f - 0.6f * in;
            buf[i] = (int16_t)(x * env * 3000);
        }
        int64_t took = pin_stream_write(music, buf, (uint32_t)n * 2);
        if (took <= 0) return;
        music_pos += (uint32_t)(took / 2);
    }
}

static int init_rc11(void)
{
    struct pin_audio_fmt f = { RATE, 1, PIN_AUDIO_S16, { 0, 0 } };
    static int16_t pcm[RATE * 6 / 10];                  /* the longest effect: 0.6 s */
    for (int id = 0; id < NSND; id++) {
        struct voice w[2];
        int n = 0, frames = 0;
        for (int k = 0; k < 2; k++) {
            if (!fx[id][k].len) continue;
            w[n] = (struct voice){ fx[id][k].f0, fx[id][k].f1, 0, fx[id][k].len, fx[id][k].vol, 0, fx[id][k].wave };
            int fr = (int)(fx[id][k].len * RATE);
            if (fr > frames) frames = fr;
            n++;
        }
        for (int i = 0; i < frames; i++) {
            float s = 0;
            for (int k = 0; k < n; k++) if (w[k].t < w[k].len) s += voice_sample(&w[k]);
            pcm[i] = (int16_t)((s > 1 ? 1 : s < -1 ? -1 : s) * 30000);
        }
        sound[id] = pin_sound_load(pcm, (uint32_t)frames * 2, &f);
        if (sound[id] < 0) return sound[id];
    }
    music = pin_stream_create(&f, 1000, 250, 0);     /* 1 s ring, NEED below 250 ms */
    if (music >= 0) {
        pin_voice_volume(music, 40000, 0);
        music_fill();
    }
    return 0;
}

/* ---- the old push stream (kernels before rc11) --------------------------------- */
#define AHEAD (RATE / 20)
static struct voice v[NV];

static void old_voice(const struct synth *s)
{
    for (int i = 0; i < NV; i++)
        if (v[i].t >= v[i].len) { v[i] = (struct voice){ s->f0, s->f1, 0, s->len, s->vol, 0, s->wave }; return; }
}

void snd_init(void)
{
    if (PIN_AUDIO_HAS()) {
        int r = init_rc11();
        mode = r == 0 ? 1 : 0;
        pin_log("snake: audio %s (rc11 sounds%s, %d)", mode ? "on" : "off", music >= 0 ? " + music" : "", r);
        return;
    }
    struct pin_audio_config c;
    memset(&c, 0, sizeof c);
    c.rate = RATE;
    c.channels = 1;
    c.format = PIN_AUDIO_S16;
    c.buffer_frames = 4096;
    int r = pin_abi()->audio_open ? pin_abi()->audio_open(&c) : PIN_E_NOSYS;
    mode = r >= 0 && c.rate == RATE && c.channels == 1 ? 2 : 0;
    pin_log("snake: audio %s (push stream, %d)", mode ? "on" : "off", r);
}

void snd_play(int id)
{
    if (id < 0 || id >= NSND) return;
    if (mode == 1) { pin_play(sound[id], NULL); return; }
    if (mode == 2) for (int k = 0; k < 2; k++) if (fx[id][k].len) old_voice(&fx[id][k]);
}

void snd_event(const struct pin_event *e)
{
    if (mode != 1 || music < 0) return;
    if (e->type == PIN_EV_AUDIO_NEED && e->value2 == music) music_fill();
    if (e->type == PIN_EV_AUDIO_DRAINED && e->value2 == music) {   /* ran dry (a long stall): start again */
        music_fill();
        pin_voice_play(music);
    }
    if (e->type == PIN_EV_PAUSED) pin_voice_pause(music);
    if (e->type == PIN_EV_RESUMED) pin_voice_resume(music);
}

void snd_update(void)
{
    if (mode != 2) return;                           /* rc11: the OS mixes, nothing to do per frame */
    int q = pin_abi()->audio_queued();
    if (q < 0 || q >= AHEAD) return;
    static int16_t buf[AHEAD];
    int n = AHEAD - q;
    for (int i = 0; i < n; i++) {
        float s = 0;
        for (int k = 0; k < NV; k++) if (v[k].t < v[k].len) s += voice_sample(&v[k]);
        buf[i] = (int16_t)((s > 1 ? 1 : s < -1 ? -1 : s) * 30000);
    }
    pin_abi()->audio_write(buf, (uint32_t)n);
}

void snd_shutdown(void)
{
    if (mode == 1) {                                 /* (exit frees them too) */
        if (music >= 0) pin_voice_destroy(music);
        for (int id = 0; id < NSND; id++) if (sound[id] >= 0) pin_sound_free(sound[id]);
    }
    if (mode == 2) pin_abi()->audio_close();
    mode = 0;
}
