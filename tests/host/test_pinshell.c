// test_pinshell.c - host test of libpinshell (pin_shell.h): installed apps +
// art from a fake card, store browse/detail/art/creators against a live
// marketplace, a store download + install, and the start of the device
// sign-in. Driven by run_pinshell_tests.py:  test_pinshell <card> <cmd>
//   apps            installed list + art
//   store <id>      browse, categories, detail (+ screenshot), store art, creator
//   get <id>        download + install <id> through pin_shell_store_get
//   signin          start the device-code flow (expects DEVICE_CODE), cancel
//   send            send to console (7c) against run_send_test.py's fake store
// The server comes from <card>/pinstant/account.json "server".
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The Pinstant SDK authors
#define _CRT_SECURE_NO_WARNINGS
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>
#include <pinstant/pin_shell.h>
#ifdef PINHOST_USE_HTTPS
#include <pinstant/pin_http.h>
#endif
#include "pinshell_int.h"                // PIN_SHELL_PROPOSE_05: the proposed 0.5 systems/tags API

void host_abi_init(void);
void host_set_card(const char *p);
void host_shell_abi_init(void);

static int fails, busy_calls;
static void check(int ok, const char *what)
{
    printf("  %s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) fails++;
}
static void busy(void) { busy_calls++; }

#define WAIT(cond, ms) do { DWORD t0_ = GetTickCount(); \
    while (!(cond) && GetTickCount() - t0_ < (DWORD)(ms)) { pin_shell_poll(); Sleep(10); } } while (0)

static int has_alpha(struct pin_image g)
{
    for (int i = 0; i < g.w * g.h; i++) if ((g.pixels[i] >> 24) != 0xFF) return 1;
    return 0;
}

static void t_apps(void)
{
    pin_shell_poll();
    int n = pin_shell_app_count();
    printf("  %d app(s)\n", n);
    check(n >= 1, "installed apps listed");
    struct pin_app_info a;
    int hello = -1;
    for (int i = 0; i < n; i++)
        if (!pin_shell_app_get(i, &a) && !strcmp(a.id, "com.pinstant.sample.hello")) hello = i;
    check(hello >= 0, "sample hello is in the list");
    if (hello < 0) return;
    pin_shell_app_get(hello, &a);
    printf("  %s \"%s\" v%d (%s) by %s, %s, PEGI %d, %llu bytes\n", a.id, a.title, a.version, a.version_name,
           a.creator_name, a.category, a.age_value, (unsigned long long)a.size_bytes);
    check(!strcmp(a.title, "Hello Pinstant") && a.version >= 1 && a.size_bytes > 0 && a.playable, "manifest fields");
    static const char *kn[] = { "icon", "hero", "logo", "card", "cover" };
    for (int k = 0; k < PIN_ART_KINDS; k++) {
        struct pin_image g = pin_shell_app_art(hello, k);
        char what[64];
        printf("  art %-5s %dx%d\n", kn[k], g.w, g.h);
        snprintf(what, sizeof what, "%s art decoded", kn[k]);
        check(g.pixels && g.w > 0 && g.h > 0, what);
    }
    struct pin_image ic = pin_shell_app_art(hello, PIN_ART_ICON);
    check(ic.w == 512 && ic.h == 512, "icon is 512x512");
    check(ic.pixels == pin_shell_app_art(hello, PIN_ART_ICON).pixels, "art is cached");
    struct pin_image lg = pin_shell_app_art(hello, PIN_ART_LOGO);
    check(lg.pixels && has_alpha(lg), "logo keeps its alpha");
    uint32_t gen = pin_shell_apps_generation();
    pin_shell_poll();
    check(gen == pin_shell_apps_generation(), "apps generation stable without changes");
    char id[65];
    int st;
    extern int host_shell_stay, host_shell_scans;
    int scans = host_shell_scans;
    host_shell_stay = 1;
    check(pin_shell_launch(a.id) == 1, "staying shell returned");
    Sleep(1050);
    pin_shell_poll();
    check(!pin_shell_app_get(hello, &a) && a.last_played > 0 && host_shell_scans == scans,
          "last played updated without rescanning the library");
    host_shell_stay = 2;
    check(pin_shell_launch(a.id) == 1, "staying shell returned after a library edit");
    pin_shell_poll();
    check(host_shell_scans > scans, "changed library rescanned");
    host_shell_stay = 0;
    check(pin_shell_launch(a.id) < 0 && pin_shell_launch_error()[0], "launch refused on the host with a message");
    check(pin_shell_last_run(id, sizeof id, &st) < 0, "no last run after a normal start");
    struct pin_shell_card_info ci;
    pin_shell_card_info(&ci);
    check(ci.state == PIN_CARD_READY && ci.fs == PIN_FS_FAT32, "card READY / FAT32");
}

