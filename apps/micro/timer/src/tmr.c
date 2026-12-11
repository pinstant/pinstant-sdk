// tmr.c - stopwatch and countdown state. SPDX-License-Identifier: MIT
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "tmr.h"

#define MIN_US 60000000ULL

void tmr_init(struct tmr *t) { memset(t, 0, sizeof *t); t->cd_set = t->cd_left = 5 * MIN_US; }

uint64_t tmr_sw_elapsed(const struct tmr *t, uint64_t now)
{
    return t->sw_acc + (t->sw_run && now > t->sw_start ? now - t->sw_start : 0);
}
void tmr_sw_toggle(struct tmr *t, uint64_t now)
{
    if (t->sw_run) { t->sw_acc = tmr_sw_elapsed(t, now); t->sw_run = 0; }
    else { t->sw_start = now; t->sw_run = 1; }
}
void tmr_sw_reset(struct tmr *t) { t->sw_run = 0; t->sw_acc = 0; t->sw_start = 0; }

uint64_t tmr_cd_left(const struct tmr *t, uint64_t now)
{
    if (!t->cd_run) return t->cd_left;
    return t->cd_end > now ? t->cd_end - now : 0;
}
int tmr_cd_done(const struct tmr *t, uint64_t now) { return t->cd_run && now >= t->cd_end; }
void tmr_cd_toggle(struct tmr *t, uint64_t now)
{
    if (t->cd_run) {
        t->cd_left = tmr_cd_left(t, now);
        t->cd_run = 0;
        if (!t->cd_left) t->cd_left = t->cd_set;           // finished: back to the length
    } else {
        if (!t->cd_left) t->cd_left = t->cd_set;
        t->cd_end = now + t->cd_left;
        t->cd_run = 1;
    }
}
void tmr_cd_reset(struct tmr *t) { t->cd_run = 0; t->cd_left = t->cd_set; }
void tmr_cd_adjust(struct tmr *t, int minutes)
{
    if (t->cd_run) return;
    int64_t m = (int64_t)(t->cd_set / MIN_US) + minutes;
    if (m < 1) m = 1;
    if (m > 99) m = 99;
    t->cd_set = (uint64_t)m * MIN_US;
    t->cd_left = t->cd_set;
}

void tmr_fmt_sw(uint64_t us, char *out, int n)
{
    uint64_t ds = us / 100000, s = ds / 10, m = s / 60, h = m / 60;
    if (h) snprintf(out, n, "%u:%02u:%02u", (unsigned)h, (unsigned)(m % 60), (unsigned)(s % 60));
    else snprintf(out, n, "%02u:%02u.%u", (unsigned)m, (unsigned)(s % 60), (unsigned)(ds % 10));
}
void tmr_fmt_cd(uint64_t us, char *out, int n)
{
    uint64_t s = (us + 999999) / 1000000;                 // 4:59.2 left shows 5:00 -> 4:59 at the second
    snprintf(out, n, "%02u:%02u", (unsigned)(s / 60), (unsigned)(s % 60));
}

int tmr_save(const struct tmr *t, uint64_t now, char *out, int n)
{
    return snprintf(out, n, "v1 %d %d %llu %llu %d %llu %llu %llu %llu", t->mode, t->sw_run,
                    (unsigned long long)t->sw_start, (unsigned long long)t->sw_acc, t->cd_run,
                    (unsigned long long)t->cd_set, (unsigned long long)t->cd_end,
                    (unsigned long long)t->cd_left, (unsigned long long)now);
}

int tmr_load(struct tmr *t, const char *s, uint64_t now)
{
    tmr_init(t);
    if (!s || strncmp(s, "v1 ", 3)) return -1;
    struct tmr v;
    memset(&v, 0, sizeof v);
    char *e = (char *)s + 3;
    unsigned long long f[9];
    for (int i = 0; i < 9; i++) {                       // (the SDK libc has no strtoull yet)
        while (*e == ' ') e++;
        if (*e < '0' || *e > '9') return -1;
        unsigned long long v = 0;
        while (*e >= '0' && *e <= '9') v = v * 10 + (unsigned)(*e++ - '0');
        f[i] = v;
    }
    v.mode = (int)f[0] == 1; v.sw_run = f[1] != 0; v.sw_start = f[2]; v.sw_acc = f[3];
    v.cd_run = f[4] != 0; v.cd_set = f[5]; v.cd_end = f[6]; v.cd_left = f[7]; v.saved_at = f[8];
    if (v.saved_at > now) { t->mode = v.mode; return -1; }    // the clock started again: rebooted
    if (v.cd_set < MIN_US || v.cd_set > 99 * MIN_US) v.cd_set = 5 * MIN_US;
    if (v.cd_left > v.cd_set) v.cd_left = v.cd_set;
    *t = v;
    return 0;
}
