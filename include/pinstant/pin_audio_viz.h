/*
 * pin_audio_viz.h - what is playing, for music visualisers. Header-only.
 *
 *   struct pin_audio_viz v = { .size = sizeof v };
 *   if (pin_audio_viz_read(&v) == 0) {
 *       // v.fft[512]: spectrum bytes (0..12 kHz), v.wave[512]: waveform bytes (128 = 0)
 *       // exactly Shadertoy's 512x2 music texture: row 0 = fft, row 1 = wave
 *   }
 *
 * The kernel analyses the newest 2048 frames the console actually played
 * (the final mix, with the master volume undone) on your core when you call:
 * about 0.1 ms, so call it once per frame. Smoothing is scaled to the time
 * between your calls, so 30 and 60 fps look the same. Any program may call
 * it (ABI entry 151, rc18). On an older kernel it returns PIN_E_NOSYS.
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 The Pinstant SDK authors
 */
#ifndef PINSTANT_PIN_AUDIO_VIZ_H
#define PINSTANT_PIN_AUDIO_VIZ_H

#include <stdint.h>
#include <pinstant/pin_abi.h>
#include <pinstant/pin.h>

#ifdef __cplusplus
extern "C" {
#endif

/* 0, PIN_E_INVAL (out NULL or out->size wrong), PIN_E_NOSYS (kernel without entry 151). */
static inline int pin_audio_viz_read(struct pin_audio_viz *out)
{
    const struct pin_abi *a = pin_abi();
    return a && PIN_ABI_HAS(a, audio_viz_read) && a->audio_viz_read
        ? a->audio_viz_read(out) : PIN_E_NOSYS;
}

#ifdef __cplusplus
}
#endif
#endif