static void t_store(const char *want)
{
    struct pin_shell_net_info ni;
    pin_shell_net(&ni);
    printf("  net state %d ip %s server %s\n", ni.state, ni.ip, ni.server);
    check(ni.state == PIN_NET_ONLINE && ni.server[0], "network online, server known");
    pin_shell_store_browse("", "", "");
    WAIT(pin_shell_store_result_count() >= 0 && pin_shell_store_category_count() > 0, 15000);
    int n = pin_shell_store_result_count();
    printf("  store state %d, %d result(s), %d categories, error \"%s\"\n", pin_shell_store_state(), n,
           pin_shell_store_category_count(), pin_shell_store_error());
    check(pin_shell_store_state() == PIN_STORE_READY && n > 0, "store browse");
    check(pin_shell_store_category_count() > 0 && pin_shell_store_category(0)[0], "categories");
    pin_shell_net(&ni);
    check(ni.server_ok, "server_ok after a reply");
    struct pin_store_game g;
    int found = -1;
    for (int i = 0; i < n; i++) {
        pin_shell_store_result(i, &g);
        printf("    %s \"%s\" v%d %s by %s (%s), rating %d/%d, %llu bytes\n", g.id, g.title, g.latest_version,
               g.category, g.creator_name, g.creator_id, g.rating_x10, g.rating_count, (unsigned long long)g.size_bytes);
        if (!strcmp(g.id, want)) found = i;
    }
    check(found >= 0, "expected game in the results");
#ifdef PIN_SHELL_HAS_NEWEST
    WAIT(pin_shell_store_newest_count() >= 0, 15000);
    int nn = pin_shell_store_newest_count();
    check(nn > 0 && nn <= n, "newest: some of the store's games (sort=updated)");
    check(nn <= 0 || (pin_shell_store_newest(0, &g) == 0 && g.id[0]), "newest: entry 0 is a game");
    check(pin_shell_store_newest(nn, &g) == -1, "newest: past the end refused");
#endif
#ifdef PIN_SHELL_HAS_SYSTEMS
    check(pin_shell_store_compat(want) == 1, "store marks it compatible (X-Pinstant-ABI sent)");
    check(pin_shell_store_compat("no.such.game") == -1, "compat unknown for games not loaded");
#endif
    if (found >= 0) {
        pin_shell_store_result(found, &g);
        check(!strcmp(g.type, "game") && !g.format[0], "store game: type game, native (format \"\")");
    }
    // search with a query that matches nothing
    pin_shell_store_browse("zzzz-no-such-game-zzzz", "", "");
    check(pin_shell_store_result_count() == -1, "result count -1 while loading");
    WAIT(pin_shell_store_result_count() >= 0, 15000);
    check(pin_shell_store_result_count() == 0, "query with no match: 0 results");
    pin_shell_store_browse("", "", "");
    WAIT(pin_shell_store_result_count() >= 0, 15000);

    struct pin_store_detail d;
    int r;
    WAIT((r = pin_shell_store_detail(want, &d)) != 1, 15000);
    check(r == 0, "detail loaded");
    if (r == 0) {
        printf("  detail: \"%s\", %d link(s), %d shot(s), video %s\n  %.80s...\n", d.s.title, d.n_links, d.n_shots,
               d.video_url, d.description);
        check(d.description[0] != 0, "detail description");
#ifdef PIN_SHELL_HAS_LICENCE
        static struct pin_licence lic;
        static char ltx[4096];
        int lr = pin_shell_store_licence(0, want, &lic);
        check(lr == 0, "licence and links come with the detail");
        if (lr == 0) {
            int tn = pin_shell_store_licence_text(0, want, ltx, sizeof ltx);
            printf("  licence: \"%s\", %d link(s), %d part(s), text %d bytes (read %d)\n", lic.license, lic.n_links, lic.n_parts, lic.text_size, tn);
            for (int i = 0; i < lic.n_links; i++) printf("    %s (%s): %s\n", lic.links[i].label, lic.links[i].type, lic.links[i].url);
            check(lic.n_links == d.n_links || lic.n_links == PIN_LICENCE_MAX_LINKS || d.n_links == PIN_SHELL_MAX_LINKS, "same links as the detail");
            check(tn == (lic.text_size < (int)sizeof ltx - 1 ? lic.text_size : (int)sizeof ltx - 1), "licence text read");
        }
#endif
        if (d.n_shots > 0) {
            WAIT((pin_shell_store_detail(want, &d), d.shots[0].pixels != 0), 20000);
            printf("  screenshot 0: %dx%d\n", d.shots[0].w, d.shots[0].h);
            check(d.shots[0].pixels && d.shots[0].w > 0, "screenshot thumbnail decoded");
        }
    }
    struct pin_image ic, cd;
    WAIT((ic = pin_shell_store_art(want, PIN_ART_ICON)).pixels && (cd = pin_shell_store_art(want, PIN_ART_CARD)).pixels, 20000);
    ic = pin_shell_store_art(want, PIN_ART_ICON);
    cd = pin_shell_store_art(want, PIN_ART_CARD);
    printf("  store art icon %dx%d, card %dx%d\n", ic.w, ic.h, cd.w, cd.h);
    check(ic.pixels && ic.w == 256 && ic.h == 256, "store icon (PNG, 256 variant)");
    check(cd.pixels && cd.w == 640 && cd.h == 360, "store card (JPEG, 640 variant)");
    struct pin_store_game sg;
    pin_shell_store_result(found < 0 ? 0 : found, &sg);
    char name[64];
    WAIT(pin_shell_store_creator_name(sg.creator_id, name, sizeof name) == 0, 10000);
    check(pin_shell_store_creator_name(sg.creator_id, name, sizeof name) == 0 && name[0], "creator name");
    WAIT(pin_shell_store_creator_name("no-such-creator-xyz", name, sizeof name) == 0, 3000);
    check(pin_shell_store_creator_name("no-such-creator-xyz", name, sizeof name) < 0, "unknown creator: -1");
    check(pin_shell_library_state() == 0, "library: signed out");
}

