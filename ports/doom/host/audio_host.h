/* Host OS-audio test double. GPL-2.0-or-later. */
#ifndef DOOM_AUDIO_HOST_H
#define DOOM_AUDIO_HOST_H
#include <pinstant/pin.h>
void host_audio_attach(struct pin_abi *abi);
void host_audio_advance(uint64_t us);
void host_audio_output(const char *path);
void host_audio_finish(void);
void host_audio_overlay(int paused);
void host_audio_short_writes(unsigned bytes, unsigned again_every);
unsigned host_audio_live(void);
uint64_t host_audio_music_frames(void);
uint64_t host_audio_sfx_frames(void);
unsigned host_audio_music_peak(void);
#endif
