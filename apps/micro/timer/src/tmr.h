// tmr.h - stopwatch and countdown state (no UI, no kernel). Times are the
// console's monotonic microseconds, so a timer keeps going while the
// microapp is closed: it is just a start time, saved on close.
// SPDX-License-Identifier: MIT
#ifndef TMR_H
#define TMR_H
#include <stdint.h>

struct tmr {
    int mode;                  // 0 stopwatch, 1 countdown
    // stopwatch
    int sw_run;
    uint64_t sw_start, sw_acc; // running since sw_start; plus sw_acc from earlier runs
    // countdown
    int cd_run;
    uint64_t cd_set;           // the length chosen (us)
    uint64_t cd_end;           // running: when it reaches zero
    uint64_t cd_left;          // paused: what is left
    uint64_t saved_at;         // pin_time_us() when saved (a smaller "now" = rebooted)
};
void     tmr_init(struct tmr *t);
uint64_t tmr_sw_elapsed(const struct tmr *t, uint64_t now);
void     tmr_sw_toggle(struct tmr *t, uint64_t now);
void     tmr_sw_reset(struct tmr *t);
uint64_t tmr_cd_left(const struct tmr *t, uint64_t now);
int      tmr_cd_done(const struct tmr *t, uint64_t now);       // ran to zero
void     tmr_cd_toggle(struct tmr *t, uint64_t now);
void     tmr_cd_reset(struct tmr *t);
void     tmr_cd_adjust(struct tmr *t, int minutes);             // +/- while stopped; 1..99 min
// "mm:ss.t" (stopwatch, tenths) or "h:mm:ss" past an hour; countdown "mm:ss".
void     tmr_fmt_sw(uint64_t us, char *out, int n);
void     tmr_fmt_cd(uint64_t us, char *out, int n);
// Saved state <-> text "v1 mode sw_run sw_start sw_acc cd_run cd_set cd_end cd_left saved_at".
int      tmr_save(const struct tmr *t, uint64_t now, char *out, int n);
int      tmr_load(struct tmr *t, const char *s, uint64_t now);  // 0 ok; -1 bad or from before a reboot (reset)
#endif
