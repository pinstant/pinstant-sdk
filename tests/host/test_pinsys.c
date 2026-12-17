// test_pinsys.c - host tests for libpinsys (install, deltas, inbox, live
// marketplace requests). Driven by run_pinsys_tests.py.
// SPDX-License-Identifier: MIT
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pinstant/pin_abi.h>
#include <pinstant/pinsys.h>
#ifdef PINHOST_USE_HTTPS
#include <pinstant/pin_http.h>
#endif
#include "pinsys_int.h"                 // pinsys_store_engines_parse
void host_abi_init(void);
void host_set_card(const char *p);

extern const struct pin_abi *__pin_abi;     // host_abi.c
static uint32_t fake_major, fake_minor;
static int fake_sys_info(struct pin_sys_info *o)
{
    memset(o, 0, sizeof *o);
    o->size = sizeof *o;
    o->abi_major = fake_major;
    o->abi_minor = fake_minor;
    return 0;
}

int main(int argc, char **argv)
{
    if (argc < 3) { fprintf(stderr, "usage: card cmd args...\n"); return 2; }
    host_abi_init();
    host_set_card(argv[1]);
#ifdef PINHOST_USE_HTTPS
    if (pin_http_enable_pinsys()) { fprintf(stderr, "HTTPS transport unavailable\n"); return 2; }
#endif
    const char *cmd = argv[2];
    int r;
    if (!strcmp(cmd, "install")) {
        char id[65] = "";
        r = pinsys_install_package(argv[3], argc > 4 ? PINSYS_INSTALL_FORCE : 0, id, 0);
        printf("install %d %s %s\n", r, id, r ? pinsys_last_error() : "");
    } else if (!strcmp(cmd, "deltas")) {
        r = pinsys_apply_deltas(argv[3], (const char *const *)argv + 4, argc - 4, 0);
        printf("deltas %d %s\n", r, r ? pinsys_last_error() : "");
    } else if (!strcmp(cmd, "version")) {
        r = 0;
        printf("version %d\n", pinsys_installed_version(argv[3]));
    } else if (!strcmp(cmd, "inbox")) {
        r = pinsys_install_inbox(0);
        printf("inbox %d\n", r);
        r = r < 0;
    } else if (!strcmp(cmd, "update")) {           // update <server> <id>
        pinsys_init(argv[3]);
        r = pinsys_update_game(argv[4], 0);
        printf("update %d %s\n", r, r < 0 ? pinsys_last_error() : "");
        r = r < 0;
    } else if (!strcmp(cmd, "signin")) {           // signin <server>
        pinsys_init(argv[3]);
        struct pinsys_signin s;
        r = pinsys_signin_start("host test", &s);
        printf("signin %d code=%s url=%s interval=%d\n", r, s.user_code, s.verification_url, s.interval_s);
        if (!r) { r = pinsys_signin_poll(&s); printf("poll %d (pending=%d)\n", r, r == PINSYS_E_PENDING); r = r != PINSYS_E_PENDING; }
    } else if (!strcmp(cmd, "sync")) {             // sync <server> <id>  (needs card/pinstant/account.json)
        pinsys_init(argv[3]);
        r = pinsys_sync_saves(argv[4]);
        printf("sync %d %s\n", r, r < 0 ? pinsys_last_error() : "");
        r = r < 0;
    } else if (!strcmp(cmd, "abi") && argc > 4) {   // abi <server> <id> [M.m: fake kernel ABI, then get must refuse]
        if (argc > 5) {
            sscanf(argv[5], "%u.%u", &fake_major, &fake_minor);
            ((struct pin_abi *)__pin_abi)->sys_info = fake_sys_info;
        }
        pinsys_init(argv[3]);
        uint32_t ma, mi;
        pinsys_console_abi(&ma, &mi);
        char path[160], *js = 0;
        snprintf(path, sizeof path, "/api/v1/games/%s", argv[4]);
        int st = pinsys_api("GET", path, 0, 0, &js, 0);
        printf("abi %u.%u detail %d compatible=%s needs_console_update=%s\n", ma, mi, st,
               js && strstr(js, "\"compatible\":true") ? "true" : js && strstr(js, "\"compatible\":false") ? "false" : "absent",
               js && strstr(js, "\"needs_console_update\":true") ? "true" : "false");
        free(js);
        r = st != 200;
        if (argc > 5) {
            int g = pinsys_get_game(argv[4], 0);
            printf("get %d %s\n", g, g < 0 ? pinsys_last_error() : "");
            r |= g != PINSYS_E_CONSOLE;
        }
    } else if (!strcmp(cmd, "stores") && argc > 3) {   // stores <server> <step>...  (7a, one process)
        pinsys_init(argv[3]);
        r = 0;
        for (int a = 4; a < argc; a++) {
            const char *s = argv[a];
            int x = 0;
            if (!strcmp(s, "list")) {
                for (int i = 0; i < pinsys_store_count(); i++) {
                    struct pinsys_store st;
                    pinsys_store_get(i, &st);
                    printf("store %d|id=%s|name=%s|url=%s|enabled=%d|default=%d|signed_in=%d|user=%s|active=%d\n", i, st.id, st.name,
                           st.url, st.enabled, st.is_default, st.signed_in, st.user_name, pinsys_store_active() == i);
                }
                continue;
            } else if (!strcmp(s, "ident") && a + 1 < argc) {
                struct pinsys_store_identity id;
                x = pinsys_store_fetch_identity(argv[++a], &id);
                printf("ident %d|%s|%s|%s|%s|api=%d|features=%d\n", x, id.store_id, id.name, id.description, id.operator_name,
                       id.api_version, id.n_features);
                continue;
            } else if (!strcmp(s, "add") && a + 1 < argc) x = pinsys_store_add(argv[++a], 0);
            else if (!strcmp(s, "remove") && a + 1 < argc) x = pinsys_store_remove(atoi(argv[++a]));
            else if (!strcmp(s, "enable") && a + 2 < argc) { x = pinsys_store_set_enabled(atoi(argv[a + 1]), atoi(argv[a + 2])); a += 2; }
            else if (!strcmp(s, "rename") && a + 2 < argc) { x = pinsys_store_rename(atoi(argv[a + 1]), argv[a + 2]); a += 2; }
            else if (!strcmp(s, "refresh") && a + 1 < argc) x = pinsys_store_refresh(atoi(argv[++a]));
            else if (!strcmp(s, "use") && a + 1 < argc) x = pinsys_store_use(atoi(argv[++a]));
            else if (!strcmp(s, "get") && a + 1 < argc) x = pinsys_get_game(argv[++a], 0);
            else if (!strcmp(s, "update") && a + 1 < argc) x = pinsys_update_game(argv[++a], 0);
            else if (!strcmp(s, "sync") && a + 1 < argc) x = pinsys_sync_saves(argv[++a]);
            else if (!strcmp(s, "signout") && a + 1 < argc) x = pinsys_store_signout(atoi(argv[++a]));
            else if (!strcmp(s, "version") && a + 1 < argc) x = pinsys_installed_version(argv[++a]);
            else if (!strcmp(s, "uninstall") && a + 1 < argc) x = pinsys_uninstall(argv[++a], 0);
            else if (!strcmp(s, "link") && a + 2 < argc) { x = pinsys_game_set_origin(argv[a + 1], atoi(argv[a + 2])); a += 2; }
            else if (!strcmp(s, "origin") && a + 1 < argc) {
                char sid[40], u[128];
                const char *id = argv[++a];
                int rec = pinsys_game_origin_info(id, sid, u);
                printf("origin %s -> %d recorded=%d store_id=%s url=%s\n", id, pinsys_game_origin(id), !rec, sid, u);
                continue;
            } else if (!strcmp(s, "env") && a + 1 < argc) {   // env K=V: e.g. the card appears (PINHOST_NO_CARD=0)
                _putenv(argv[++a]);
                continue;
            } else if (!strcmp(s, "poll")) {                 // pinsys_poll after > 1 s (stores reload check)
                uint64_t t0 = __pin_abi->time_us();
                while (__pin_abi->time_us() - t0 < 1100000) __pin_abi->time_sleep_us(50000);
                pinsys_poll();
                continue;
            } else if (!strcmp(s, "loc")) {
                printf("loc %d\n", pinsys_stores_location());
                continue;
            } else if (!strcmp(s, "signin")) {
                struct pinsys_signin si;
                x = pinsys_signin_start("host test", &si);
                if (!x) x = pinsys_signin_poll(&si);
            } else { fprintf(stderr, "bad stores step %s\n", s); return 2; }
            printf("%s -> %d %s\n", s, x, x < 0 ? pinsys_last_error() : "");
        }
    } else if (!strcmp(cmd, "eng")) {              // eng <step>... (engine registry, run in one process)
        r = 0;
        for (int a = 3; a < argc; a++) {
            const char *s = argv[a];
            if (!strcmp(s, "dump")) {
                int n = pinsys_format_count();
                for (int i = 0; i < n; i++) {
                    struct pinsys_format f;
                    pinsys_format_get(i, &f);
                    printf("format %s|name=%s|kind=%d|default=%s|n_games=%d|engines=", f.format, f.name, f.kind,
                           pinsys_engine_for(f.format), f.n_games);
                    for (int k = 0; k < f.n_engines; k++)
                        printf("%s%s:%s:%s:%d:%d", k ? "," : "", f.engines[k].id, f.engines[k].name,
                               f.engines[k].version_name, f.engines[k].version, f.engines[k].format_api);
                    printf("|ext=");
                    for (int k = 0; k < f.n_extensions; k++) printf("%s%s", k ? "," : "", f.extensions[k]);
                    printf("\n");
                }
                for (int i = 0; i < pinsys_system_count(); i++) {
                    struct pinsys_format f;
                    pinsys_system_get(i, &f);
                    printf("system %s name=%s maker=%s year=%d gen=%d desc=%s icon=%s hero=%s logo=%s card=%s\n", f.format,
                           f.system.name, f.system.maker, f.system.year, f.system.generation, f.system.description,
                           f.system.media[0], f.system.media[1], f.system.media[2], f.system.media[3]);
                }
                char nf[8][33];
                int nn = pinsys_needed_formats(nf, 8);
                printf("needed");
                for (int i = 0; i < nn && i < 8; i++) printf(" %s", nf[i]);
                printf("\n");
                char tg[16][33];
                int nt = pinsys_tags(tg, 16);
                printf("tags");
                for (int i = 0; i < nt && i < 16; i++) printf(" %s", tg[i]);
                printf("\n");
                printf("gen %u\n", pinsys_formats_generation());
            } else if (!strcmp(s, "game") && a + 1 < argc) {       // game <id>
                const char *id = argv[++a];
                char f[33], tg[16][33], nm[32];
                int fr = pinsys_game_format(id, f, sizeof f);
                int nt = pinsys_game_tags(id, tg, 16);
                pinsys_format_name(f, nm, sizeof nm);
                printf("game %s rc=%d format=%s name=%s needs=%d tags=", id, fr, f, f[0] ? nm : "", pinsys_game_needs_engine(id));
                for (int i = 0; i < nt && i < 16; i++) printf("%s%s", i ? "," : "", tg[i]);
                printf("\n");
            } else if (!strcmp(s, "filter") && a + 2 < argc) {     // filter <system|-> <tag|->
                const char *sy = argv[a + 1], *tg = argv[a + 2];
                a += 2;
                char ids[16][65];
                int n = pinsys_games_filter(strcmp(sy, "-") ? sy : 0, strcmp(tg, "-") ? tg : 0, ids, 16);
                printf("filter %s %s ->", sy, tg);
                for (int i = 0; i < n && i < 16; i++) printf(" %s", ids[i]);
                printf("\n");
            } else if (!strcmp(s, "cart") && a + 2 < argc) {
                const char *id = argv[a + 1], *want = argv[a + 2];
                struct pinsys_engine e;
                int pinned = 0, duo = 0;
                int rc = !strcmp(want, "?") ? 0 : pinsys_game_set_engine(id, strcmp(want, "-") ? want : "");
                int ok = !pinsys_game_engine(id, &e, &pinned, &duo);
                printf("cart %d %s pinned=%d duo=%d\n", rc, ok ? e.id : "-", pinned, duo);
                a += 2;
            } else if (!strcmp(s, "set") && a + 2 < argc) {        // set <format> <engine|->
                int x = pinsys_format_set_default(argv[a + 1], strcmp(argv[a + 2], "-") ? argv[a + 2] : "");
                printf("set %s %s -> %d %s\n", argv[a + 1], argv[a + 2], x, x ? pinsys_last_error() : "");
                a += 2;
            } else if (!strcmp(s, "uninstall") && a + 1 < argc) {
                printf("uninstall %s -> %d\n", argv[a + 1], pinsys_uninstall(argv[a + 1], 0));
                a++;
            } else if (!strcmp(s, "store") && a + 2 < argc) {      // store <server> <format>
                pinsys_init(argv[a + 1]);
                struct pinsys_store_engine e[8];
                int n = pinsys_store_engines_for(argv[a + 2], e, 8);
                printf("store %s -> %d %s", argv[a + 2], n, n < 0 ? pinsys_last_error() : "");
                for (int i = 0; i < n && i < 8; i++) printf(" %s(%s)", e[i].id, e[i].format_name);
                printf("\n");
                if (n < 0) r = 1;
                a += 2;
            } else if (!strcmp(s, "parse") && a + 2 < argc) {      // parse <format> <host json file>
                FILE *fp = fopen(argv[a + 2], "rb");
                static char buf[1 << 16];
                size_t len = fp ? fread(buf, 1, sizeof buf - 1, fp) : 0;
                if (fp) fclose(fp);
                struct pinsys_store_engine e[8];
                int n = pinsys_store_engines_parse(buf, len, argv[a + 1], e, 8);
                printf("parse %s -> %d", argv[a + 1], n);
                for (int i = 0; i < n && i < 8; i++) printf(" %s(%s,v%d,%s)", e[i].id, e[i].title, e[i].latest_version, e[i].format_name);
                printf("\n");
                a += 2;
            } else { fprintf(stderr, "bad eng step %s\n", s); return 2; }
        }
    } else { fprintf(stderr, "unknown cmd\n"); return 2; }
    return r ? 1 : 0;
}
