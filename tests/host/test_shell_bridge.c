// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The Pinstant SDK authors
//
// test_shell_bridge.c - store bridges through the real shell code paths
// (libpinshell on libpinsys on the bridge host), on a PC. Driven by
// tests/host/run_shell_bridge_tests.py:  test_shell_bridge <card> <cmd> ...
// Each command is one run of "the shell"; the card folder carries the state
// from one to the next, as a console's card does across restarts.
#define _CRT_SECURE_NO_WARNINGS
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>
#include <pinstant/pin.h>
#include <pinstant/pin_shell.h>
#include <pinstant/pinsys.h>
#include <pinstant/pin_auto_update.h>
#include "pinshell_int.h"
#include "pinsys_int.h"
#include "http.h"

void host_abi_init(void);
void host_set_card(const char *p);
void host_shell_abi_init(void);
void host_shell_set_online(int on);

uint64_t pin_time_us(void) { return __pin_abi->time_us(); }   // libpin's, for a host program

static int fails;
static uint32_t frame_max_us;
static int check(int ok, const char *what)
{
    printf("  %s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) fails++;
    return ok;
}

static uint64_t now_us(void)
{
    LARGE_INTEGER f, c;
    QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&c);
    return (uint64_t)(c.QuadPart * 1000000 / f.QuadPart);
}

// one frame of the shell, timed
static void frame(void)
{
    uint64_t t0 = now_us();
    pin_shell_poll();
    uint32_t us = (uint32_t)(now_us() - t0);
    if (us > frame_max_us) frame_max_us = us;
}
static void busy(void) { }

#define WAIT(cond, ms) do { DWORD t0_ = GetTickCount(); \
    while (!(cond) && GetTickCount() - t0_ < (DWORD)(ms)) { frame(); Sleep(2); } } while (0)

static int bridge_store(const char *bridge_id)
{
    char url[128];
    struct pin_store_info si;
    snprintf(url, sizeof url, "bridge://%s", bridge_id);
    for (int s = 0; s < pin_shell_store_count(); s++)
        if (!pin_shell_store_info(s, &si) && !strcmp(si.url, url)) return s;
    return -1;
}

static int app_index(const char *id)
{
    struct pin_app_info a;
    for (int i = 0; i < pin_shell_app_count(); i++) if (!pin_shell_app_get(i, &a) && !strcmp(a.id, id)) return i;
    return -1;
}

static void settle(int ms) { DWORD t0 = GetTickCount(); while (GetTickCount() - t0 < (DWORD)ms) { frame(); Sleep(2); } }

static void list_stores(void)
{
    struct pin_store_info si;
    for (int s = 0; s < pin_shell_store_count(); s++) {
        pin_shell_store_info(s, &si);
        printf("  store %d \"%s\" %s id=%s state %d results %d error \"%s\"\n", s, si.name, si.url, si.id, si.state, si.n_results, si.error);
    }
}

// ---- install <bridge package id>: from the default store, like any other package
static void t_install(const char *id)
{
    pin_shell_store_browse("", "", "");
    WAIT(pin_shell_store_result_count() >= 0, 15000);
    check(pin_shell_store_count() == 1, "one store before the bridge is installed");
    struct pin_dl_status ds;
    check(pin_shell_store_get_from(0, id) == 0, "the bridge package is queued like any package");
    WAIT((pin_shell_download_status(id, &ds), ds.state == PIN_DL_DONE || ds.state == PIN_DL_FAILED), 30000);
    if (!check(ds.state == PIN_DL_DONE, "the bridge package installs")) printf("    %s\n", ds.error);
    settle(300);
    int ai = app_index(id);
    struct pin_app_info a;
    check(ai >= 0 && !pin_shell_app_get(ai, &a) && !strcmp(a.type, "bridge"), "it is in the installed list as type \"bridge\"");
    check(ai >= 0 && pin_shell_app_origin(ai) == 0, "its origin is the store it came from");
    int s = bridge_store(id);
    list_stores();
    check(s == 1 && pin_shell_store_count() == 2, "a store entry appeared for it");
    struct pin_store_info si;
    char want[40];
    pinsys_bridge_store_id(want, id);
    check(s >= 0 && !pin_shell_store_info(s, &si) && !strcmp(si.id, want) && si.enabled && !si.is_default, "the entry's store id is derived from the package id");
    printf("  entry: name \"%s\" id %s\n", si.name, si.id);
    check(pinsys_store_add("bridge://org.example.typed", 0) < 0, "a bridge address typed into Add a store is refused");
    printf("    %s\n", pinsys_last_error());
}