static void t_get(const char *id)
{
    pin_shell_set_busy_hook(busy);
    WAIT(pin_shell_store_state() == PIN_STORE_READY, 15000);
    int before = pin_shell_app_count();
    uint32_t gen = pin_shell_apps_generation();
    check(pin_shell_store_get(id) == 0, "store_get queued");
    struct pin_dl_status s;
    pin_shell_download_status(id, &s);
    check(s.state == PIN_DL_QUEUED, "state QUEUED");
    WAIT((pin_shell_download_status(id, &s), s.state == PIN_DL_DONE || s.state == PIN_DL_FAILED), 60000);
    printf("  download state %d progress %d bytes %llu/%llu error \"%s\", busy hook ran %d times\n", s.state, s.progress,
           (unsigned long long)s.done_bytes, (unsigned long long)s.total_bytes, s.error, busy_calls);
    check(s.state == PIN_DL_DONE && s.progress == 1000, "download + install done");
    check(pin_shell_apps_generation() != gen && pin_shell_app_count() == before + 1, "installed list grew");
    struct pin_app_info a;
    int idx = -1;
    for (int i = 0; i < pin_shell_app_count(); i++) if (!pin_shell_app_get(i, &a) && !strcmp(a.id, id)) idx = i;
    check(idx >= 0, "new game listed");
    if (idx >= 0) {
        struct pin_image g = pin_shell_app_art(idx, PIN_ART_ICON);
        printf("  installed icon %dx%d\n", g.w, g.h);
        check(g.pixels != 0, "installed game's icon decodes");
    }
}

static void t_signin(void)
{
    struct pin_account a;
    pin_shell_account(&a);
    check(a.state == PIN_ACCT_SIGNED_OUT, "signed out at start");
    check(pin_shell_sign_in() == 0, "sign_in started");
    pin_shell_account(&a);
    check(a.state == PIN_ACCT_STARTING, "state STARTING");
    WAIT((pin_shell_account(&a), a.state != PIN_ACCT_STARTING), 15000);
    printf("  account state %d code %s url %s expires %d error \"%s\"\n", a.state, a.user_code, a.verify_url, a.expires_s, a.error);
    check(a.state == PIN_ACCT_DEVICE_CODE && a.user_code[0] && a.verify_url[0] && a.expires_s > 0, "device code shown");
    pin_shell_sign_in_cancel();
    pin_shell_account(&a);
    check(a.state == PIN_ACCT_SIGNED_OUT, "cancel -> signed out");
}

// Engines (6d) + systems/tags (6e proposal) on the card from engine_card.py.
static int app_find(const char *id, struct pin_app_info *a)
{
    for (int i = 0; i < pin_shell_app_count(); i++)
        if (!pin_shell_app_get(i, a) && !strcmp(a->id, id)) return i;
    return -1;
}

