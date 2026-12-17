// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The Pinstant SDK authors
//
// test_cloud.c - host test of libpinshell's cloud suspends
// (pin_shell_cloud.h, shell_cloud.c) against run_cloud_test.py's fake of
// the store's /api/v1/me/suspends. Usage: test_cloud <card dir>.
// The card is prepared by the script: games org.test.alpha / beta / gamma
// installed from the fake store, a snapshot of alpha on the card.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pinstant/pin.h>
#include <pinstant/pin_shell.h>
#include <pinstant/pinsys.h>
#include <pinstant/pin_shell_cloud.h>

void host_abi_init(void);
void host_shell_abi_init(void);
void host_set_card(const char *p);

static int fails, runs;
static void check(int ok, const char *what)
{
    runs++;
    if (!ok) fails++;
    printf("  %s %s\n", ok ? "ok  " : "FAIL", what);
}

static char card[400];
static const uint8_t KHASH[32] = { 0xA5, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15,
                                   16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31 };
static int imports, import_rc;

static int t_sys_info(struct pin_sys_info *o)
{
    uint32_t want = o->size;
    struct pin_sys_info t;
    memset(&t, 0, sizeof t);
    t.size = sizeof t;
    memcpy(t._reserved, KHASH, 32);
    if (want > sizeof t || !want) want = sizeof t;
    memcpy(o, &t, want);
    return 0;
}

static void cpath(char *o, size_t n, const char *rel) { snprintf(o, n, "%s/%s", card, rel); }

// The kernel's import, as far as the shell can see it: header + kernel build.
static int t_import(const char *id)
{
    imports++;
    char src[600], dst[600], rel[200];
    snprintf(rel, sizeof rel, "pinstant/suspend/%s/cloud.pss", id);
    cpath(src, sizeof src, rel);
    snprintf(rel, sizeof rel, "pinstant/suspend/%s/suspend.pss", id);
    cpath(dst, sizeof dst, rel);
    FILE *f = fopen(src, "rb");
    if (!f) return import_rc = PIN_E_NOENT;
    uint8_t h[512];
    size_t got = fread(h, 1, sizeof h, f);
    fclose(f);
    if (got != sizeof h || memcmp(h, "PINSUSP1", 8)) { remove(src); return import_rc = PIN_E_INVAL; }
    if (memcmp(h + 48, KHASH, 32)) { remove(src); return import_rc = PIN_E_NOSYS; }
    remove(dst);
    return import_rc = (rename(src, dst) ? PIN_E_IO : 0);
}

static int wait_done(struct pin_cloud_info *i, int ms)
{
    DWORD t0 = GetTickCount();
    for (;;) {
        pin_shell_poll();
        pin_shell_cloud_info(i);
        if (i->state != PIN_CLOUD_BUSY) return i->state;
        if (GetTickCount() - t0 > (DWORD)ms) return -1;
        Sleep(2);
    }
}

static int ctl(const char *what)                  // the fake's test hooks
{
    char *js = 0;
    size_t len;
    char path[120];
    snprintf(path, sizeof path, "/test/%s", what);
    int st = pinsys_api("POST", path, "{}", 1, &js, &len);
    free(js);
    return st;
}

static void write_snapshot(const char *id, int64_t created, size_t payload, int seed)
{
    char rel[200], p[600];
    snprintf(rel, sizeof rel, "pinstant/suspend/%s/suspend.pss", id);
    cpath(p, sizeof p, rel);
    FILE *f = fopen(p, "wb");
    if (!f) { printf("can't write %s\n", p); exit(2); }
    uint8_t h[512];
    memset(h, 0, sizeof h);
    memcpy(h, "PINSUSP1", 8);
    h[8] = 1; h[12] = 1;
    memcpy(h + 16, &created, 8);
    memcpy(h + 48, KHASH, 32);
    snprintf((char *)h + 144, 72, "%s", id);
    snprintf((char *)h + 216, 72, "%s", id);
    snprintf((char *)h + 288, 64, "Alpha");
    h[360] = 1; h[364] = 3;
    fwrite(h, 1, sizeof h, f);
    uint32_t x = (uint32_t)seed * 2654435761u + 1;
    for (size_t k = 0; k < payload; k++) { x = x * 1103515245u + 12345u; fputc((int)(x >> 16) & 255, f); }
    fclose(f);
}