// ---- browse <bridge id> <expected count> [title to look at]
static void t_browse(const char *id, int expect, const char *title, int offline)
{
    if (offline) host_shell_set_online(0);
    settle(100);
    int s = bridge_store(id);
    if (!check(s >= 0, "the bridge is in the list of stores")) return;
    pin_shell_store_browse("", "", "");
    struct pin_store_info si;
    WAIT((pin_shell_store_info(s, &si), (si.state == PIN_STORE_READY && si.n_results >= expect) || si.state == PIN_STORE_ERROR), 60000);
    settle(300);
    list_stores();
    pin_shell_store_info(s, &si);
    check(si.state == PIN_STORE_READY, offline ? "the bridge store is READY with the network down" : "the bridge store is READY");
    if (offline) { pin_shell_store_info(0, &si); check(si.state == PIN_STORE_OFFLINE, "the default store is OFFLINE meanwhile"); check(pin_shell_store_state() == PIN_STORE_READY, "the store screen has something to show"); }
    int n = pin_shell_store_result_count(), mine = 0, pick = -1;
    struct pin_store_game g;
    for (int i = 0; i < n; i++) {
        pin_shell_store_result(i, &g);
        if (pin_shell_store_result_store(i) != s) continue;
        if (mine < 6) printf("    [%d] %s \"%s\" format %s v%d %llu bytes\n", s, g.id, g.title, g.format, g.latest_version, (unsigned long long)g.size_bytes);
        mine++;
        if (title && !strcmp(g.title, title)) pick = i;
    }
    printf("  %d item(s) from the bridge\n", mine);
    check(mine == expect, expect > 100 ? "every page was loaded (more than one page of 100)" : "the items in the folder are listed");
    if (title && check(pick >= 0, "the item to look at is listed")) {
        pin_shell_store_result(pick, &g);
        struct pin_store_detail d;
        int r;
        WAIT((r = pin_shell_store_detail_at(s, g.id, &d)) != 1, 15000);
        check(r == 0 && !strcmp(d.s.id, g.id), "its detail page loads");
        printf("    detail: \"%s\" by %s, %s\n", d.s.title, d.s.creator_name, d.s.category);
    }
    printf("  bridges open: %d, longest bridge poll %u us, longest shell frame %u us\n", ps_bridge_open_count(), ps_bridge_longest_poll_us(), frame_max_us);
}

// ---- get <bridge id> <title>: prepare, download, install
static volatile int saw_prepare;
static void busy_watch(void) { }
static void t_get(const char *id, const char *title, int update)
{
    pin_shell_set_busy_hook(busy_watch);
    int s = bridge_store(id);
    if (!check(s >= 0, "the bridge is in the list of stores")) return;
    pin_shell_store_browse("", "", "");
    struct pin_store_info si;
    WAIT((pin_shell_store_info(s, &si), si.state == PIN_STORE_READY || si.state == PIN_STORE_ERROR), 30000);
    struct pin_store_game g;
    int pick = -1;
    for (int i = 0; i < pin_shell_store_result_count(); i++) {
        pin_shell_store_result(i, &g);
        if (pin_shell_store_result_store(i) == s && !strcmp(g.title, title)) pick = i;
    }
    if (!check(pick >= 0, "the item is listed")) return;
    pin_shell_store_result(pick, &g);
    char gid[65];
    snprintf(gid, sizeof gid, "%s", g.id);
    int before = pinsys_installed_version(gid);
    struct pin_dl_status ds;
    check((update ? pin_shell_store_update(gid) : pin_shell_store_get_from(s, gid)) == 0, update ? "the update is queued" : "the item is queued");
    WAIT((pin_shell_download_status(gid, &ds), ds.state == PIN_DL_DONE || ds.state == PIN_DL_FAILED), 60000);
    if (!check(ds.state == PIN_DL_DONE, update ? "the update installs" : "the bridged item installs")) printf("    %s\n", ds.error);
    settle(300);
    int ai = app_index(gid);
    struct pin_app_info a;
    check(ai >= 0 && !pin_shell_app_get(ai, &a) && !strcmp(a.type, "game") && a.format[0], "it is installed as an engine-run game");
    check(ai >= 0 && pin_shell_app_origin(ai) == s, "its origin is the bridge store");
    char sid[40], url[128], want[140];
    snprintf(want, sizeof want, "bridge://%s", id);
    check(!pinsys_game_origin_info(gid, sid, url) && !strcmp(url, want), "the origin record names the bridge");
    int after = pinsys_installed_version(gid);
    printf("  %s: v%d -> v%d, format %s, origin %s (%s)\n", gid, before, after, ai >= 0 ? a.format : "?", url, sid);
    if (update) check(after > before, "the installed version went up");
    printf("ITEM %s %d\n", gid, after);
    printf("  longest bridge poll %u us, longest shell frame %u us (the frame includes the install's file writes)\n", ps_bridge_longest_poll_us(), frame_max_us);
}

