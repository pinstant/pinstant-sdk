/* test_ss.c - host test of ss.c: arguments, civil time, time zones. MIT. */
#include <stdio.h>
#include <string.h>
#include "ss.h"
static int fails;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); fails++; } } while (0)
static int off(const char *tz, int y, int mo, int d, int h, int mi) { return ss_tz_offset_min(tz, ss_from_civil(y, mo, d, h, mi, 0), 0); }
int main(void)
{
    struct ss_args a;
    char *av[] = { "x", "tz=Europe/London store=http://store.example.invalid:8095/ preview=1" };
    ss_args_parse(2, av, &a);
    CHECK(!strcmp(a.tz, "Europe/London") && !strcmp(a.store, "http://store.example.invalid:8095") && a.preview, "args");
    char *secure[] = { "x", "store=https://store.example/" };
    ss_args_parse(2, secure, &a);
    CHECK(!strcmp(a.store, "https://store.example"), "https args");
    ss_args_parse(1, av, &a);
    CHECK(!strcmp(a.tz, "UTC") && !a.store[0] && !a.preview, "no args");
    struct ss_tm tm;
    ss_civil(1796471583, &tm);                       /* 2026-12-05T11:53:03Z (store doc) */
    CHECK(tm.year == 2026 && tm.mon == 12 && tm.mday == 5 && tm.hour == 11 && tm.min == 53 && tm.sec == 3 && tm.wday == 6,
          "civil %d-%d-%d %d:%d:%d w%d", tm.year, tm.mon, tm.mday, tm.hour, tm.min, tm.sec, tm.wday);
    ss_civil(0, &tm);
    CHECK(tm.year == 1970 && tm.wday == 4 && tm.yday == 0, "epoch");
    ss_civil(ss_from_civil(2024, 2, 29, 23, 59, 59), &tm);
    CHECK(tm.mon == 2 && tm.mday == 29 && tm.yday == 59, "leap day");
    /* EU: 2026-03-29 01:00Z .. 2026-10-25 01:00Z */
    CHECK(off("Europe/London", 2026, 3, 29, 0, 59) == 0, "london before");
    CHECK(off("Europe/London", 2026, 3, 29, 1, 0) == 60, "london bst");
    CHECK(off("Europe/London", 2026, 10, 25, 0, 59) == 60, "london end-1");
    CHECK(off("Europe/London", 2026, 10, 25, 1, 0) == 0, "london end");
    CHECK(off("Europe/Berlin", 2026, 7, 1, 12, 0) == 120, "berlin summer");
    CHECK(off("Europe/Berlin", 2026, 12, 5, 12, 0) == 60, "berlin winter");
    /* US: 2026-03-08 02:00 EST = 07:00Z; 2026-11-01 02:00 EDT = 06:00Z */
    CHECK(off("America/New_York", 2026, 3, 8, 6, 59) == -300, "ny before");
    CHECK(off("America/New_York", 2026, 3, 8, 7, 0) == -240, "ny edt");
    CHECK(off("America/New_York", 2026, 11, 1, 5, 59) == -240, "ny end-1");
    CHECK(off("America/New_York", 2026, 11, 1, 6, 0) == -300, "ny end");
    CHECK(off("America/Phoenix", 2026, 7, 1, 0, 0) == -420, "phoenix");
    /* AU: 2026-04-05 03:00 AEDT = 2026-04-04 16:00Z; 2026-10-04 02:00 AEST = 2026-10-03 16:00Z */
    CHECK(off("Australia/Sydney", 2026, 1, 10, 0, 0) == 660, "sydney summer");
    CHECK(off("Australia/Sydney", 2026, 4, 4, 15, 59) == 660, "sydney end-1");
    CHECK(off("Australia/Sydney", 2026, 4, 4, 16, 0) == 600, "sydney end");
    CHECK(off("Australia/Sydney", 2026, 10, 3, 16, 0) == 660, "sydney start");
    CHECK(off("Pacific/Auckland", 2026, 12, 5, 0, 0) == 780, "auckland summer");
    CHECK(off("Pacific/Auckland", 2026, 6, 5, 0, 0) == 720, "auckland winter");
    CHECK(off("Asia/Kolkata", 2026, 6, 5, 0, 0) == 330, "kolkata");
    CHECK(off("Etc/GMT+5", 2026, 6, 5, 0, 0) == -300, "etc gmt+5");
    int known = 1;
    CHECK(ss_tz_offset_min("Mars/Olympus", 0, &known) == 0 && !known, "unknown");
    struct ss_rng r; ss_rng_seed(&r, 42);
    int hist[4] = {0};
    for (int i = 0; i < 40000; i++) hist[ss_randi(&r, 4)]++;
    CHECK(hist[0] > 9000 && hist[3] > 9000, "rng spread");
    printf(fails ? "ss: %d FAILED\n" : "ss: all passed\n", fails);
    return fails != 0;
}