static void t_engines(void)
{
    pin_shell_poll();
    struct pin_app_info a;
    int nf = pin_shell_format_count();
    printf("  %d format(s)\n", nf);
    check(nf == 3, "formats: doom-wad, gb, nes");
    struct pin_format_info f;
    int nes = -1;
    for (int i = 0; i < nf; i++) {
        pin_shell_format_get(i, &f);
        printf("    %s \"%s\" default %d:", f.format, f.name, f.default_engine);
        for (int k = 0; k < f.n_engines; k++) printf(" %s(%s %s)", f.engines[k].id, f.engines[k].name, f.engines[k].version_name);
        printf("\n");
        if (!strcmp(f.format, "nes")) nes = i;
    }
    check(nes >= 0 && (pin_shell_format_get(nes, &f), f.n_engines == 2 && !strcmp(f.engines[f.default_engine].id, "org.test.nesa") &&
                       !strcmp(f.name, "NES") && !strcmp(f.engines[1].version_name, "1.7")), "nes: two engines, default nesa");
    check(pin_shell_format_get(nf, &f) < 0, "format_get out of range: -1");
    int gi = app_find("com.test.nesgame", &a);
    printf("  %s type %s format %s (%s) engine \"%s\" playable %d\n", a.id, a.type, a.format, a.format_name, a.engine_name, a.playable);
    check(gi >= 0 && !strcmp(a.type, "game") && !strcmp(a.format, "nes") && !strcmp(a.format_name, "NES") &&
          !strcmp(a.engine_name, "Alpha NES") && a.playable, "engine-run game: format, name, engine, playable");
    check(app_find("com.test.snesgame", &a) >= 0 && !strcmp(a.format, "snes") && !strcmp(a.format_name, "snes") &&
          !a.engine_name[0] && !a.playable, "no engine for snes: engine_name \"\", not playable");
    check(app_find("org.test.nesa", &a) >= 0 && !strcmp(a.type, "engine") && !a.format[0], "engines listed with type engine");
    check(app_find("com.pinstant.sample.hello", &a) >= 0 && !a.format[0] && !a.engine_name[0] && a.playable, "native game unchanged");
    uint32_t gen = pin_shell_apps_generation();
    check(pin_shell_format_set_default("nes", "org.test.nesb") == 0, "set_default nes -> nesb");
    check(pin_shell_apps_generation() != gen, "apps generation bumped");
    check(app_find("com.test.nesgame", &a) >= 0 && !strcmp(a.engine_name, "Beta NES") && !strcmp(a.format_name, "Famicom"),
          "game now runs on Beta NES (format named by it)");
    check(pin_shell_format_set_default("gb", "org.test.nesb") < 0, "set_default refused for an engine without the format");
    gen = pin_shell_apps_generation();
    pin_shell_poll();
    check(gen == pin_shell_apps_generation(), "generation stable without changes");
    char eid[65];
    int r;
    WAIT((r = pin_shell_store_engine_for("nes", eid, sizeof eid)) != 1, 15000);
    printf("  store_engine_for(nes) = %d \"%s\"\n", r, eid);
    check(r == 0 ? eid[0] != 0 : r == -1, "store_engine_for answers (found or none, not stuck loading)");
    check(pin_shell_store_engine_for("Bad Format!", eid, sizeof eid) == -1, "bad format id: -1");
#ifdef PIN_SHELL_HAS_SYSTEMS
    int ns = pin_shell_system_count();
    struct pin_system_info s;
    printf("  %d system(s)\n", ns);
    check(ns == 2, "systems: gb, nes");
    int si = -1;
    for (int i = 0; i < ns; i++) {
        pin_shell_system_get(i, &s);
        printf("    %s \"%s\" (%s) %s %d gen %d, %d game(s), engine %s\n", s.format, s.name, s.short_name, s.maker, s.year,
               s.generation, s.n_games, s.engine_name);
        if (!strcmp(s.format, "nes")) si = i;
    }
    pin_shell_format_set_default("nes", "org.test.nesa");     // the engine that ships the art
    check(si >= 0 && !pin_shell_system_get(si, &s) && !strcmp(s.name, "Nintendo Entertainment System") && s.year == 1985 &&
          s.n_games == 1 && !strcmp(s.engine_name, "Alpha NES"), "nes system info");
    struct pin_image ic = pin_shell_system_art(si, PIN_ART_ICON), hero = pin_shell_system_art(si, PIN_ART_HERO);
    printf("  system art icon %dx%d hero %dx%d\n", ic.w, ic.h, hero.w, hero.h);
    check(ic.pixels && ic.w == 512 && hero.pixels, "system art from the engine package");
    check(!pin_shell_system_art(si, PIN_ART_COVER).pixels, "no cover art for systems");
    gi = app_find("com.test.nesgame", &a);
    char tg[16][33];
    int nt = pin_shell_app_tags(gi, tg, 16);
    check(nt == 3 && !strcmp(tg[2], "emulated") && pin_shell_app_has_tag(gi, "homebrew"), "app tags + derived emulated");
    check(pin_shell_app_has_tag(app_find("com.pinstant.sample.hello", &a), "native"), "native tag");
    int ntag = pin_shell_tag_count();
    char t0[33];
    check(ntag == 5 && !pin_shell_tag_get(0, t0, sizeof t0) && !strcmp(t0, "emulated"), "tag list (sorted)");
    int idx[16];
    int n = pin_shell_apps_filter("nes", 0, idx, 16);
    check(n == 1 && (pin_shell_app_get(idx[0], &a), !strcmp(a.id, "com.test.nesgame")), "filter by system");
    n = pin_shell_apps_filter(0, "retro", idx, 16);
    check(n == 2, "filter by tag");
    n = pin_shell_apps_filter(0, 0, idx, 16);
    check(n == 4, "filter: all games, never engines");
#endif
}

