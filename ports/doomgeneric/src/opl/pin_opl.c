/* Sample-clocked OPL callbacks and rc11 stereo stream output.
 * Copyright (C) 2026 The Pinstant authors. GPL-2.0-or-later. */
#include <stdint.h>
#include <string.h>
#include <pinstant/pin_audio.h>
#include "opl.h"
#include "opl3.h"
#include "pin_opl.h"
#define BLOCK 512
#define CALLBACKS 64
static struct {
    opl3_chip chip;
    struct { uint64_t time; opl_callback_t callback; void *data; } queue[CALLBACKS];
    unsigned rate, count, paused, locked, failed, ended, tail, fresh;
    uint64_t frames;
    pin_voice_t output;
    int16_t pcm[BLOCK * 2];
    unsigned pending, offset;
} O;
static unsigned sample_rate = 44100;
static uint64_t now(void) { return O.frames * 1000000 / O.rate; }
void OPL_SetSampleRate(unsigned rate) { sample_rate = rate >= 8000 && rate <= 48000 ? rate : 44100; }
opl_init_result_t OPL_Init(unsigned port)
{
    (void)port;
    memset(&O, 0, sizeof O); O.rate = sample_rate; O.paused = O.fresh = 1;
    const struct pin_audio_fmt fmt = { .rate = O.rate, .channels = 2, .format = PIN_AUDIO_S16 };
    O.output = pin_stream_create(&fmt, 500, 60, PIN_STREAM_RESUME | PIN_VOICE_HQ | PIN_VOICE_GROUP_MUSIC);
    if (O.output < 0) { pin_log("doom: OPL music output unavailable (%d)", O.output); return OPL_INIT_NONE; }
    OPL3_Reset(&O.chip, O.rate);
    return OPL_INIT_OPL3;
}
void OPL_Shutdown(void)
{ if (O.output >= 0) pin_voice_destroy(O.output); O.output = PIN_E_NOENT; O.count = O.pending = O.offset = 0; O.paused = 1; }
void OPL_WriteRegister(int reg, int value) { OPL3_WriteReg(&O.chip, (uint16_t)reg, (uint8_t)value); }
void OPL_InitRegisters(int opl3)
{
    for (int bank = 0; bank <= (opl3 != 0); bank++) {
        for (int r = 1; r <= 0xf5; r++) OPL_WriteRegister(r | bank << 8, 0);
        for (int r = 0x40; r <= 0x55; r++) OPL_WriteRegister(r | bank << 8, 0x3f);
    }
    OPL_WriteRegister(OPL_REG_WAVEFORM_ENABLE, 0x20); OPL_WriteRegister(OPL_REG_FM_MODE, 0x40);
    OPL_WriteRegister(OPL_REG_NEW, opl3 != 0);
}
void OPL_SetCallback(uint64_t delay, opl_callback_t callback, void *data)
{
    if (O.failed || !callback) return;
    if (O.count == CALLBACKS) { O.failed = 1; pin_log("doom: OPL callback queue overflow"); return; }
    uint64_t clock = now(), time = delay > UINT64_MAX - clock ? UINT64_MAX : clock + delay;
    unsigned at = O.count++;
    while (at && O.queue[at - 1].time > time) { O.queue[at] = O.queue[at - 1]; at--; }
    O.queue[at].time = time; O.queue[at].callback = callback; O.queue[at].data = data;
}
void OPL_ClearCallbacks(void)
{
    O.count = O.pending = O.offset = O.tail = 0; O.ended = O.failed = 0; O.paused = O.fresh = 1;
    if (O.output >= 0) { pin_voice_pause(O.output); pin_stream_flush(O.output); }
}
void OPL_SetPaused(int paused)
{
    O.paused = paused != 0;
    if (!paused && O.fresh) { O.tail = O.rate / 5; O.ended = 0; O.fresh = 0; }
    if (O.output >= 0) { if (paused) pin_voice_pause(O.output); else pin_voice_resume(O.output); }
}
void OPL_Lock(void) { O.locked++; }
void OPL_Unlock(void) { if (O.locked) O.locked--; }
void OPL_AdjustCallbacks(float factor)
{
    if (!(factor > 0.0f) || factor > 1000000000.0f) { O.failed = 1; return; }
    uint64_t clock = now();
    for (unsigned i = 0; i < O.count; i++) {
        double offset = (double)(O.queue[i].time > clock ? O.queue[i].time - clock : 0) / factor;
        O.queue[i].time = offset >= (double)(UINT64_MAX - clock) ? UINT64_MAX : clock + (uint64_t)offset;
    }
}
static unsigned render(void)
{
    unsigned n = 0, budget = 4096;
    while (n < BLOCK && !O.paused && !O.failed) {
        while (O.count && O.queue[0].time <= now()) {
            if (!budget--) { O.failed = 1; pin_log("doom: excessive zero-time MIDI events"); return n; }
            opl_callback_t callback = O.queue[0].callback; void *data = O.queue[0].data;
            memmove(O.queue, O.queue + 1, --O.count * sizeof O.queue[0]); callback(data);
        }
        if (!I_OPL_SequenceActive()) { if (!O.tail) break; O.tail--; }
        OPL3_GenerateResampled(&O.chip, O.pcm + n * 2); O.frames++; n++;
    }
    return n;
}
void I_PinMusicPoll(void)
{
    if (O.output < 0 || O.paused || O.locked) return;
    if (O.failed) { pin_voice_pause(O.output); pin_stream_flush(O.output); return; }
    for (int slice = 0; slice < 8; slice++) {
        if (!O.pending) {
            int64_t queued = pin_stream_queued(O.output);
            if (queued < 0) { O.failed = 1; pin_log("doom: music queue failed (%d)", (int)queued); break; }
            if (queued >= (int64_t)O.rate * 4 / 5 || O.ended) return;
            O.pending = render() * 4; O.offset = 0;
            if (!O.pending) { pin_stream_end(O.output); O.ended = 1; return; }
        }
        uint32_t bytes = O.pending - O.offset;
        int64_t w = pin_stream_write(O.output, (const uint8_t *)O.pcm + O.offset, bytes);
        if (!w || w == PIN_E_AGAIN) return;
        if (w < 0 || (uint64_t)w > bytes || w % 4) { O.failed = 1; pin_log("doom: music stream write failed (%d)", (int)w); break; }
        O.offset += (unsigned)w;
        if (O.offset == O.pending) O.pending = O.offset = 0;
        else return; /* Preserve every byte of the unaccepted generated tail. */
    }
}
int OPL_PinPlaying(void)
{
    if (O.failed || O.output < 0) return 0;
    return I_OPL_SequenceActive() || O.pending || (!O.ended && O.tail) || pin_stream_queued(O.output) > 0;
}
