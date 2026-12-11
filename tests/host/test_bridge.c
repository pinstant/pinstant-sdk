// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The Pinstant SDK authors
//
// Host unit tests for the store-bridge host's guards (runtime/libpinbridge):
// address and URL checks, the guarded transport (also through the real HTTP
// engine, with a resolver that answers with an inward address), path rules,
// manifest validation and the fixed manifest template.
// Run by tests/host/run_bridge_tests.py.
#include "bridge_int.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void host_abi_init(void);
uint64_t pin_time_us(void) { return __pin_abi->time_us(); }

static int fails;
static void check(int ok, const char *what)
{
    printf("  %s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) fails++;
}

static uint32_t ip(int a, int b, int c, int d)
{
    uint8_t x[4] = { (uint8_t)a, (uint8_t)b, (uint8_t)c, (uint8_t)d };
    uint32_t v;
    memcpy(&v, x, 4);
    return v;
}

// ---- a fake transport: counts connects; its resolver answers `answer`
static int base_connects;
static uint32_t answer;
static int f_resolve_start(void *c, const char *h) { (void)c; (void)h; return 0; }
static int f_resolve_result(void *c, int h, uint32_t *out) { (void)c; (void)h; *out = answer; return 1; }
static void f_resolve_cancel(void *c, int h) { (void)c; (void)h; }
static int f_connect(void *c, uint32_t i, uint16_t p, int tls, const char *host) { (void)c; (void)i; (void)p; (void)tls; (void)host; base_connects++; return PIN_E_REFUSED; }
static int f_state(void *c, int h) { (void)c; (void)h; return PIN_E_REFUSED; }
static long f_send(void *c, int h, const void *p, size_t n) { (void)c; (void)h; (void)p; (void)n; return -1; }
static long f_recv(void *c, int h, void *p, size_t n) { (void)c; (void)h; (void)p; (void)n; return -1; }
static void f_close(void *c, int h, int a) { (void)c; (void)h; (void)a; }
static uint32_t f_now(void *c) { (void)c; return (uint32_t)(__pin_abi->time_us() / 1000); }
static const struct http_transport fake = { 0, f_resolve_start, f_resolve_result, f_resolve_cancel, f_connect,
                                            f_state, f_send, f_recv, f_close, f_now };

static int req_done, req_err;
static void on_done(http_req *r, int err) { (void)r; req_done = 1; req_err = err; }

static int manifest_err(const char *js, const char *needle)
{
    struct pin_bridge_info bi;
    char err[300] = "";
    int r = pin_bridge_manifest_parse(js, strlen(js), &bi, 0, err, sizeof err);
    if (!needle) return r == 0;
    return r != 0 && strstr(err, needle) != 0;
}

#define GOOD_HEAD "{\"id\":\"org.example.bridge.t\",\"type\":\"bridge\",\"title\":\"T\",\"version\":1,"
#define GOOD_BRIDGE "\"bridge\":{\"api\":1,\"delivers\":[\"data\"],\"formats\":[\"nes\"],\"id_prefix\":\"bridged.t\",\"hosts\":[\"api.example.org\"],\"folders\":[\"games\"]}}"

int main(void)
{
    host_abi_init();
    printf("1. public addresses only\n");
    static const int bad[][4] = { {127,0,0,1}, {127,255,255,254}, {10,0,0,1}, {10,255,0,3}, {192,168,1,52}, {172,16,0,1}, {172,31,255,255},
                                  {169,254,169,254}, {100,64,0,1}, {100,127,255,255}, {0,0,0,0}, {224,0,0,251}, {239,255,255,250},
                                  {240,0,0,1}, {255,255,255,255}, {192,0,2,1}, {198,18,0,1}, {198,51,100,7}, {203,0,113,9}, {192,0,0,8} };
    static const int good[][4] = { {1,1,1,1}, {8,8,8,8}, {93,184,216,34}, {172,15,0,1}, {172,32,0,1}, {100,63,0,1}, {100,128,0,1},
                                   {169,253,1,1}, {192,167,1,1}, {192,169,1,1}, {11,0,0,1}, {223,255,255,1}, {198,17,0,1}, {198,20,0,1} };
    int ok = 1;
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) ok &= !br_ip_public(ip(bad[i][0], bad[i][1], bad[i][2], bad[i][3]));
    check(ok, "loopback, private, link-local, carrier NAT, multicast, reserved and test ranges are refused");
    ok = 1;
    for (size_t i = 0; i < sizeof good / sizeof good[0]; i++) ok &= br_ip_public(ip(good[i][0], good[i][1], good[i][2], good[i][3]));
    check(ok, "public addresses next to those ranges are allowed");

    printf("2. the guarded transport\n");
    struct http_transport guard;
    int unsafe = 0;
    br_guard_init(&guard, &fake, &unsafe);
    base_connects = 0;
    ok = 1;
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++)
        ok &= guard.connect(guard.ctx, ip(bad[i][0], bad[i][1], bad[i][2], bad[i][3]), 443, 1, "h") == PIN_E_ACCES;
    check(ok && base_connects == 0, "connect to an inward address is refused before any socket is made");
    guard.connect(guard.ctx, ip(93, 184, 216, 34), 443, 1, "h");
    check(base_connects == 1, "connect to a public address reaches the real transport");
    // the same through the real HTTP engine: the name is fine, the DNS answer is not
    static const int inward[][4] = { {127,0,0,1}, {192,168,1,52}, {169,254,169,254}, {10,0,0,7} };
    ok = 1;
    for (size_t i = 0; i < 4; i++) {
        static http_req r;
        answer = ip(inward[i][0], inward[i][1], inward[i][2], inward[i][3]);
        base_connects = 0;
        req_done = 0;
        http_req_init(&r, "GET", "https://looks-public.example.org/x");
        r.transport = &guard;
        r.max_retries = -1;
        r.on_done = on_done;
        int st = http_request(&r);
        for (int k = 0; k < 2000 && st == HTTP_OK && !req_done; k++) http_poll();
        ok &= st == HTTP_OK && req_done && req_err != HTTP_OK && base_connects == 0;
    }
    check(ok, "a public name whose DNS answer points inward never connects (HTTP engine, end to end)");
    unsafe = 1;
    base_connects = 0;
    guard.connect(guard.ctx, ip(127, 0, 0, 1), 80, 0, "h");
    check(base_connects == 1, "(the tests-only switch turns the address check off)");
    unsafe = 0;
    free(guard.ctx);

    printf("3. outbound addresses\n");
    struct pin_bridge_info bi;
    char err[300];
    const char *js = GOOD_HEAD GOOD_BRIDGE;
    check(pin_bridge_manifest_parse(js, strlen(js), &bi, 0, err, sizeof err) == 0, "a good manifest parses");
    struct br_url u;
    const char *why = "";
    check(br_url_check(&bi, 0, "https://api.example.org/a?b=1", &u, &why) == 0 && u.tls && u.port == 443, "a declared https host is allowed");
    check(br_url_check(&bi, 0, "https://API.Example.ORG/a", &u, &why) == 0, "... whatever the letter case");
    check(br_url_check(&bi, 0, "https://example.org/a", &u, &why) != 0, "an undeclared host is refused");
    check(br_url_check(&bi, 0, "https://api.example.org.evil.test/a", &u, &why) != 0, "a longer name that starts the same is refused");
    check(br_url_check(&bi, 0, "https://evil.test/?x=https://api.example.org/", &u, &why) != 0, "a declared host inside the query does not count");
    check(br_url_check(&bi, 0, "http://api.example.org/a", &u, &why) != 0, "plain http is refused");
    check(br_url_check(&bi, 0, "https://api.example.org:8443/a", &u, &why) != 0, "another port is refused");
    check(br_url_check(&bi, 0, "https://api.example.org@evil.test/a", &u, &why) != 0, "a user-name trick is refused");
    check(br_url_check(&bi, 0, "https://user:pw@api.example.org/a", &u, &why) != 0, "credentials in the address are refused");
    check(br_url_check(&bi, 0, "https://api.example.org/a b", &u, &why) != 0, "spaces and control characters are refused");
    check(br_url_check(&bi, 0, "https://api.example.org/a\r\nHost: evil.test", &u, &why) != 0, "a header injection attempt is refused");
    check(br_url_check(&bi, 0, "file:///etc/passwd", &u, &why) != 0 && br_url_check(&bi, 0, "bridge://x/", &u, &why) != 0, "other schemes are refused");
    check(br_url_check(&bi, 0, "//api.example.org/a", &u, &why) != 0, "scheme-relative addresses are refused");

    printf("4. paths\n");
    static const char *const bad_rel[] = { "..", "../x", "a/../../x", "a/..", "/abs", "C:\\x", "c:/x", "a\\b", "a//b", "", "a/\x01" };
    static const char *const good_rel[] = { "a", "a/b.nes", "a..b", "..a", "a/.b/c", "Games (USA)/x y.gb" };
    ok = 1;
    for (size_t i = 0; i < sizeof bad_rel / sizeof bad_rel[0]; i++) ok &= !br_relpath_ok(bad_rel[i]);
    check(ok, "paths that leave the folder are refused (.., absolute, drive, backslash)");
    ok = 1;
    for (size_t i = 0; i < sizeof good_rel / sizeof good_rel[0]; i++) ok &= br_relpath_ok(good_rel[i]);
    check(ok, "ordinary relative paths are allowed");
    static const char *const bad_pkg[] = { "game.elf", "manifest.json", "content/", "content/../game.elf", "media/icon.exe", "media/other.png",
                                           "licenses/x.txt", "content/a\"b", "/content/a", "Content/a" };
    static const char *const good_pkg[] = { "content/a.nes", "content/sub/a.gb", "media/icon.png", "media/cover.jpg", "content/game.elf" };
    ok = 1;
    for (size_t i = 0; i < sizeof bad_pkg / sizeof bad_pkg[0]; i++) ok &= !br_pkg_path_ok(bad_pkg[i]);
    check(ok, "package files outside content/ and media/<kind> are refused (no game.elf, no manifest.json)");
    ok = 1;
    for (size_t i = 0; i < sizeof good_pkg / sizeof good_pkg[0]; i++) ok &= br_pkg_path_ok(good_pkg[i]);
    check(ok, "content/ and media/ files are allowed (a file under content/ is data, whatever its name)");

    printf("5. bridge manifest validation\n");
    check(manifest_err(GOOD_HEAD "\"entry\":\"game.elf\"," GOOD_BRIDGE, "entry"), "\"entry\" is refused");
    check(manifest_err(GOOD_HEAD "\"permissions\":[\"storage.all\"]," GOOD_BRIDGE, "permissions"), "\"permissions\" is refused");
    check(manifest_err("{\"id\":\"org.example.bridge.t\",\"type\":\"game\",\"title\":\"T\",\"version\":1," GOOD_BRIDGE, "type"), "another type is refused");
    check(manifest_err(GOOD_HEAD "\"bridge\":{\"api\":2,\"delivers\":[\"data\"],\"formats\":[\"nes\"],\"id_prefix\":\"bridged.t\"}}", "api"), "an unknown api version is refused");
    check(manifest_err(GOOD_HEAD "\"bridge\":{\"api\":1,\"delivers\":[\"data\",\"shell\"],\"formats\":[\"nes\"],\"id_prefix\":\"bridged.t\"}}", "delivers"), "an unknown delivers value is refused");
    check(manifest_err(GOOD_HEAD "\"bridge\":{\"api\":1,\"delivers\":[\"data\"],\"formats\":[],\"id_prefix\":\"bridged.t\"}}", "formats"), "no formats is refused");
    check(manifest_err(GOOD_HEAD "\"bridge\":{\"api\":1,\"delivers\":[\"data\"],\"formats\":[\"nes\"],\"id_prefix\":\"Bad Prefix\"}}", "id_prefix"), "a bad id_prefix is refused");
    static const char *const bad_hosts[] = { "127.0.0.1", "10.0.0.5", "localhost", "nas.local", "router.lan", "printer.home.arpa", "intranet",
                                             "Example.org", "exa mple.org", "example.org/path", "https://example.org", "example.org:8080", "[::1]", "a..b.org", "" };
    ok = 1;
    for (size_t i = 0; i < sizeof bad_hosts / sizeof bad_hosts[0]; i++) {
        char m[600];
        snprintf(m, sizeof m, GOOD_HEAD "\"bridge\":{\"api\":1,\"delivers\":[\"data\"],\"formats\":[\"nes\"],\"id_prefix\":\"bridged.t\",\"hosts\":[\"%s\"]}}", bad_hosts[i]);
        if (!manifest_err(m, "hosts")) { ok = 0; printf("       accepted host: %s\n", bad_hosts[i]); }
    }
    check(ok, "hosts that are addresses, local names, or not plain lowercase names are refused");
    check(manifest_err(GOOD_HEAD "\"bridge\":{\"api\":1,\"delivers\":[\"data\"],\"formats\":[\"nes\"],\"id_prefix\":\"bridged.t\",\"folders\":[\"../x\"]}}", "folders"), "a folder name with a path in it is refused");
    check(manifest_err(GOOD_HEAD "\"bridge\":{\"api\":1,\"script\":\"../x.lua\",\"delivers\":[\"data\"],\"formats\":[\"nes\"],\"id_prefix\":\"bridged.t\"}}", "script"), "a script path outside the package is refused");
    check(manifest_err("[1,2,3]", "JSON object") && manifest_err("{", "JSON object") && manifest_err("", "JSON object"), "junk is refused");

    printf("6. the manifest template for bridged items\n");
    struct br_item it;
    memset(&it, 0, sizeof it);
    snprintf(it.id, sizeof it.id, "my-item");
    snprintf(it.title, sizeof it.title, "T\",\"entry\":\"game.elf\",\"x\":\"");
    snprintf(it.creator, sizeof it.creator, "A\"}],\"permissions\":[\"storage.all\"],\"y\":[{\"z\":\"");
    snprintf(it.format, sizeof it.format, "nes");
    snprintf(it.license, sizeof it.license, "MIT\\\",\"type\":\"shell");
    it.description = strdup("line1\nline2 \"quoted\" \\ end\",\"entry\":\"x");
    it.version = 7;
    struct br_pkg_file f[2];
    memset(f, 0, sizeof f);
    snprintf(f[0].path, sizeof f[0].path, "content/my-item.nes");
    snprintf(f[0].sha, sizeof f[0].sha, "%064d", 0);
    f[0].size = 3;
    snprintf(f[1].path, sizeof f[1].path, "media/icon.png");
    snprintf(f[1].sha, sizeof f[1].sha, "%064d", 0);
    struct sb m = { 0 };
    br_manifest_build(&m, &bi, &it, f, 2);
    json_tok_t t[256];
    int n = json_parse(m.p, m.n, t, 256);
    char s[128] = "";
    check(n > 0 && t[0].type == JSON_OBJ, "the manifest is valid JSON even with hostile text in every field");
    check(json_obj_get(m.p, t, n, 0, "entry") < 0 && json_obj_get(m.p, t, n, 0, "permissions") < 0 &&
          json_obj_get(m.p, t, n, 0, "sdk_api") < 0 && json_obj_get(m.p, t, n, 0, "abi") < 0 && json_obj_get(m.p, t, n, 0, "provides") < 0,
          "it has no entry, permissions, sdk_api, abi or provides");
    json_get_str(m.p, t, n, 0, "type", s, sizeof s);
    check(!strcmp(s, "game"), "its type is always \"game\"");
    json_get_str(m.p, t, n, 0, "id", s, sizeof s);
    check(!strcmp(s, "bridged.t.my-item"), "its id is <id_prefix>.<item id>");
    int rq = json_obj_get(m.p, t, n, 0, "requires");
    json_get_str(m.p, t, n, rq, "format", s, sizeof s);
    check(rq >= 0 && !strcmp(s, "nes"), "it requires the item's format");
    int ct = json_obj_get(m.p, t, n, 0, "content");
    check(ct >= 0 && t[ct].size == 1, "content lists the content/ files only");
    sb_free(&m);
    br_item_free(&it);

    printf("7. ids\n");
    char sl[64], sid[40], sid2[40];
    br_slug(sl, 34, "  Héllo -- World!! (v1.2)  ");
    check(!strcmp(sl, "h-llo-world-v1-2"), "slug: lowercase letters, digits and single dashes");
    br_store_id(sid, "org.example.a");
    br_store_id(sid2, "org.example.b");
    check(strlen(sid) == 36 && sid[8] == '-' && sid[14] == '5' && strcmp(sid, sid2), "a bridge's store id is a stable UUID-shaped value from its package id");
    check(br_item_id_ok("abc-1") && !br_item_id_ok("-abc") && !br_item_id_ok("a_b") && !br_item_id_ok("A") && !br_item_id_ok("a.b") && !br_item_id_ok(""), "item ids: a-z, 0-9, '-'");

    printf(fails ? "%d FAILED\n" : "all passed\n", fails);
    return fails != 0;
}