#ifdef PIN_SHELL_HAS_STORES
// Several stores (7a): card/pinstant/system/stores.json = [live, fake, offline].
static void t_stores(const char *fake_url, const char *shared_id)
{
    pin_shell_set_busy_hook(busy);
    int ns = pin_shell_store_count();
    check(ns == 3, "three stores listed");
    pin_shell_store_browse("", "", "");
    WAIT(pin_shell_store_result_count() >= 0, 15000);
    struct pin_store_info si;
    WAIT((pin_shell_store_info(0, &si), si.state == PIN_STORE_READY) && (pin_shell_store_info(1, &si), si.state == PIN_STORE_READY) &&
         (pin_shell_store_info(2, &si), si.state == PIN_STORE_ERROR), 20000);
    for (int s = 0; s < ns; s++) {
        pin_shell_store_info(s, &si);
        printf("  store %d \"%s\" %s id=%s enabled %d default %d state %d results %d error \"%s\"\n", s, si.name, si.url, si.id,
               si.enabled, si.is_default, si.state, si.n_results, si.error);
    }
    pin_shell_store_info(2, &si);
    check(si.state == PIN_STORE_ERROR && si.error[0], "offline store: ERROR with a message");
    check(pin_shell_store_state() == PIN_STORE_READY, "store READY although one store is offline");
    int n = pin_shell_store_result_count(), fake_hello = -1, shared_live = -1, shared_fake = -1;
    char shared_title[64] = "";
    struct pin_store_game g;
    for (int i = 0; i < n; i++) {
        pin_shell_store_result(i, &g);
        int s = pin_shell_store_result_store(i);
        printf("    [%d] %s \"%s\"\n", s, g.id, g.title);
        if (!strcmp(g.id, "org.fake.hello") && s == 1) fake_hello = i;
        if (!strcmp(g.id, shared_id)) {
            if (s == 0) { shared_live = i; snprintf(shared_title, sizeof shared_title, "%s", g.title); }
            if (s == 1) shared_fake = i;
        }
    }
    check(fake_hello >= 0 && shared_live >= 0, "merged results from both live stores, tagged with their store");
    check(shared_fake >= 0 && shared_fake != shared_live, "same id on two stores: listed twice");
    struct pin_store_detail d;
    int r;
    WAIT((r = pin_shell_store_detail(shared_id, &d)) != 1, 15000);
    check(r == 0 && shared_title[0] && !strcmp(d.s.id, shared_id) && !strcmp(d.s.title, shared_title), "store-less detail of a shared id: the default store's");
    WAIT((r = pin_shell_store_detail_at(1, "org.fake.hello", &d)) != 1, 15000);
    check(r == 0 && !strcmp(d.description, "A game on the fake store."), "detail_at(fake store)");
    // install from the fake store
    struct pin_dl_status ds;
    check(pin_shell_store_get_from(1, "org.fake.hello") == 0, "get_from(fake) queued");
    WAIT((pin_shell_download_status("org.fake.hello", &ds), ds.state == PIN_DL_DONE || ds.state == PIN_DL_FAILED), 30000);
    check(ds.state == PIN_DL_DONE, "installed from the fake store");
    struct pin_app_info a;
    int ai = -1;
    for (int i = 0; i < pin_shell_app_count(); i++) if (!pin_shell_app_get(i, &a) && !strcmp(a.id, "org.fake.hello")) ai = i;
    check(ai >= 0 && pin_shell_app_origin(ai) == 1, "app origin = fake store");
    for (int i = 0; i < pin_shell_app_count(); i++)
        if (!pin_shell_app_get(i, &a) && !strcmp(a.id, "com.pinstant.sample.hello")) {
            check(pin_shell_app_origin(i) == PIN_SHELL_ORIGIN_SIDELOADED, "copied / pre-7a install: sideloaded");
            check(pin_shell_app_set_origin(i, 0) == 0 && pin_shell_app_origin(i) == 0, "link it to the default store");
        }
    // per-store sign-in
    struct pin_account ac;
    check(pin_shell_store_sign_in(1) == 0, "sign in to the fake store");
    WAIT((pin_shell_store_account(1, &ac), ac.state == PIN_ACCT_SIGNED_IN || ac.state == PIN_ACCT_ERROR), 20000);
    printf("  fake account state %d user \"%s\" error \"%s\"\n", ac.state, ac.user_name, ac.error);
    check(ac.state == PIN_ACCT_SIGNED_IN && !strcmp(ac.user_name, "Fake User"), "fake store: signed in");
    pin_shell_account(&ac);
    check(ac.state == PIN_ACCT_SIGNED_OUT, "default store still signed out");
    WAIT(pin_shell_library_state() == 2, 15000);
    check(pin_shell_library_count() == 1 && pin_shell_library_store(0) == 1, "library from the fake store's account");
    check(pin_shell_store_sign_out(1) == 0, "sign out of the fake store");
    WAIT((pin_shell_store_account(1, &ac), ac.state == PIN_ACCT_SIGNED_OUT), 10000);
    check(ac.state == PIN_ACCT_SIGNED_OUT && pin_shell_library_count() == 0, "signed out, library empty");
    // identity / list edits
    struct pin_store_identity id;
    WAIT((r = pin_shell_store_identity(fake_url, &id)) != 1, 10000);
    check(r == 0 && !strcmp(id.name, "Fake Store") && id.already_added, "identity of a listed store: already_added");
    check(pin_shell_store_add(fake_url, 0) == -1, "adding it again is refused");
    uint32_t gen = pin_shell_store_generation();
    check(pin_shell_store_rename(1, "Renamed") == 0 && (pin_shell_store_info(1, &si), !strcmp(si.name, "Renamed")), "rename");
    check(pin_shell_store_set_enabled(2, 0) == 0 && pin_shell_store_generation() != gen, "disable the offline store");
    check(pin_shell_store_remove(0) == -1, "the default store cannot be removed");
    pin_shell_store_browse_in(1, "", "", "");
    WAIT(pin_shell_store_result_count() >= 0, 15000);
    n = pin_shell_store_result_count();
    int only1 = n > 0;
    for (int i = 0; i < n; i++) only1 &= pin_shell_store_result_store(i) == 1;
    check(only1, "browse_in(fake): only its games");
    check(pin_shell_store_remove(1) == 0 && pin_shell_store_count() == 2, "remove the fake store");
    for (int i = 0; i < pin_shell_app_count(); i++)
        if (!pin_shell_app_get(i, &a) && !strcmp(a.id, "org.fake.hello")) check(pin_shell_app_origin(i) == -1 && a.playable, "its game stays (origin -1)");
}
#endif

