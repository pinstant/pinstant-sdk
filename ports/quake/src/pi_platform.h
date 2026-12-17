// pi_platform.h - what the Quake port needs from the machine underneath.
// Implemented by pin_glue.c on the Pinstant SDK. GPL-2.0.
#ifndef PI_PLATFORM_H
#define PI_PLATFORM_H

int plat_duo_player(void);             // 0 solo, 1 host, 2 guest
int plat_duo_call(unsigned op, void *buf, unsigned n);
double plat_time(void);                 // seconds, monotonic
void   plat_print(const char *s);       // console text (debug overlay / stdout)
int    plat_key_event(int *key, int *down);  // next Quake key event; 0 = none
int    plat_mouse(int *dx, int *dy);    // mouse motion since the last call; 0 = none (no mouse)
void   plat_frame(void);                // once per host frame: watchdog, USB, ...
void   plat_quit(void) __attribute__((noreturn));
void   plat_error(const char *msg) __attribute__((noreturn));
int    plat_duo_size(int *w, int *h);        // current per-player target, 0 if solo
int    plat_render_size(int *w, int *h);     // GL render target size
const char *plat_cmdline(void);         // extra Quake command line ("" = none)
void   quake_main(int argc, char **argv);

#endif