// ---- nested <probe bridge id>: the script's own HTTP request is started from inside http_poll()
static void t_nested(const char *id)
{
    pin_shell_set_busy_hook(busy);
    settle(200);
    int s = bridge_store(id);
    if (!check(s >= 0, "the probe bridge is listed")) return;
    struct pin_dl_status ds;
    // "url": fetch() adds a file by URL -> the bridge host starts an http_req while
    // http_poll() is running the scheme handler; the same http_poll() loop then downloads it.
    check(pin_shell_store_get_from(s, "bridged.probe.url") == 0, "queued");
    WAIT((pin_shell_download_status("bridged.probe.url", &ds), ds.state == PIN_DL_DONE || ds.state == PIN_DL_FAILED), 60000);
    if (!check(ds.state == PIN_DL_DONE, "a script's own download, started inside http_poll(), completes and the item installs")) printf("    %s\n", ds.error);
    size_t len = 0;
    char *rom = pinsys_card_read("pinstant/games/bridged.probe.url/content/dl.nes", &len);
    check(rom && len == 4 + 256 * 64 && !memcmp(rom, "NES\x1a", 4), "the installed file is what the source served (16,388 bytes)");
    free(rom);
    // and a script's http.get while two other requests to the same bridge are in flight
    pin_shell_store_browse("get http://127.0.0.1:1/never", "", "");
    struct pin_store_info si;
    WAIT((pin_shell_store_info(s, &si), si.state == PIN_STORE_READY || si.state == PIN_STORE_ERROR), 30000);
    printf("  store %d state %d error \"%s\"\n", s, si.state, si.error);
    check(si.state == PIN_STORE_READY, "a failed http.get inside list() is the script's to handle; the list still answers");
}

// ---- rules <bridge id> <package> <want: ok|refuse> <as: store|inbox>
static void t_rules(const char *id, const char *pkg, const char *want, const char *as)
{
    int s = id[0] == '-' ? 0 : bridge_store(id);
    if (s < 0) { check(0, "the bridge is listed"); return; }
    pinsys_store_use(s);
    int r = pinsys_install_package(pkg, PINSYS_INSTALL_FORCE | (!strcmp(as, "store") ? PINSYS_INSTALL_FROM_STORE : 0), 0, 0);
    printf("  %s -> %d %s\n", pkg, r, r < 0 ? pinsys_last_error() : "installed");
    char what[200];
    snprintf(what, sizeof what, "%s: %s", pkg, !strcmp(want, "ok") ? "installs" : "is refused");
    check(!strcmp(want, "ok") ? r == 0 : r < 0, what);
    pinsys_store_use(0);
}

// ---- privacy: what the dashboard does with every installed app, and the web hello
static void t_privacy(void)
{
    pin_shell_set_busy_hook(busy);
    settle(200);
    list_stores();
    pin_shell_store_browse("", "", "");
    WAIT(pin_shell_store_result_count() >= 0, 15000);
    settle(500);
    struct pin_app_info a;
    for (int pass = 0; pass < 3; pass++) {
        for (int i = 0; i < pin_shell_app_count(); i++) {
            if (pin_shell_app_get(i, &a)) continue;
            struct pin_store_detail d;
            pin_shell_store_detail(a.id, &d);                      // the library's "more about this"
            for (int k = 0; k < PIN_ART_KINDS; k++) pin_shell_store_art(a.id, k);   // missing art is asked of a store
            if (!pass) printf("  installed %s (%s) origin %d\n", a.id, a.type, pin_shell_app_origin(i));
        }
        settle(700);
    }
#ifdef PIN_SHELL_HAS_WEB
    check(pin_shell_web_start() == 0, "the web-store link starts (hello is sent)");
    pin_shell_web_hello();
    settle(1500);
    pin_shell_web_stop();
#endif
    settle(300);
}