// pin_shell.h 0.7: dashboard versions over PIN_ROOT_SYSTEM (env PINHOST_SYS
// = <sys>/system with shells/<self id>/1..3 and shell.json; the card root
// doubles as the shell's own folder: manifest.json version 3) + remote tools.
static void t_system(void)
{
    struct pin_shell_version v;
    int n = pin_shell_version_count();
    check(n == 3, "three installed versions");
    check(pin_shell_version_get(0, &v) == 0 && !strcmp(v.version, "3") && v.number == 3 && !strcmp(v.name, "1.3") &&
          v.running && v.active && !v.pinned, "0.7.1: newest first, version = folder number, name = version_name");
    check(pin_shell_version_get(2, &v) == 0 && !strcmp(v.version, "1") && !v.name[0] && !v.running && !v.active, "no version_name");
    {   // sizes: each version folder's files summed (subfolders too)
        struct pin_shell_version v1, v2;
        int ok = pin_shell_version_get(2, &v1) == 0 && pin_shell_version_get(1, &v2) == 0;
        printf("    sizes: v1 %llu, v2 %llu bytes\n", (unsigned long long)v1.size_bytes, (unsigned long long)v2.size_bytes);
        check(ok && v1.size_bytes > 0 && v2.size_bytes >= v1.size_bytes + 1000, "version sizes summed");
    }
    check(pin_shell_version_follow_latest() == 1, "shell.json \"latest\": follow latest");
    uint32_t g = pin_shell_versions_generation();
    check(pin_shell_version_pin("1.2") == -1, "0.7.1: no pinning by name (names can repeat)");
    check(pin_shell_version_pin("2") == 0 && pin_shell_version_follow_latest() == 0 && pin_shell_versions_generation() != g,
          "pin 2");
    check(pin_shell_version_get(1, &v) == 0 && v.active && v.pinned && pin_shell_version_get(0, &v) == 0 && v.running && !v.active,
          "pinned one is active, running one is not");
    check(pin_shell_version_pin("1") == 0 && pin_shell_version_get(2, &v) == 0 && v.active, "pin by number");
    check(pin_shell_version_pin("9.9") == -1, "pinning a version that is not installed is refused");
    check(pin_shell_version_set_follow_latest(1) == 0 && pin_shell_version_follow_latest() == 1 &&
          pin_shell_version_get(0, &v) == 0 && v.active, "always use the latest");
    check(pin_shell_version_set_follow_latest(0) == 0 && pin_shell_version_follow_latest() == 0 &&
          pin_shell_version_get(0, &v) == 0 && v.pinned, "follow latest off: pins the running version");
    check(pin_shell_version_progress() == -1, "no download running");
    // 0.7.1 remove: never the running (3, also pinned + active now)
    check(pin_shell_version_remove("3") == -1 && pin_shell_version_remove("9") == -1 && pin_shell_version_remove("x") == -1,
          "remove: running / missing / bad refused");
    check(pin_shell_version_remove("1") == 0 && pin_shell_version_count() == 2 && pin_shell_version_get(1, &v) == 0 &&
          !strcmp(v.version, "2"), "remove 1: gone from the list");
    check(pin_shell_version_pin("2") == 0 && pin_shell_version_remove("2") == -1, "remove: the pinned / next-start one refused");
    struct pin_remote_info ri;
    pin_shell_remote(&ri);
    check(!ri.enabled && ri.port == 7800 && ri.n_paired == 2 && !ri.pairing_code[0] && !strcmp(ri.ip, "192.168.0.10"), "remote: off");
    check(pin_shell_remote_set_enabled(1) == 0, "remote: enable");
    pin_shell_remote(&ri);
    check(ri.enabled && ri.listening && !strcmp(ri.pairing_code, "123456") && ri.code_expires_s == 300, "remote: on, pairing code");
    struct pin_remote_pc pc;
    check(pin_shell_remote_pc(1, &pc) == 0 && !strcmp(pc.name, "Laptop") && pc.paired == 1764900000, "remote: paired PC");
    check(pin_shell_remote_revoke("t1") == 0 && pin_shell_remote_revoke("t1") == -1 && pin_shell_remote_pc(1, &pc) == -1 &&
          pin_shell_remote_pc(0, &pc) == 0 && !strcmp(pc.id, "t2"), "remote: revoke");
    _putenv("PINHOST_SYS=");
    check(pin_shell_version_set_follow_latest(1) == 0 && pin_shell_version_count() == 1 &&
          pin_shell_version_get(0, &v) == 0 && !strcmp(v.version, "3") && !strcmp(v.name, "1.3") && v.running &&
          pin_shell_version_pin("1") == -1 && pin_shell_version_remove("3") == -1,
          "no system drive: only the running version, nothing to change");
}