// CLOUD_LAZY: the snapshots are read by a job (pin_shell_cloud_lazy); a
// fresh read is asked for and waited on before the conflicts are looked at.
static int conflicts(struct pin_cloud_conflict *cf, int n)
{
#ifdef CLOUD_LAZY
    uint32_t g = pin_shell_cloud_scan_generation();
    pin_shell_cloud_rescan();
    DWORD t0 = GetTickCount();
    while (pin_shell_cloud_scan_generation() == g && GetTickCount() - t0 < 5000) { pin_shell_poll(); Sleep(1); }
#endif
    return pin_shell_cloud_conflicts(cf, n);
}

int main(int argc, char **argv)
{
    if (argc < 2) { fprintf(stderr, "usage: test_cloud <card>\n"); return 2; }
    setvbuf(stdout, 0, _IONBF, 0);
    snprintf(card, sizeof card, "%s", argv[1]);
    host_abi_init();
    host_shell_abi_init();
    host_set_card(card);
    struct pin_abi *a = (struct pin_abi *)__pin_abi;
    a->sys_info = t_sys_info;
    a->app_suspend_import = t_import;
    struct pin_cloud_info i;
    struct pin_cloud_suspend e;
#ifdef CLOUD_LAZY
    pin_shell_cloud_lazy(1);
    printf("cloud: lazy (snapshots read by a job)\n");
#endif
    pin_shell_poll();

    printf("cloud: list\n");
    check(pin_shell_cloud_count() == -1, "never listed: -1");
    check(pin_shell_cloud_refresh() == 0, "refresh started");
    check(wait_done(&i, 10000) == PIN_CLOUD_DONE && pin_shell_cloud_count() == 2, "listed: beta and gamma from another console");
    check(pin_shell_cloud_set_name("Living room") == 0 && !strcmp(pin_shell_cloud_name(), "Living room"), "console name");

    printf("cloud: upload (3 chunks, the 2nd PUT drops once)\n");
    write_snapshot("org.test.alpha", 1000, 9u << 20, 1);
    check(pin_shell_cloud_upload("org.test.unknown", 0) == -1, "a game not from a store: refused");
    check(pin_shell_cloud_upload("org.test.alpha", 0) == 0, "upload started");
    pin_shell_cloud_info(&i);
    check(i.state == PIN_CLOUD_BUSY && i.step == PIN_CLOUD_STEP_HASHING, "hashing first");
    check(pin_shell_cloud_upload("org.test.alpha", 0) == -1, "one op at a time");
    int st = wait_done(&i, 60000);
    check(st == PIN_CLOUD_DONE && i.rev == 1 && i.progress == 1000, "uploaded: rev 1");
    if (st != PIN_CLOUD_DONE) printf("    state %d step %d: %s (HTTP %d)\n", i.state, i.step, i.error, i.error_status);
    check(ctl("check-alpha") == 200, "the store holds the same bytes (sha256 + meta)");

    pin_shell_cloud_refresh();
    wait_done(&i, 10000);
    int k = pin_shell_cloud_find("org.test.alpha", &e);
    check(k >= 0 && e.rev == 1 && e.from_here && e.same_kernel == 1 && e.synced && e.created == 1000 &&
          !strcmp(e.title, "Alpha") && !strcmp(e.device_name, "Living room") && e.game_version == 3, "listed: from here, synced");
    check(pin_shell_cloud_find("org.test.gamma", &e) >= 0 && e.same_kernel == 0 && !e.from_here, "gamma: another kernel build");
    check(pin_shell_cloud_find("org.test.beta", &e) >= 0 && e.same_kernel == 1 && !strcmp(e.device_name, "Bedroom"),
          "beta: from the Bedroom console");

    printf("cloud: conflict\n");
    check(ctl("bump-alpha") == 200, "another console uploads alpha (rev 2)");
    write_snapshot("org.test.alpha", 2000, 300000, 2);
    check(pin_shell_cloud_upload("org.test.alpha", 0) == 0, "upload of a newer local suspend");
    st = wait_done(&i, 30000);
    check(st == PIN_CLOUD_CONFLICT && i.rev == 2 && !strcmp(i.conflict_device, "Bedroom") && i.conflict_created == 1500,
          "CONFLICT: rev 2 from Bedroom");
    check(pin_shell_cloud_upload("org.test.alpha", 1) == 0, "replace it");
    st = wait_done(&i, 30000);
    check(st == PIN_CLOUD_DONE && i.rev == 3, "replaced: rev 3 (no second upload of the bytes)");
    check(ctl("uploads-alpha-2") == 200, "the store saw exactly 2 alpha uploads");

    printf("cloud: download (drops halfway once, resumes with Range)\n");
    pin_shell_cloud_refresh();
    wait_done(&i, 10000);
    check(pin_shell_cloud_download("org.test.beta") == 0, "download started");
    pin_shell_cloud_info(&i);
    int saw_saves = i.step == PIN_CLOUD_STEP_SAVES, saves_then_rx = 0;
    {
        DWORD ts = GetTickCount();
        while (i.state == PIN_CLOUD_BUSY && GetTickCount() - ts < 60000) {
            pin_shell_poll();
            pin_shell_cloud_info(&i);
            if (i.step == PIN_CLOUD_STEP_SAVES) saw_saves = 1;
            if (i.step == PIN_CLOUD_STEP_RECEIVING && saw_saves) saves_then_rx = 1;
            Sleep(2);
        }
        st = i.state;
    }
    check(saw_saves && saves_then_rx, "step SAVES first, then RECEIVING");
    check(ctl("check-saves-beta") == 200, "saves synced first: up, down, a conflict (newer wins, the loser kept)");
    check(st == PIN_CLOUD_DONE && i.rev == 5 && imports == 1 && import_rc == 0, "downloaded + imported: rev 5");
    if (st != PIN_CLOUD_DONE) printf("    state %d step %d: %s (HTTP %d)\n", i.state, i.step, i.error, i.error_status);
    check(ctl("check-beta") == 200, "the card holds the cloud's bytes; claimed by Living room; one Range resume");
    pin_shell_cloud_find("org.test.beta", &e);
    check(e.synced && e.claimed && !strcmp(e.claimed_by, "Living room"), "beta now synced and claimed");
    // stopped halfway (cancel), then again: resumes the .part with Range
    check(ctl("bump-beta") == 200, "Bedroom suspends beta again (rev 7)");
    pin_shell_cloud_refresh();
    wait_done(&i, 10000);
    check(pin_shell_cloud_find("org.test.beta", &e) >= 0 && e.rev == 7 && !e.synced, "rev 7 listed, not synced here");
    check(pin_shell_cloud_download("org.test.beta") == 0, "download of rev 7 started");
    DWORD t0 = GetTickCount();
    do { pin_shell_poll(); pin_shell_cloud_info(&i); Sleep(2); }
    while (i.state == PIN_CLOUD_BUSY && i.done < (2u << 20) && GetTickCount() - t0 < 20000);
    check(i.state == PIN_CLOUD_BUSY && i.done >= (2u << 20), "2 MB in");
    pin_shell_cloud_cancel();
    check(pin_shell_cloud_download("org.test.beta") == 0, "download again");
    st = wait_done(&i, 60000);
    check(st == PIN_CLOUD_DONE && i.rev == 7 && imports == 2, "rev 7 downloaded + imported");
    check(ctl("saves-quiet-beta") == 200, "saves already in step: no transfers the second time");
    if (st != PIN_CLOUD_DONE) printf("    state %d step %d: %s (HTTP %d)\n", i.state, i.step, i.error, i.error_status);
    check(ctl("check-beta2") == 200, "resumed with Range from the .part; the card holds rev 7");
    check(pin_shell_cloud_download("org.test.gamma") == -1, "gamma (another kernel build) refused");
    pin_shell_cloud_info(&i);
    check(i.state == PIN_CLOUD_FAILED && strstr(i.error, "another version"), "  ... with the reason");
    pin_shell_cloud_cancel();
    pin_shell_cloud_info(&i);
    check(i.state == PIN_CLOUD_IDLE, "cancel -> IDLE");

    printf("cloud: delete\n");
    check(pin_shell_cloud_delete("org.test.alpha") == 0, "delete started");
    check(wait_done(&i, 10000) == PIN_CLOUD_DONE && pin_shell_cloud_find("org.test.alpha", 0) < 0, "deleted");
    pin_shell_cloud_refresh();
    wait_done(&i, 10000);
    check(pin_shell_cloud_find("org.test.alpha", 0) < 0 && pin_shell_cloud_count() == 2, "gone at the store too");

    printf("cloud: automatic upload, a conflict, the player's choice\n");
    write_snapshot("org.test.alpha", 3000, 200000, 3);    // a new suspend after the delete
    pin_shell_cloud_auto(1);                              // the shell knows a suspend was made: look now, not at the next half minute
    DWORD t1 = GetTickCount();
    do { pin_shell_poll(); pin_shell_cloud_info(&i); Sleep(5); }
    while (!(i.automatic && i.state == PIN_CLOUD_DONE) && GetTickCount() - t1 < 20000);
    check(i.automatic && i.state == PIN_CLOUD_DONE && i.rev == 4, "uploaded on its own (rev 4)");
    check(ctl("bump-alpha") == 200, "Bedroom uploads alpha (rev 5)");
    write_snapshot("org.test.alpha", 4000, 200000, 4);
    pin_shell_cloud_auto(1);                              // the shell knows a suspend was made: look now, not at the next half minute
    t1 = GetTickCount();
    do { pin_shell_poll(); pin_shell_cloud_info(&i); Sleep(5); }
    while (!(i.automatic && i.state == PIN_CLOUD_CONFLICT) && GetTickCount() - t1 < 20000);
    check(i.state == PIN_CLOUD_CONFLICT, "automatic upload: CONFLICT");
    struct pin_cloud_conflict cf[4];
    check(conflicts(cf, 4) == 1 && !strcmp(cf[0].game_id, "org.test.alpha") && cf[0].here_created == 4000 &&
          !strcmp(cf[0].here_name, "Living room") && cf[0].cloud_rev == 5 && cf[0].cloud_created == 1500 &&
          !strcmp(cf[0].cloud_name, "Bedroom") && !strcmp(cf[0].title, "Alpha"), "the conflict waits for the player: both suspends");
    t1 = GetTickCount();
    while (GetTickCount() - t1 < 6500) { pin_shell_poll(); Sleep(5); }
    pin_shell_cloud_info(&i);
    check(i.state != PIN_CLOUD_BUSY && ctl("uploads-alpha-4") == 200, "not retried on its own");
    check(pin_shell_cloud_resolve("org.test.alpha", PIN_CLOUD_KEEP_CLOUD) == 0, "the player takes the cloud's");
    st = wait_done(&i, 30000);
    if (i.op == PIN_CLOUD_OP_LIST && st == PIN_CLOUD_DONE) st = wait_done(&i, 30000);
    check(st == PIN_CLOUD_DONE && i.op == PIN_CLOUD_OP_DOWNLOAD && i.rev == 5 && imports == 3, "downloaded rev 5");
    check(conflicts(0, 0) == 0, "conflict settled");
    check(ctl("bump-alpha") == 200, "Bedroom again (rev 6)");
    write_snapshot("org.test.alpha", 5000, 200000, 5);
    pin_shell_cloud_auto(1);                              // the shell knows a suspend was made: look now, not at the next half minute
    t1 = GetTickCount();
    do { pin_shell_poll(); pin_shell_cloud_info(&i); Sleep(5); }
    while (!(i.automatic && i.state == PIN_CLOUD_CONFLICT) && GetTickCount() - t1 < 20000);
    check(conflicts(cf, 4) == 1 && cf[0].cloud_rev == 6, "a second conflict");
    check(pin_shell_cloud_resolve("org.test.alpha", PIN_CLOUD_KEEP_HERE) == 0, "the player keeps this console's");
    st = wait_done(&i, 30000);
    check(st == PIN_CLOUD_DONE && i.rev == 7 && conflicts(0, 0) == 0, "uploaded as rev 7, settled");
    check(ctl("uploads-alpha-5") == 200, "no extra upload of the same bytes");

    printf("cloud: the save sync failing stops the download\n");
    check(ctl("saves-fail-alpha") == 200, "the store's saves are down");
    pin_shell_cloud_refresh();
    wait_done(&i, 10000);
    int imp0 = imports;
    if (pin_shell_cloud_download("org.test.alpha") == 0) st = wait_done(&i, 30000); else pin_shell_cloud_info(&i), st = i.state;
    check(st == PIN_CLOUD_FAILED && strstr(i.error, "saves") && imports == imp0, "FAILED, saves named, nothing imported");
    if (st != PIN_CLOUD_FAILED) printf("    state %d step %d: %s\n", i.state, i.step, i.error);
    check(ctl("saves-ok-alpha") == 200, "saves back");
    {   // the blocking pinsys_sync_saves runs the same steps
        char sp[600];
        cpath(sp, sizeof sp, "pinstant/saves/org.test.alpha/progress.sav");
        FILE *f = fopen(sp, "wb");
        if (f) { fputs("alpha progress", f); fclose(f); }
        int r = pinsys_sync_saves("org.test.alpha");
        check(r == 1 && ctl("check-saves-alpha") == 200, "pinsys_sync_saves: 1 file up");
        check(pinsys_sync_saves("org.test.alpha") == 0, "pinsys_sync_saves again: nothing to do");
    }

    printf("cloud: %d checks, %d failed\n", runs, fails);
    return fails != 0;
}