// ---- removed <bridge id> <bridged game id>: the package folder was deleted (the storage screen's uninstall)
static void t_removed(const char *id, const char *gid)
{
    settle(500);
    list_stores();
    check(bridge_store(id) < 0 && pin_shell_store_count() == 1, "the bridge's store entry is gone");
    char p[200];
    struct pin_stat st;
    snprintf(p, sizeof p, "pinstant/cache/bridge/%s", id);
    check(__pin_abi->fs_stat(PIN_ROOT_CARD, p, &st) == PIN_E_NOENT, "its cache is gone");
    snprintf(p, sizeof p, "pinstant/system/bridges/%s.check.json", id);
    check(__pin_abi->fs_stat(PIN_ROOT_CARD, p, &st) == PIN_E_NOENT, "its update-check record is gone");
    int ai = app_index(gid);
    check(ai >= 0, "a game installed through it stays installed");
    check(ai >= 0 && pin_shell_app_origin(ai) == -1, "that game's store now shows as removed (no updates)");
    http_req r;
    char url[160];
    snprintf(url, sizeof url, "bridge://%s/api/v1/store", id);
    http_req_init(&r, "GET", url);
    int e = http_request(&r);
    DWORD t0 = GetTickCount();
    while (r.running && GetTickCount() - t0 < 5000) { pinsys_poll(); Sleep(2); }
    printf("  request to the removed bridge: start %d, status %d, err %d\n", e, r.status, r.err);
    check(e == HTTP_OK && r.status == 502, "a request to a bridge that is not installed is answered 502");
}

// ---- broken <bridge id>: the script fails -> the store shows an error, the shell keeps running
static void t_broken(const char *id)
{
    settle(100);
    int s = bridge_store(id);
    if (!check(s >= 0, "the bridge is in the list of stores")) return;
    pin_shell_store_browse("", "", "");
    struct pin_store_info si;
    WAIT((pin_shell_store_info(s, &si), si.state == PIN_STORE_ERROR || si.state == PIN_STORE_READY), 30000);
    list_stores();
    check(si.state == PIN_STORE_ERROR && si.error[0], "a bridge whose script fails shows as a store error with the reason");
    char why[96];
    check(ps_bridge_failing(s, why, sizeof why) > 0, "the shell counts it as failing");
    pin_shell_store_info(0, &si);
    check(si.state == PIN_STORE_READY, "the default store is unaffected");
}

// ---- scheme: what the address means to the HTTP client
static void t_scheme(void)
{
    http_req r;
    http_req_init(&r, "GET", "bridge://not a valid id/api/v1/store");
    check(http_request(&r) == HTTP_ERR_URL, "a malformed bridge address is a bad URL");
    http_set_scheme(0);                                    // a program that is not a shell: no handler
    http_req_init(&r, "GET", "bridge://org.pinstant.bridge.folder/api/v1/store");
    int e = http_request(&r);
    printf("  without the shell's handler: %d\n", e);
    check(e == HTTP_ERR_URL, "without the shell's handler every bridge address is a bad URL");
    ps_bridge_init();
}