#ifdef PIN_SHELL_HAS_SEND
// Send to console (7c proposal) against run_send_test.py's fake store: an
// upload that arrives on the second poll (decoded: 4x2 PNG), a cancel, an
// expired code, a damaged file (SHA-256 mismatch) and a refused start.
static int send_wait(struct pin_send_info *i, int ms)
{
    DWORD t0 = GetTickCount();
    for (;;) {
        pin_shell_poll();
        pin_shell_send_info(i);
        if (i->state != PIN_SEND_STARTING && i->state != PIN_SEND_WAITING && i->state != PIN_SEND_DOWNLOADING) return i->state;
        if (GetTickCount() - t0 > (DWORD)ms) return -1;
        Sleep(10);
    }
}

static void t_send(void)
{
    struct pin_send_info i;
    pin_shell_poll();
    check(pin_shell_send_start("Back ground") == -1, "send: bad kind refused");
    check(pin_shell_send_start("background") == 0, "send: started");
    pin_shell_send_info(&i);
    check(i.state == PIN_SEND_STARTING && !strcmp(i.kind, "background"), "send: STARTING");
    WAIT((pin_shell_send_info(&i), i.state != PIN_SEND_STARTING), 10000);
    printf("  code %s url %s expires %d\n", i.code, i.url, i.expires_in);
    check(i.state == PIN_SEND_WAITING && !strcmp(i.code, "ABC123") && strstr(i.url, "/u/ABC123") && i.expires_in > 590,
          "send: WAITING with code + url");
    int st = send_wait(&i, 20000);
    printf("  state %d file %s %s %dx%d %d bytes fit %s error \"%s\"\n", st, i.file_id, i.name, i.width, i.height, i.size, i.fit, i.error);
    check(st == PIN_SEND_DONE && !strcmp(i.file_id, "f1") && !strcmp(i.fit, "cover") && i.progress == 1000, "send: DONE");
    void *data = 0;
    size_t len = 0;
    check(pin_shell_send_take(&data, &len) == 0 && data && len == (size_t)i.size, "send: take");
    check(pin_shell_send_take(&data, &len) == -1, "send: take only once");
    struct pin_image im = pin_shell_image_decode(data, len);
    check(im.pixels && im.w == 4 && im.h == 2 && im.pixels[0] == 0xFFFF0000u && im.pixels[7] == 0xFF0000FFu, "send: decoded 4x2 PNG");
    pin_shell_image_free(&im);
    check(!im.pixels && !im.w, "send: image freed");
    im = pin_shell_image_decode("nope", 4);
    check(!im.pixels, "send: not an image");
    free(data);
    pin_shell_send_info(&i);
    check(i.state == PIN_SEND_IDLE, "send: IDLE after take");

    // the player leaves: the store hears the cancel
    check(pin_shell_send_start("background") == 0, "send 2: started");
    WAIT((pin_shell_send_info(&i), i.state == PIN_SEND_WAITING), 10000);
    pin_shell_send_cancel();
    pin_shell_send_info(&i);
    check(i.state == PIN_SEND_IDLE, "send 2: cancel -> IDLE");
    for (int k = 0; k < 100; k++) { pin_shell_poll(); Sleep(10); }

    // session 3: the store says expired
    check(pin_shell_send_start("background") == 0, "send 3: started");
    check(send_wait(&i, 10000) == PIN_SEND_EXPIRED, "send 3: EXPIRED");
    // session 4: the file does not match its X-Sha256
    check(pin_shell_send_start("background") == 0, "send 4: started");
    st = send_wait(&i, 10000);
    printf("  damaged: state %d error \"%s\"\n", st, i.error);
    check(st == PIN_SEND_FAILED && strstr(i.error, "damaged"), "send 4: damaged file refused");
    // session 5: rate limited
    check(pin_shell_send_start("background") == 0, "send 5: started");
    st = send_wait(&i, 10000);
    printf("  limited: state %d status %d error \"%s\"\n", st, i.error_status, i.error);
    check(st == PIN_SEND_FAILED && i.error_status == 429, "send 5: 429 reported");
}
#endif

