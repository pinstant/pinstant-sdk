// SPDX-License-Identifier: MIT
// Host test of libpin's engine setting helpers (runtime/libpin/engine.c):
// the OS's PES1 values, and the manifest defaults on an OS without it.
// Built and run by run_engine_settings.py.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../runtime/libpin/engine.c"

const struct pin_abi *__pin_abi;
static struct pin_boot boot;
static const char *engine_manifest;
static int table;                                    // 1 = the OS serves PES1
static uint32_t gen = 7;
static char scale[24] = "fit";

const struct pin_boot *pin_boot_info(void) { return &boot; }
void *__pin_root_load(uint32_t root, const char *path, size_t *len)
{
    if (root != PIN_ROOT_ENGINE || strcmp(path, "manifest.json") || !engine_manifest) return 0;
    *len = strlen(engine_manifest);
    char *p = malloc(*len + 1); memcpy(p, engine_manifest, *len + 1); return p;
}
int __pin_root_write(uint32_t root, const char *path, const void *d, size_t n) { (void)root; (void)path; (void)d; (void)n; return 0; }
int pin_save_write(const char *p, const void *d, size_t n) { (void)p; (void)d; (void)n; return 0; }
void *pin_save_load(const char *p, size_t *n) { (void)p; (void)n; return 0; }
int pin_save_exists(const char *p) { (void)p; return 0; }
int pin_save_delete(const char *p) { (void)p; return 0; }

static int t_get(const char *id, char *buf, uint32_t len)
{
    const char *v = !strcmp(id, "scale") ? scale : !strcmp(id, "volume") ? "30" : 0;
    if (!v) return PIN_E_NOENT;
    if (len) snprintf(buf, len, "%s", v);
    return (int)strlen(v);
}
static uint32_t t_gen(void) { return gen; }
static const struct pin_engine_settings_api api = { PIN_ENGINE_SETTINGS_ABI, 0, sizeof api, 0, t_get, t_gen };
static const struct pin_abi *get_abi(uint32_t major, uint32_t min_size)
{
    return table && major == PIN_ENGINE_SETTINGS_ABI && min_size <= sizeof api ? (const struct pin_abi *)&api : 0;
}

static int fails;
#define CHECK(c, m) do { if (!(c)) { printf("FAIL: %s\n", m); fails++; } } while (0)

int main(int argc, char **argv)
{
    boot.app_type = PIN_APP_ENGINE;
    boot.get_abi = get_abi;
    engine_manifest =
        "{ \"id\": \"org.x.e\", \"type\": \"engine\", \"settings\": [\n"
        "  { \"id\": \"scale\", \"label\": \"Scaling\", \"type\": \"choice\", \"options\": [ { \"value\": \"pixel\", \"label\": \"P\" }, { \"value\": \"fit\", \"label\": \"F\" } ] },\n"
        "  { \"id\": \"show_fps\", \"label\": \"FPS\", \"type\": \"toggle\", \"default\": true },\n"
        "  { \"id\": \"volume\", \"label\": \"Vol\", \"type\": \"range\", \"min\": 0, \"max\": 100, \"step\": 10, \"default\": 80 },\n"
        "  { \"id\": \"bright\", \"label\": \"B\", \"type\": \"range\", \"min\": -3, \"max\": 3 } ],\n"
        "  \"dynamic_resolution\": { \"default\": true, \"min\": 60 } }";
    char v[24];
    table = argc > 1 && !strcmp(argv[1], "table");
    if (!table) {                                    // an older OS: the manifest's defaults
        CHECK(pin_engine_setting_get("scale", v, sizeof v) == 5 && !strcmp(v, "pixel"), "choice default: the first option");
        CHECK(pin_engine_setting_bool("show_fps", 0) == 1, "toggle default");
        CHECK(pin_engine_setting_int("volume", 0) == 80, "range default");
        CHECK(pin_engine_setting_int("bright", 9) == -3, "range without default: min");
        CHECK(pin_engine_setting_get("nope", v, sizeof v) == -1 && pin_engine_setting_int("nope", 42) == 42, "undeclared: -1 / def");
        CHECK(pin_engine_settings_changed() == 1 && pin_engine_settings_changed() == 0, "changed: once at the start");
        CHECK(pin_engine_setting_bool("dynres", 0) == 1 && pin_engine_setting_int("dynres_min", 0) == 60, "dynamic_resolution defaults");
    } else {                                         // the OS's values
        CHECK(pin_engine_setting_get("scale", v, sizeof v) == 3 && !strcmp(v, "fit"), "the OS's value");
        CHECK(pin_engine_setting_get("scale", v, 2) == 3 && !strcmp(v, "f"), "cut to the buffer");
        CHECK(pin_engine_setting_int("volume", 0) == 30, "the OS's integer");
        CHECK(pin_engine_setting_get("show_fps", v, sizeof v) == -1, "not served: -1");
        CHECK(pin_engine_setting_bool("dynres", 0) == 1 && pin_engine_setting_int("dynres_min", 0) == 60,
              "dynres unknown to the OS: the manifest's defaults");
        CHECK(pin_engine_settings_changed() == 1 && pin_engine_settings_changed() == 0, "changed: once at the start");
        gen++; strcpy(scale, "pixel");
        CHECK(pin_engine_settings_changed() == 1 && pin_engine_setting_get("scale", v, sizeof v) > 0 && !strcmp(v, "pixel"), "a change is seen once");
        CHECK(pin_engine_settings_changed() == 0, "and only once");
    }
    if (fails) printf("%d check(s) FAILED (%s)\n", fails, table ? "PES1" : "manifest defaults");
    else printf("all checks passed (%s)\n", table ? "PES1" : "manifest defaults");
    return fails != 0;
}
