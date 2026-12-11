// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The Pinstant SDK authors
//
// Host tests for the shared Lua runtime (runtime/libpinlua): limits,
// sandbox, capability sets, tasks. Run by tests/host/run_pinlua_tests.py.
#include "pin_lua.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static int fails;
static char last_log[512];
static void check(int ok, const char *what)
{
    printf("  %s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) fails++;
    fflush(stdout);
}

static uint32_t now_ms(void *ud) { (void)ud; return (uint32_t)((uint64_t)clock() * 1000 / CLOCKS_PER_SEC); }
static void logf_(void *ud, const char *s) { (void)ud; snprintf(last_log, sizeof last_log, "%s", s); }

// ---- a test capability: host.add(a, b), host.later(x) (parks, then returns x * 2)
static int h_add(lua_State *L) { lua_pushinteger(L, luaL_checkinteger(L, 1) + luaL_checkinteger(L, 2)); return 1; }
static int h_later_k(lua_State *L, int status, lua_KContext ctx) { (void)status; (void)ctx; return 1; }
static lua_Integer parked_value;
static int h_later(lua_State *L)
{
    parked_value = luaL_checkinteger(L, 1);
    return pin_lua_wait(L, h_later_k, 0);
}
static int open_host(lua_State *L)
{
    static const luaL_Reg f[] = { { "add", h_add }, { "later", h_later }, { 0, 0 } };
    luaL_newlib(L, f);
    return 1;
}
static int open_other(lua_State *L) { lua_newtable(L); lua_pushinteger(L, 7); lua_setfield(L, -2, "seven"); return 1; }

static pin_lua *open_state(unsigned libs, const struct pin_lua_module *mods, int n, const struct pin_lua_limits *lim)
{
    struct pin_lua_config c;
    memset(&c, 0, sizeof c);
    c.consumer = "test";
    c.libs = libs;
    c.modules = mods;
    c.n_modules = n;
    c.now_ms = now_ms;
    c.log = logf_;
    if (lim) c.limits = *lim;
    return pin_lua_open(&c);
}

// Load `src`, call global `f` to the end. Returns the last resume code;
// *slices = number of PIN_LUA_SLICE returns, *ms = wall time.
static int run(pin_lua *P, const char *src, int *slices, uint32_t *ms, lua_Integer *result)
{
    int sl = 0;
    uint32_t t0 = now_ms(0);
    int r = pin_lua_load(P, "=test", src, strlen(src));
    if (r == 0) {
        pin_lua_task *t = pin_lua_task_new(P, "f");
        if (!t) r = PIN_LUA_E_ARG;
        else {
            int n = 0;
            for (;;) {
                r = pin_lua_task_resume(t, n);
                n = 0;
                if (r == PIN_LUA_SLICE) { sl++; continue; }
                if (r == PIN_LUA_WAIT) { lua_pushinteger(pin_lua_task_state(t), parked_value * 2); n = 1; continue; }
                break;
            }
            if (r == PIN_LUA_DONE && result) *result = lua_tointeger(pin_lua_task_state(t), -1);
            pin_lua_task_free(t);
        }
    }
    if (slices) *slices = sl;
    if (ms) *ms = now_ms(0) - t0;
    return r;
}

static const struct pin_lua_module MODS[] = { { "host", open_host } };

int main(void)
{
    struct pin_lua_limits lim;
    memset(&lim, 0, sizeof lim);
    lim.task_ms = 300;
    lim.mem_bytes = 4u << 20;
    int sl; uint32_t ms; lua_Integer res = 0; int r;
    pin_lua *P;

    printf("lua runtime: %s\n", LUA_RELEASE);

    printf("1. tasks and slices\n");
    P = open_state(PIN_LUA_LIBS_DATA, MODS, 1, &lim);
    check(P != 0, "state opens");
    size_t base_mem = pin_lua_mem_used(P);
    printf("     baseline memory of an empty state (data libs + 1 module): %u bytes\n", (unsigned)base_mem);
    r = run(P, "function f() local s = 0 for i = 1, 300000 do s = s + i end return s end", &sl, &ms, &res);
    check(r == PIN_LUA_DONE && res == 45000150000LL, "a long loop finishes with the right answer");
    check(sl >= 10, "... in many slices (the caller keeps control)");
    r = run(P, "function f() return host.add(2, 3) + host.later(10) end", &sl, &ms, &res);
    check(r == PIN_LUA_DONE && res == 25, "a host function parks the task and resumes it with a result");
    r = run(P, "function f() print('hello', 42) return 1 end", 0, 0, 0);
    check(r == PIN_LUA_DONE && !strcmp(last_log, "hello\t42"), "print goes to the consumer's log");
    check(pin_lua_close(P) == 0, "teardown frees every byte");

    printf("2. time limits\n");
    P = open_state(PIN_LUA_LIBS_DATA | PIN_LUA_LIB_COROUTINE, MODS, 1, &lim);
    r = run(P, "function f() while true do end end", &sl, &ms, 0);
    check(r == PIN_LUA_E_TIME && ms < 2000, "an infinite loop is stopped");
    r = run(P, "function f() while true do pcall(function() while true do end end) end end", &sl, &ms, 0);
    check(r == PIN_LUA_E_TIME && ms < 2000, "... even when the script catches errors");
    r = run(P, "function f() local t = {3,2,1} table.sort(t, function(a, b) while true do end end) end", &sl, &ms, 0);
    check(r == PIN_LUA_E_TIME && ms < 2000, "... inside a C callback (table.sort comparator)");
    r = run(P, "function f() local c = coroutine.wrap(function() while true do end end) while true do pcall(c) c = coroutine.wrap(function() while true do end end) end end", &sl, &ms, 0);
    check(r == PIN_LUA_E_TIME && ms < 3000, "... inside a script coroutine");
    r = run(P, "while true do end  function f() end", &sl, &ms, 0);
    check(r == PIN_LUA_E_TIME && ms < 2000, "... at load time (top-level code)");
    r = run(P, "function f() local s = string.rep('a', 200000) return #(s:find('.-.-.-.-.-.-b') or '') end", &sl, &ms, 0);
    check(r == PIN_LUA_E_TIME && ms < 3000, "a slow pattern is stopped");
    r = run(P, "function f() local n = 0 for w in ('a b c'):gmatch('%a') do n = n + 1 end return n end", 0, 0, &res);
    check(r == PIN_LUA_DONE && res == 3, "ordinary patterns still work afterwards");
    check(pin_lua_close(P) == 0, "teardown frees every byte");

    printf("3. memory limits\n");
    P = open_state(PIN_LUA_LIBS_DATA | PIN_LUA_LIB_COROUTINE, MODS, 1, &lim);
    r = run(P, "function f() local t = {} for i = 1, 1e9 do t[i] = {i} end end", 0, &ms, 0);
    check(r == PIN_LUA_E_MEM || r == PIN_LUA_E_TIME, "a table bomb is stopped");
    check(pin_lua_mem_peak(P) <= lim.mem_bytes, "... and never passed the cap");
    r = run(P, "function f() return #string.rep('x', 1 << 30) end", 0, 0, 0);
    check(r == PIN_LUA_E_MEM || r == PIN_LUA_E_ERROR, "string.rep of 1 GiB fails cleanly");
    r = run(P, "function f() local s = 'x' while true do s = s .. s end end", 0, 0, 0);
    check(r == PIN_LUA_E_MEM || r == PIN_LUA_E_ERROR, "string doubling fails cleanly");
    r = run(P, "function f() local ok = pcall(string.rep, 'x', 1 << 30) return ok and 1 or 2 end", 0, 0, &res);
    check(r == PIN_LUA_DONE && res == 2, "a script can catch the failure, and the state still works");
    r = run(P, "local function g(n) return 1 + g(n + 1) end function f() return g(1) end", 0, 0, 0);
    check(r < 0, "unbounded recursion fails cleanly");
    r = run(P, "local function g(n) return (pcall(g, n + 1)) end function f() g(1) return 5 end", 0, 0, &res);
    check(r == PIN_LUA_DONE || r < 0, "nested pcall recursion (C stack) is contained");
    r = run(P, "function f() local t = {} for i = 1, 100000 do t[i] = coroutine.create(function() end) end end", 0, 0, 0);
    check(r == PIN_LUA_E_ERROR && strstr(pin_lua_error(P), "too many coroutines"), "coroutine creation is capped");
    r = run(P, "local function g(n) return coroutine.wrap(function() return g(n + 1) end)() end function f() return g(1) end", 0, 0, 0);
    check(r < 0, "nested coroutine resumes are contained");
    r = run(P, "function f() return 1 end", 0, 0, &res);
    check(r == PIN_LUA_DONE && res == 1, "the state is still usable after all of that");
    check(pin_lua_close(P) == 0, "teardown frees every byte");

    printf("4. sandbox\n");
    P = open_state(PIN_LUA_LIBS_DATA, MODS, 1, &lim);
    r = run(P, "function f() local n = 0 for _, k in ipairs{'io','os','debug','package','require','dofile','loadfile','coroutine','warn'} do if _G[k] ~= nil then n = n + 1 end end if string.dump then n = n + 1 end return n end", 0, 0, &res);
    check(r == PIN_LUA_DONE && res == 0, "io, os, debug, package, require, dofile, loadfile, string.dump are absent");
    char bc[] = "\x1bLua\x54\x00\x19\x93\r\n\x1a\n\x04\x08\x08xV\0\0\0\0\0\0\0\0\0\0\0(w@";
    check(pin_lua_load(P, "=bc", bc, sizeof bc - 1) == PIN_LUA_E_BINARY, "precompiled code is refused by the loader");
    r = run(P, "function f() local fn = load('\\27Lua\\84\\0', 'x', 'b') return fn and 1 or 0 end", 0, 0, &res);
    check(r == PIN_LUA_DONE && res == 0, "load() refuses binary chunks whatever mode is asked");
    r = run(P, "function f() return load('return 6 * 7')() end", 0, 0, &res);
    check(r == PIN_LUA_DONE && res == 42, "load() of source text works");
    r = run(P, "function f() return collectgarbage('stop') + collectgarbage('count') > 0 and 1 or 0 end", 0, 0, &res);
    check(r == PIN_LUA_DONE && res == 1, "collectgarbage only reports");
    check(pin_lua_load(P, "=syn", "function f( return end", 22) == PIN_LUA_E_SYNTAX, "a syntax error is reported, not raised");
    check(pin_lua_close(P) == 0, "teardown frees every byte");

    printf("5. error containment\n");
    P = open_state(PIN_LUA_LIBS_DATA, MODS, 1, &lim);
    r = run(P, "function f() error('boom') end", 0, 0, 0);
    check(r == PIN_LUA_E_ERROR && strstr(pin_lua_error(P), "boom"), "error() becomes an error code and a message");
    r = run(P, "function f() error({}) end", 0, 0, 0);
    check(r == PIN_LUA_E_ERROR, "a non-string error value is contained");
    r = run(P, "function f() return host.later() end", 0, 0, 0);
    check(r == PIN_LUA_E_ERROR, "a host function's argument error is contained");
    r = run(P, "setmetatable(_G, {__index = function() while true do end end}) function f() return 3 end", 0, 0, &res);
    check(r == PIN_LUA_DONE && res == 3, "a metatable on _G does not affect how the host finds functions");
    check(pin_lua_task_new(P, "nope") == 0, "a missing function is reported");
    r = run(P, "function f() return (pcall(setmetatable, {}, {__gc = function() while true do end end})) and 1 or 0 end", 0, 0, &res);
    check(r == PIN_LUA_DONE && res == 0, "scripts cannot install finalizers (__gc), which Lua runs with hooks off");
    r = run(P, "function f() local m = {__gc = true} local ok = pcall(setmetatable, {}, m) m.__gc = function() while true do end end return ok and 1 or 0 end", 0, 0, &res);
    check(r == PIN_LUA_DONE && res == 0, "... nor a placeholder to fill in later");
    r = run(P, "function f() local t = setmetatable({}, {__index = function(_, k) return k .. '!' end}) return #t.ab end", 0, 0, &res);
    check(r == PIN_LUA_DONE && res == 3, "ordinary metatables still work");
    r = run(P, "function f() local x <close> = setmetatable({}, {__close = function() while true do end end}) return 1 end", 0, &ms, 0);
    check(r == PIN_LUA_E_TIME && ms < 2000, "a looping __close handler is stopped");
    uint32_t t0 = now_ms(0);
    size_t left = pin_lua_close(P);
    check(left == 0 && now_ms(0) - t0 < 2000, "closing the state ends, with nothing leaked");

    printf("6. capability sets\n");
    static const struct pin_lua_module A[] = { { "host", open_host } };
    static const struct pin_lua_module B[] = { { "other", open_other } };
    pin_lua *PA = open_state(PIN_LUA_LIB_STRING, A, 1, &lim), *PB = open_state(PIN_LUA_LIB_MATH, B, 1, &lim);
    r = run(PA, "function f() return (host and 1 or 0) + (other and 10 or 0) + (string and 100 or 0) + (math and 1000 or 0) end", 0, 0, &res);
    check(r == PIN_LUA_DONE && res == 101, "consumer A sees only its module and libraries");
    r = run(PB, "function f() return (host and 1 or 0) + (other and 10 or 0) + (string and 100 or 0) + (math and 1000 or 0) end", 0, 0, &res);
    check(r == PIN_LUA_DONE && res == 1010, "consumer B sees only its own");
    check(pin_lua_close(PA) == 0 && pin_lua_close(PB) == 0, "teardown frees every byte");

    printf(fails ? "%d FAILED\n" : "all passed\n", fails);
    return fails != 0;
}
