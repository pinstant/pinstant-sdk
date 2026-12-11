// test_tmr.c - host test of tmr.c:  clang -I../src ../src/tmr.c test_tmr.c
// SPDX-License-Identifier: MIT
#include <stdio.h>
#include <string.h>
#include "tmr.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)
#define S 1000000ULL

int main(void)
{
    struct tmr t;
    char b[64];
    tmr_init(&t);
    CHECK(tmr_sw_elapsed(&t, 100 * S) == 0);
    tmr_sw_toggle(&t, 10 * S);
    CHECK(tmr_sw_elapsed(&t, 12 * S + 340000) == 2 * S + 340000);
    tmr_fmt_sw(tmr_sw_elapsed(&t, 12 * S + 340000), b, sizeof b); CHECK(!strcmp(b, "00:02.3"));
    tmr_sw_toggle(&t, 13 * S);                       // pause at 3 s
    CHECK(tmr_sw_elapsed(&t, 50 * S) == 3 * S);
    tmr_sw_toggle(&t, 60 * S);
    CHECK(tmr_sw_elapsed(&t, 61 * S) == 4 * S);
    tmr_fmt_sw(3723 * S, b, sizeof b); CHECK(!strcmp(b, "1:02:03"));
    tmr_sw_reset(&t);
    CHECK(tmr_sw_elapsed(&t, 99 * S) == 0);

    CHECK(tmr_cd_left(&t, 0) == 300 * S);
    tmr_fmt_cd(tmr_cd_left(&t, 0), b, sizeof b); CHECK(!strcmp(b, "05:00"));
    tmr_cd_adjust(&t, -10); CHECK(t.cd_set == 60 * S);
    tmr_cd_adjust(&t, +200); CHECK(t.cd_set == 99 * 60 * S);
    tmr_cd_adjust(&t, -97); CHECK(t.cd_set == 2 * 60 * S);
    tmr_cd_toggle(&t, 1000 * S);
    tmr_fmt_cd(tmr_cd_left(&t, 1000 * S + 800000), b, sizeof b); CHECK(!strcmp(b, "02:00"));
    tmr_fmt_cd(tmr_cd_left(&t, 1001 * S), b, sizeof b); CHECK(!strcmp(b, "01:59"));
    tmr_cd_adjust(&t, 5); CHECK(t.cd_set == 2 * 60 * S);  // not while running
    CHECK(!tmr_cd_done(&t, 1119 * S));
    CHECK(tmr_cd_done(&t, 1120 * S) && tmr_cd_left(&t, 1200 * S) == 0);
    tmr_cd_toggle(&t, 1200 * S);                     // stop after it finished: back to 2:00
    CHECK(!t.cd_run && tmr_cd_left(&t, 0) == 120 * S);

    // save / load, including "it kept running while closed"
    tmr_init(&t);
    tmr_sw_toggle(&t, 10 * S);
    t.mode = 1;
    tmr_cd_toggle(&t, 10 * S);
    tmr_save(&t, 20 * S, b, sizeof b);
    struct tmr u;
    CHECK(tmr_load(&u, b, 100 * S) == 0);
    CHECK(u.mode == 1 && tmr_sw_elapsed(&u, 100 * S) == 90 * S);
    CHECK(tmr_cd_left(&u, 100 * S) == 210 * S);
    CHECK(tmr_load(&u, b, 5 * S) == -1 && !u.sw_run && u.mode == 1);   // rebooted: start clean
    CHECK(tmr_load(&u, "junk", 5 * S) == -1);
    CHECK(tmr_load(&u, "v1 1 2 3", 5 * S) == -1);
    printf(fails ? "timer: %d FAILED\n" : "timer: all passed\n", fails);
    return fails != 0;
}
