// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The Pinstant SDK authors
//
// libFuzzer harness for the shared Lua runtime and the store-bridge host.
// One program, the target chosen by the environment variable PIN_FUZZ:
//   lua       the Lua loader and VM under limits (source text; also proves
//             bytecode never loads), with the json module available
//   json      json.decode, then json.encode of what it produced
//   manifest  bridge.json validation
//   template  the fixed manifest template with hostile item fields
//   url       outbound address and path checks
// Built by tests/fuzz/run_fuzz.py (add --asan where AddressSanitizer works).
// A crash, a hang, a leak after teardown, or a broken invariant (abort) is a
// finding. Text handed to the parsers is placed right before an unreadable
// page, so a read past its end faults even without AddressSanitizer.
#include "bridge_int.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
// A copy of d[0..n) plus a NUL, ending exactly at a no-access page.
static char *guarded(const uint8_t *d, size_t n)
{
    static char *base;
    static size_t cap;
    size_t need = (n + 1 + 4095) & ~(size_t)4095;
    if (need > cap) {
        if (base) VirtualFree(base, 0, MEM_RELEASE);
        base = VirtualAlloc(0, need + 4096, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        DWORD old;
        if (!base || !VirtualProtect(base + need, 4096, PAGE_NOACCESS, &old)) abort();
        cap = need;
    }
    char *z = base + cap - (n + 1);
    memcpy(z, d, n);
    z[n] = 0;
    return z;
}
static void unguard(char *z) { (void)z; }
#else
static char *guarded(const uint8_t *d, size_t n) { char *z = malloc(n + 1); memcpy(z, d, n); z[n] = 0; return z; }
static void unguard(char *z) { free(z); }
#endif

void host_abi_init(void);
uint64_t pin_time_us(void) { return __pin_abi->time_us(); }

static int target = -1;
static uint32_t now(void *ud) { (void)ud; return (uint32_t)(__pin_abi->time_us() / 1000); }
static const struct pin_lua_module json_mod[] = { { "json", br_open_json } };

#define INVARIANT(c) do { if (!(c)) { fprintf(stderr, "invariant failed: %s (line %d)\n", #c, __LINE__); abort(); } } while (0)

static pin_lua *open_state(void)
{
    struct pin_lua_config c;
    memset(&c, 0, sizeof c);
    c.consumer = "fuzz";
    c.libs = PIN_LUA_LIBS_DATA | PIN_LUA_LIB_COROUTINE;
    c.modules = json_mod;
    c.n_modules = 1;
    c.now_ms = now;
    c.limits.mem_bytes = 4u << 20;
    c.limits.task_ms = 100;
    c.limits.task_instr = 300000;
    c.limits.pattern_steps = 20000;
    c.limits.max_coroutines = 16;
    return pin_lua_open(&c);
}

static const uint8_t *g_data;
static size_t g_len;
static int push_input(lua_State *L, void *ud) { (void)ud; lua_pushlstring(L, (const char *)g_data, g_len); return 1; }

static void fuzz_lua(const uint8_t *d, size_t n)
{
    pin_lua *P = open_state();
    if (!P) return;
    char *z = guarded(d, n);
    int rc = pin_lua_load(P, "=fuzz", z, n);
    if (n && d[0] == 0x1b) INVARIANT(rc == PIN_LUA_E_BINARY);       // precompiled code never loads
    if (rc == 0) {
        pin_lua_task *t = pin_lua_task_new(P, "f");                 // if the script defined f, call f(input)
        if (t) {
            g_data = d; g_len = n;
            pin_lua_task_set_io(t, push_input, 0, 0);
            int r, guard = 0;
            do r = pin_lua_task_resume(t, 0);
            while (r == PIN_LUA_SLICE && ++guard < 100000);
            INVARIANT(r != PIN_LUA_SLICE);                          // the limits end every task
            pin_lua_task_free(t);
        }
    }
    INVARIANT(pin_lua_mem_peak(P) <= (4u << 20));
    INVARIANT(pin_lua_close(P) == 0);                               // teardown frees every byte
}

static void fuzz_json(const uint8_t *d, size_t n)
{
    static const char src[] =
        "function f(s)\n"
        "  local v = json.decode(s)\n"
        "  if v ~= nil then\n"
        "    local e = json.encode(v)\n"
        "    if e then local w = json.decode(e); if w == nil and e ~= 'null' then error('re-decode failed: ' .. e) end end\n"
        "  end\n"
        "end\n";
    pin_lua *P = open_state();
    if (!P) return;
    INVARIANT(pin_lua_load(P, "=json", src, sizeof src - 1) == 0);
    pin_lua_task *t = pin_lua_task_new(P, "f");
    INVARIANT(t);
    g_data = d; g_len = n;
    pin_lua_task_set_io(t, push_input, 0, 0);
    int r, guard = 0;
    do r = pin_lua_task_resume(t, 0);
    while (r == PIN_LUA_SLICE && ++guard < 100000);
    if (r == PIN_LUA_E_ERROR && strstr(pin_lua_error(P), "re-decode failed")) {
        fprintf(stderr, "%s\n", pin_lua_error(P));
        abort();                                                    // encode produced something decode refuses
    }
    pin_lua_task_free(t);
    INVARIANT(pin_lua_close(P) == 0);
}

static void fuzz_manifest(const uint8_t *d, size_t n)
{
    struct pin_bridge_info bi;
    char err[200];
    char *z = guarded(d, n);
    for (int unsafe = 0; unsafe < 2; unsafe++)
        if (pin_bridge_manifest_parse(z, n, &bi, unsafe, err, sizeof err) == 0) {
            INVARIANT(br_id_ok(bi.id) && bi.n_formats > 0 && bi.script[0]);
            INVARIANT(br_relpath_ok(bi.script));
            for (int i = 0; i < bi.n_hosts; i++) INVARIANT(br_host_ok(bi.hosts[i], unsafe));
        }
    unguard(z);
}

static void take(char *dst, size_t cap, const uint8_t **d, size_t *n)
{
    size_t k = *n < cap - 1 ? *n : cap - 1, i = 0;
    for (; i < k && (*d)[i]; i++) dst[i] = (char)(*d)[i];
    dst[i] = 0;
    if (i < *n) i++;
    *d += i; *n -= i;
}

static void fuzz_template(const uint8_t *d, size_t n)
{
    static struct pin_bridge_info bi;
    static int have;
    if (!have) {
        static const char m[] = "{\"id\":\"org.example.bridge.t\",\"type\":\"bridge\",\"title\":\"T\",\"version\":1,\"bridge\":{\"api\":1,"
                                "\"delivers\":[\"data\"],\"formats\":[\"nes\"],\"id_prefix\":\"bridged.t\"}}";
        char err[200];
        INVARIANT(pin_bridge_manifest_parse(m, sizeof m - 1, &bi, 0, err, sizeof err) == 0);
        have = 1;
    }
    struct br_item it;
    memset(&it, 0, sizeof it);
    snprintf(it.id, sizeof it.id, "item");
    snprintf(it.format, sizeof it.format, "nes");
    take(it.title, sizeof it.title, &d, &n);
    take(it.creator, sizeof it.creator, &d, &n);
    take(it.license, sizeof it.license, &d, &n);
    take(it.version_name, sizeof it.version_name, &d, &n);
    it.description = malloc(n + 1);
    memcpy(it.description, d, n);
    it.description[n] = 0;
    it.version = 1;
    struct br_pkg_file f[1];
    memset(f, 0, sizeof f);
    snprintf(f[0].path, sizeof f[0].path, "content/item.nes");
    memset(f[0].sha, '0', 64);
    struct sb m = { 0 };
    br_manifest_build(&m, &bi, &it, f, 1);
    static json_tok_t t[512];
    int nt = json_parse(m.p, m.n, t, 512);
    char s[64] = "";
    INVARIANT(nt > 0 && t[0].type == JSON_OBJ);                       // always valid JSON
    INVARIANT(json_obj_get(m.p, t, nt, 0, "entry") < 0);              // never an entry point
    INVARIANT(json_obj_get(m.p, t, nt, 0, "permissions") < 0);        // never permissions
    INVARIANT(json_obj_get(m.p, t, nt, 0, "sdk_api") < 0 && json_obj_get(m.p, t, nt, 0, "abi") < 0);
    json_get_str(m.p, t, nt, 0, "type", s, sizeof s);
    INVARIANT(!strcmp(s, "game"));
    json_get_str(m.p, t, nt, 0, "id", s, sizeof s);
    INVARIANT(!strcmp(s, "bridged.t.item"));
    sb_free(&m);
    br_item_free(&it);
}

static void fuzz_url(const uint8_t *d, size_t n)
{
    static struct pin_bridge_info bi;
    static int have;
    if (!have) {
        static const char m[] = "{\"id\":\"org.example.bridge.t\",\"type\":\"bridge\",\"title\":\"T\",\"version\":1,\"bridge\":{\"api\":1,"
                                "\"delivers\":[\"data\"],\"formats\":[\"nes\"],\"id_prefix\":\"bridged.t\",\"hosts\":[\"a.example.org\",\"b.example.net\"]}}";
        char err[200];
        INVARIANT(pin_bridge_manifest_parse(m, sizeof m - 1, &bi, 0, err, sizeof err) == 0);
        have = 1;
    }
    char *z = guarded(d, n);
    struct br_url u;
    const char *why = 0;
    if (br_url_check(&bi, 0, z, &u, &why) == 0) {
        INVARIANT(u.tls && u.port == 443);
        INVARIANT(!strcmp(u.host, "a.example.org") || !strcmp(u.host, "b.example.net"));
        size_t auth = strcspn(z + 8, "/?#");                          // the host part: no user name, exactly the host
        INVARIANT(!strncmp(z, "https://", 8) && !memchr(z + 8, '@', auth) && !strchr(z, ' ') && !strchr(z, '\r') && !strchr(z, '\n'));
        INVARIANT(auth == strlen(u.host));
    }
    if (br_relpath_ok(z)) INVARIANT(z[0] != '/' && !strchr(z, '\\') && !strchr(z, ':') && strcmp(z, "..") && strncmp(z, "../", 3) && !strstr(z, "/../"));
    if (br_pkg_path_ok(z)) INVARIANT(!strncmp(z, "content/", 8) || !strncmp(z, "media/", 6));
    char sl[64];
    br_slug(sl, 34, z);
    INVARIANT(!sl[0] || br_item_id_ok(sl));
    unguard(z);
}

int LLVMFuzzerInitialize(int *argc, char ***argv)
{
    (void)argc; (void)argv;
    static const char *const names[] = { "lua", "json", "manifest", "template", "url" };
    const char *t = getenv("PIN_FUZZ");
    for (int i = 0; t && i < 5; i++) if (!strcmp(t, names[i])) target = i;
    if (target < 0) { fprintf(stderr, "set PIN_FUZZ to lua, json, manifest, template or url\n"); exit(2); }
    host_abi_init();
    return 0;
}

int LLVMFuzzerTestOneInput(const uint8_t *d, size_t n)
{
    switch (target) {
    case 0: fuzz_lua(d, n); break;
    case 1: fuzz_json(d, n); break;
    case 2: fuzz_manifest(d, n); break;
    case 3: fuzz_template(d, n); break;
    case 4: fuzz_url(d, n); break;
    }
    return 0;
}
