/* snd.h - synthesised sound effects through the ABI audio group (silent
 * when the kernel has none). SPDX-License-Identifier: MIT */
#ifndef SNAKE_SND_H
#define SNAKE_SND_H
#include <pinstant/pin.h>
enum { SND_EAT, SND_BONUS, SND_TURN, SND_DIE, SND_SELECT, SND_START };
void snd_init(void);
void snd_play(int id);
void snd_update(void);       /* once per frame */
void snd_shutdown(void);
void snd_event(const struct pin_event *e);   /* PIN_EV_AUDIO_* (rc11 music stream) */
#endif