// ---- cadence <bridge id>: update checks of bridged games, once per check_hours, back-off on failure
static void t_cadence(const char *id)
{
    settle(200);
    int s = bridge_store(id);
    if (!check(s >= 0, "the bridge is in the list of stores")) return;
    char p[200], js[96];
    snprintf(p, sizeof p, "pinstant/system/bridges/%s.check.json", id);
    __pin_abi->fs_remove(PIN_ROOT_CARD, p);
    ps_bridge_sweep_begin();
    check(ps_bridge_sweep_allows(s) == 1, "never checked: due");
    check(ps_bridge_sweep_allows(0) == 1, "an ordinary store is not rate-limited here");
    ps_bridge_sweep_end();
    size_t len = 0;
    char *rec = pinsys_card_read(p, &len);
    printf("  record: %s", rec ? rec : "(none)\n");
    check(rec && strstr(rec, "\"fails\":0"), "the sweep's time is recorded on the card");
    free(rec);
    ps_bridge_sweep_begin();
    check(ps_bridge_sweep_allows(s) == 0, "checked just now: not due again");
    ps_bridge_sweep_end();
    int64_t now = (int64_t)time(0);
    ps_bridge_forget(id);
    snprintf(js, sizeof js, "{\"at\":%lld,\"fails\":0}\n", (long long)(now - 25 * 3600));
    pinsys_card_write(p, js, strlen(js));
    ps_bridge_sweep_begin();
    check(ps_bridge_sweep_allows(s) == 1, "25 hours later: due");
    ps_bridge_sweep_end();
    ps_bridge_forget(id);
    snprintf(js, sizeof js, "{\"at\":%lld,\"fails\":2}\n", (long long)(now - 25 * 3600));
    pinsys_card_write(p, js, strlen(js));
    ps_bridge_sweep_begin();
    check(ps_bridge_sweep_allows(s) == 0, "25 hours after two failed sweeps: not yet (the wait is 96 hours)");
    ps_bridge_sweep_end();
    ps_bridge_forget(id);
    snprintf(js, sizeof js, "{\"at\":%lld,\"fails\":2}\n", (long long)(now - 97 * 3600));
    pinsys_card_write(p, js, strlen(js));
    ps_bridge_sweep_begin();
    check(ps_bridge_sweep_allows(s) == 1, "97 hours after two failed sweeps: due");
    ps_bridge_sweep_end();
}

// ---- idle <bridge id>: the bridge is closed after a minute without requests (the test shortens the minute)
static void t_idle(const char *id)
{
    int s = bridge_store(id);
    pin_shell_store_browse("", "", "");
    struct pin_store_info si;
    WAIT((pin_shell_store_info(s, &si), si.state == PIN_STORE_READY || si.state == PIN_STORE_ERROR), 30000);
    check(ps_bridge_open_count() == 1, "the bridge is open after a request");
    DWORD t0 = GetTickCount();
    while (ps_bridge_open_count() && GetTickCount() - t0 < 8000) { frame(); Sleep(5); }
    printf("  closed after %lu ms idle\n", (unsigned long)(GetTickCount() - t0));
    check(ps_bridge_open_count() == 0, "it is closed again when idle (script memory freed)");
    pin_shell_store_browse("x", "", "");
    WAIT(ps_bridge_open_count() == 1, 5000);
    check(ps_bridge_open_count() == 1, "the next request opens it again");
    ps_bridge_close_all();
    check(ps_bridge_open_count() == 0, "launching a game closes every bridge at once");
}

// ---- auto <bridge id> <game id>: the idle updater finds the newer version and installs it by itself
static void t_auto(const char *id, const char *gid, int expect_none)
{
    int s = bridge_store(id);
    if (!check(s >= 0, "the bridge is in the list of stores")) return;
    int before = pinsys_installed_version(gid);
    check(before > 0, "the bridged game is installed");
    pin_shell_auto_games_set(1);
    pin_shell_auto_games_idle(1);                      // the dashboard says: nobody is using the console
    char txt[96];
    int seen_busy = 0, prog = 0;
    DWORD t0 = GetTickCount();
    if (expect_none) {                                 // inside the bridge's waiting time: no check, no update
        while (GetTickCount() - t0 < 6000) { frame(); Sleep(1); }
        check(pinsys_installed_version(gid) == before, "the idle updater leaves the game alone (the bridge was checked today)");
        pin_shell_auto_games_idle(0);
        return;
    }
    while (pinsys_installed_version(gid) == before && GetTickCount() - t0 < 90000) {
        frame();
        if (pin_shell_auto_games_status(txt, sizeof txt, &prog)) seen_busy = 1;
        Sleep(1);
    }
    int after = pinsys_installed_version(gid);
    printf("  %s: v%d -> v%d after %lu ms, nothing asked for it\n", gid, before, after, (unsigned long)(GetTickCount() - t0));
    check(after > before, "the idle updater installed the newer version by itself");
    check(seen_busy, "it reported \"Updating ...\" while it worked");
    settle(300);
    char sid[40], url[128], want[140];
    snprintf(want, sizeof want, "bridge://%s", id);
    check(!pinsys_game_origin_info(gid, sid, url) && !strcmp(url, want), "the origin record still names the bridge");
    int ai = app_index(gid);
    struct pin_app_info a;
    check(ai >= 0 && !pin_shell_app_get(ai, &a) && !strcmp(a.type, "game") && a.format[0], "it is still an engine-run game");
    // a second pass in the same run finds nothing to do
    DWORD t1 = GetTickCount();
    while (GetTickCount() - t1 < 2500) { frame(); Sleep(2); }
    check(pinsys_installed_version(gid) == after, "and it is left alone afterwards");
    pin_shell_auto_games_idle(0);
    printf("  longest bridge poll %u us, longest shell frame %u us\n", ps_bridge_longest_poll_us(), frame_max_us);
}