#ifdef PIN_SHELL_HAS_WEB
// Web store commands (7b, 0.9 proposal) against run_web_test.py's fake store.
static void t_web(void)
{
    struct pin_web_cmd c[4] = {0};
    struct pin_web_info i;
    int got = 0;
    pin_shell_poll();
    check(pin_shell_web_next(&c[0]) == 0, "web: nothing before start");
    check(pin_shell_web_start() == 0, "web: started");
    WAIT((got += pin_shell_web_next(&c[got]), got >= 2), 10000);
    printf("  got %d: %s %d %s \"%s\" v%d, %s %d %s v%d\n", got, c[0].id, c[0].action, c[0].game, c[0].title, c[0].version,
           c[1].id, c[1].action, c[1].game, c[1].version);
    check(got == 2 && !strcmp(c[0].id, "c1") && c[0].action == PIN_WEB_INSTALL && !strcmp(c[0].game, "org.test.alpha") &&
          c[0].version == 3 && !strcmp(c[0].title, "Alpha") && c[0].expires > 0, "web: c1 install");
    check(!strcmp(c[1].id, "c2") && c[1].action == PIN_WEB_LAUNCH && c[1].version == 0, "web: c2 launch (version null)");
    for (int k = 0; k < 60; k++) { pin_shell_poll(); Sleep(10); }
    check(pin_shell_web_next(&c[2]) == 0, "web: each command once, bad signature / expired dropped");
    pin_shell_web_info(&i);
    printf("  state %d console %s dropped %u pending %d\n", i.state, i.console, i.dropped, i.pending);
    check(i.state == PIN_WEB_ONLINE && !strcmp(i.console, "17") && i.dropped == 2, "web: online, 2 dropped (once each)");
    check(pin_shell_web_report("nope", PIN_WEB_ACK, 0, "") == -1, "web: unknown id refused");
    check(pin_shell_web_report("c3", PIN_WEB_LAUNCHED, 0, "") == -1, "web: no late LAUNCHED for a dropped id (bad signature)");
    check(pin_shell_web_report("c1", PIN_WEB_ACK, 0, 0) == 0, "web: c1 ack");
    pin_shell_web_report("c1", PIN_WEB_DOWNLOADING, 10, 0);
    pin_shell_web_report("c1", PIN_WEB_DOWNLOADING, 20, 0);
    pin_shell_web_report("c1", PIN_WEB_DOWNLOADING, 30, 0);
    check(pin_shell_web_report("c1", PIN_WEB_INSTALLED, 100, 0) == 0, "web: c1 installed");
    check(pin_shell_web_report("c1", PIN_WEB_DOWNLOADING, 40, 0) == -1, "web: nothing after a final report");
    pin_shell_web_report("c2", PIN_WEB_ACK, 0, 0);
    check(pin_shell_web_report("c2", PIN_WEB_LAUNCHED, 0, 0) == 0, "web: c2 launched");
    check(pin_shell_web_flush(10000) == 0, "web: flush before the launch");
    check(pin_shell_web_report("c2", PIN_WEB_FAILED, 0, "the game didn't start") == 0, "web: FAILED after LAUNCHED (correction)");
    check(pin_shell_web_flush(10000) == 0, "web: correction sent");
    // c5 appears once c1 is installed, then the store cancels it
    got = 0;
    WAIT((got = pin_shell_web_next(&c[2])), 10000);
    check(got == 1 && !strcmp(c[2].id, "c5"), "web: c5 delivered");
    WAIT(pin_shell_web_cancelled("c5"), 10000);
    check(pin_shell_web_cancelled("c5") == 1 && pin_shell_web_cancelled("c1") == 0, "web: c5 cancelled at the store");
    pin_shell_web_hello();
    for (int k = 0; k < 100; k++) { pin_shell_poll(); Sleep(10); }
    pin_shell_web_stop();
    pin_shell_web_info(&i);
    check(i.state == PIN_WEB_OFF, "web: stopped");
    // After a restart (agent D): the launch went ahead but LAUNCHED didn't
    // get out; the next dashboard reports it late by id (c6 is still open at
    // the store; c2 is final there: 409, dropped quietly).
    check(pin_shell_web_report("c6", PIN_WEB_LAUNCHED, 0, "") == -1, "web: no late report while off");
    check(pin_shell_web_start() == 0, "web: started again");
    check(pin_shell_web_report("c6", PIN_WEB_LAUNCHED, 0, "") == 0, "web: late LAUNCHED by id after a restart");
    check(pin_shell_web_report("c2", PIN_WEB_LAUNCHED, 0, "") == 0, "web: late LAUNCHED for a final one is queued (store: 409)");
    check(pin_shell_web_report("c7", PIN_WEB_ACK, 0, "") == -1, "web: other reports by unknown id still refused");
    check(pin_shell_web_flush(10000) == 0, "web: late reports sent");
    pin_shell_web_stop();
}
#endif

int main(int argc, char **argv)
{
    if (argc < 3) { fprintf(stderr, "usage: card cmd [id]\n"); return 2; }
    setvbuf(stdout, 0, _IONBF, 0);
    host_abi_init();
    host_shell_abi_init();
    host_set_card(argv[1]);
#ifdef PINHOST_USE_HTTPS
    if (pin_http_enable_pinsys()) { fprintf(stderr, "HTTPS transport unavailable\n"); return 2; }
#endif
    const char *cmd = argv[2];
    if (!strcmp(cmd, "apps")) t_apps();
    else if (!strcmp(cmd, "store") && argc > 3) t_store(argv[3]);
    else if (!strcmp(cmd, "get") && argc > 3) t_get(argv[3]);
    else if (!strcmp(cmd, "signin")) t_signin();
    else if (!strcmp(cmd, "engines")) t_engines();
    else if (!strcmp(cmd, "system")) t_system();
#ifdef PIN_SHELL_HAS_SEND
    else if (!strcmp(cmd, "send")) t_send();
#endif
#ifdef PIN_SHELL_HAS_STORES
    else if (!strcmp(cmd, "stores") && argc > 3) t_stores(argv[3], argc > 4 ? argv[4] : "org.pinstant.snake");
#endif
#ifdef PIN_SHELL_HAS_WEB
    else if (!strcmp(cmd, "web")) t_web();
#endif
    else { fprintf(stderr, "unknown cmd\n"); return 2; }
    printf("%s (%d failures)\n", fails ? "FAILED" : "passed", fails);
    return fails ? 1 : 0;
}
