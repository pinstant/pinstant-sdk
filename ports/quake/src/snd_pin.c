/*
snd_pin.c - Quake sound DMA driver for the Pinstant SDK (audio stream ABI).

Quake mixes into its own ring (shm->buffer, 22050 Hz 16-bit stereo) as if a
DMA engine were reading it. Here the "DMA" is the console's audio stream
(OS-owned rc11 handle stream, writes measured in bytes): every SNDDMA_Submit
pushes the newly painted frames (up to paintedtime) to the stream, which the
kernel resamples to 48 kHz and mixes to HDMI. The read position Quake asks
for is "frames pushed minus frames still queued". Quake paints
_snd_mixahead (0.05 s on this port, snd_dma.c) ahead of that, so about 50 ms
stays queued and a slow frame doesn't starve the stream.

No audio output (DVI sink, PIN_E_NOSYS) means no sound, as with -nosound.
While the system overlay is open the kernel mutes the stream and keeps the
queue, so nothing is needed for PAUSED/RESUMED here. The volume cvar (and the
menu's Sound Volume slider) scales the mix in snd_mix.c; the system volume
applies on top.

Copyright (C) 2026 The Pinstant SDK authors. Modelled on the Pi 400 console
kernel's snd_pi.c and the SNDDMA interface of id Software's snd_linux.c
(Copyright (C) 1996-1997 Id Software, Inc.).

This program is free software; you can redistribute it and/or
modify it under the terms of the GNU General Public License
as published by the Free Software Foundation; either version 2
of the License, or (at your option) any later version.
*/
#include "quakedef.h"
#include "pi_platform.h"
#include <pinstant/pin.h>
#include <pinstant/pin_audio.h>

#define PIN_SND_RATE    22050
#define PIN_SND_SAMPLES 16384          /* mono samples in the ring (8192 stereo frames), power of 2 */
#define PIN_SND_QUEUE   4096           /* stream queue asked for: room for the mix-ahead plus slack */

static short ring[PIN_SND_SAMPLES];
static dma_t pin_dma;
static int open_ok;
static pin_voice_t output = PIN_E_NOSYS;
static unsigned submitted;             /* frames pushed to the stream (absolute) */
extern int paintedtime;

qboolean SNDDMA_Init(void)
{
    const struct pin_audio_fmt f = { .rate = PIN_SND_RATE, .channels = 2, .format = PIN_AUDIO_S16 };
    int r = output = pin_stream_create(&f, 200, 60, PIN_STREAM_RESUME | PIN_VOICE_HQ);

	if (r < 0)
	{
		Con_Printf("snd_pin: no audio output (%d), playing silent\n", r);
		return false;
	}
    if (plat_duo_player()) pin_voice_volume(output, 46396, 0); /* -3 dB */
	memset(&pin_dma, 0, sizeof pin_dma);
	shm = &pin_dma;
	shm->splitbuffer = 0;
	shm->samplebits = 16;
	shm->speed = PIN_SND_RATE;
	shm->channels = 2;
	shm->samples = PIN_SND_SAMPLES;
	shm->samplepos = 0;
	shm->submission_chunk = 1;
	shm->buffer = (unsigned char *)ring;
	submitted = 0;
	open_ok = 1;
	Con_Printf("snd_pin: %d Hz stereo, queue %u frames -> Pinstant audio stream\n", shm->speed, PIN_SND_QUEUE);
	return true;
}

int SNDDMA_GetDMAPos(void)
{
	int q;
	unsigned played;

	if (!open_ok)
		return 0;
	q = (int)pin_stream_queued(output);
    if (q < 0) return shm->samplepos;
    q /= 4;
	played = submitted - (unsigned)(q > 0 ? q : 0);
	shm->samplepos = (int)((played * 2) & (PIN_SND_SAMPLES - 1));
	return shm->samplepos;
}

void SNDDMA_Submit(void)
{
	const unsigned frames = PIN_SND_SAMPLES / 2;

	if (!open_ok)
		return;
	/* paintedtime counts frames since start; after a reset or a gap of a
	   whole ring, start again from it */
	if ((int)((unsigned)paintedtime - submitted) < 0 || (unsigned)paintedtime - submitted > frames)
		submitted = (unsigned)paintedtime;
	while (submitted != (unsigned)paintedtime)
	{
		unsigned at = submitted & (frames - 1);
		unsigned n = (unsigned)paintedtime - submitted;
		int64_t w;

		if (n > frames - at)
			n = frames - at;
        w = pin_stream_write(output, ring + at * 2, n * 4);
        if (w == 0 || w == PIN_E_AGAIN) break;  /* keep the unaccepted tail */
        if (w < 0 || (uint64_t)w > n * 4 || w % 4) {
            Con_Printf("snd_pin: stream write failed (%d)\n", (int)w);
            SNDDMA_Shutdown();
            break;
        }
        submitted += (unsigned)w / 4;
        if ((unsigned)w < n * 4) break;
	}
}

void SNDDMA_Shutdown(void)
{
	if (open_ok)
		pin_voice_destroy(output);
    output = PIN_E_NOSYS;
	open_ok = 0;
}