// ---- cats <bridge id> <want in bridge, comma list> <not in bridge>: the category row follows the store browsed
static void t_cats(const char *id, const char *want, const char *other)
{
    int s = bridge_store(id);
    if (!check(s >= 0, "the bridge is in the list of stores")) return;
    struct pin_store_info si;
    pin_shell_store_browse_in(-1, "", "", "");
    WAIT((pin_shell_store_info(s, &si), si.state == PIN_STORE_READY || si.state == PIN_STORE_ERROR), 30000);
    settle(800);
    int all = pin_shell_store_category_count(), has_other = 0, has_mine = 0;
    printf("  all stores:");
    for (int i = 0; i < all; i++) { const char *c = pin_shell_store_category(i); printf(" [%s]", c); if (!strcmp(c, other)) has_other = 1; if (strstr(want, c)) has_mine = 1; }
    printf("\n");
    check(has_other && has_mine, "with every store shown, the categories of all of them are offered");
    pin_shell_store_browse_in(s, "", "", "");
    settle(300);
    int n = pin_shell_store_category_count(), bad = 0;
    char got[256] = "";
    for (int i = 0; i < n; i++) {
        const char *c = pin_shell_store_category(i);
        if (!strcmp(c, other)) bad = 1;
        snprintf(got + strlen(got), sizeof got - strlen(got), "%s%s", i ? "," : "", c);
    }
    printf("  inside the bridge: %s\n", got);
    check(!bad, "inside the bridge, the default store's categories are not offered");
    check(!strcmp(got, want), "inside the bridge, the row is the bridge's own sections");
    pin_shell_store_browse_in(0, "", "", "");
    settle(300);
    n = pin_shell_store_category_count();
    check(n == 1 && !strcmp(pin_shell_store_category(0), other), "inside the default store, only its own");
    pin_shell_store_browse_in(-1, "", "", "");
}

int main(int argc, char **argv)
{
    if (argc < 3) { fprintf(stderr, "usage: card cmd ...\n"); return 2; }
    setvbuf(stdout, 0, _IONBF, 0);
    host_abi_init();
    host_shell_abi_init();
    host_set_card(argv[1]);
    pin_shell_set_busy_hook(busy);
    const char *cmd = argv[2];
    #define ARG(i) (argc > (i) ? argv[i] : "")
    if (!strcmp(cmd, "install")) t_install(ARG(3));
    else if (!strcmp(cmd, "browse")) t_browse(ARG(3), atoi(ARG(4)), argc > 5 ? argv[5] : 0, 0);
    else if (!strcmp(cmd, "offline")) t_browse(ARG(3), atoi(ARG(4)), 0, 1);
    else if (!strcmp(cmd, "get")) t_get(ARG(3), ARG(4), 0);
    else if (!strcmp(cmd, "update")) t_get(ARG(3), ARG(4), 1);
    else if (!strcmp(cmd, "nested")) t_nested(ARG(3));
    else if (!strcmp(cmd, "rules")) t_rules(ARG(3), ARG(4), ARG(5), ARG(6));
    else if (!strcmp(cmd, "privacy")) t_privacy();
    else if (!strcmp(cmd, "removed")) t_removed(ARG(3), ARG(4));
    else if (!strcmp(cmd, "broken")) t_broken(ARG(3));
    else if (!strcmp(cmd, "scheme")) t_scheme();
    else if (!strcmp(cmd, "cadence")) t_cadence(ARG(3));
    else if (!strcmp(cmd, "idle")) t_idle(ARG(3));
    else if (!strcmp(cmd, "auto")) t_auto(ARG(3), ARG(4), !strcmp(ARG(5), "none"));
    else if (!strcmp(cmd, "cats")) t_cats(ARG(3), ARG(4), ARG(5));
    else { fprintf(stderr, "unknown cmd\n"); return 2; }
    printf("%s (%d failures)\n", fails ? "FAILED" : "passed", fails);
    return fails ? 1 : 0;
}
