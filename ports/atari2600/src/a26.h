/*
 * a26.h - the interface between the z26 core (z26_core.c) and the Pinstant
 * front end (a26_main.c). Part of the GPL-2.0 Atari 2600 engine
 * (ports/atari2600).
 */
#ifndef A26_H
#define A26_H
#include <stddef.h>
#include <stdint.h>

/* core -> front end */
void a26_log(const char *fmt, ...);
void a26_audio_push(uint8_t s0, uint8_t s1);     /* two TIA samples per scan line */
void GeneratePalette_hook(void);

/* front end -> core */
int  a26_load(const void *rom, size_t len, const char *name);   /* 0 ok, < 0 unsupported */
void a26_reset(void);                             /* power cycle */
void a26_run_frame(void);                         /* one TIA frame (to VSYNC) */
void a26_set_key(int sdlk, int down);             /* z26 KeyTable (sdl_keys.h codes) */
void a26_set_axis(int pad, int axis, int value);  /* -32768..32767 */
void a26_set_button(int pad, int button, int down);
void a26_use_pads(int on);                        /* analogue input drives paddles/joysticks */
void a26_set_switches(int color, int p0_hard, int p1_hard);
const uint8_t *a26_frame(int *width, int *lines, int *first_line);   /* palette indices */
const uint8_t *a26_palette(void);                 /* 128 x RGB, index = byte >> 1? see a26_main.c */
int  a26_lines_in_frame(void);
int  a26_is_pal(void);
uint32_t a26_crc(void);
int  a26_left_controller(void);                   /* z26 controller codes: 0 JS, 1 PC (paddles), ... */
int  a26_right_controller(void);
const char *a26_status_text(void);

/* save states (z26_state.inc) */
size_t a26_state_size(void);
size_t a26_state_save(void *buf, size_t cap);     /* -> bytes written, 0 = too small */
int    a26_state_load(const void *buf, size_t len);   /* 0 ok, < 0 rejected */
#endif
