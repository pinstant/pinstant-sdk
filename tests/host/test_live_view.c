/* SPDX-License-Identifier: MIT
 * Host test for <pinstant/pin_live_view.h> (the PLV1 side table) and the
 * numbers it shares with pin_abi.h: the layout a kernel and a shell built at
 * different times must agree on. bash tests/host/run_live_view_test.sh */
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <pinstant/pin_abi.h>
#include <pinstant/pin_live_view.h>

static int fails;
#define CHECK(c) do { if (!(c)) { fails++; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

/* A stand-in kernel table, to exercise the call shapes a shell uses. */
static int k_info(struct pin_live_info *o)
{
    struct pin_live_info t;
    memset(&t, 0, sizeof t);
    t.state = PIN_LIVE_FROZEN; t.flags = PIN_LIVE_F_VIEW | PIN_LIVE_F_STILL;
    t.view_w = 1920; t.view_h = 1080; t.min_w = 151; t.min_h = 86;
    strcpy(t.id, "dev.example.game");
    uint32_t want = o->size && o->size < sizeof t ? o->size : (uint32_t)sizeof t;
    t.size = want;
    memcpy(o, &t, want);
    return 0;
}
static struct pin_live_place placed;
static int k_place(const struct pin_live_place *p) { if (p->size < sizeof *p) return PIN_E_INVAL; placed = *p; return 0; }
static int k_audio(uint32_t mode, uint32_t ramp_ms) { (void)ramp_ms; return mode <= PIN_LIVE_AUDIO_CLOSED ? 0 : PIN_E_INVAL; }
static int k_nosys(uint32_t v) { (void)v; return PIN_E_NOSYS; }
static int k_still_read(const char *id, void *xrgb, uint32_t cap, struct pin_live_still *out)
{
    if (strcmp(id, "dev.example.game")) return PIN_E_NOENT;
    out->width = 640; out->height = 360; out->stride = 2560; out->flags = PIN_LIVE_STILL_MEMORY; out->created_unix_us = 1;
    if (!xrgb) return 0;
    if (cap < 640u * 360u * 4u) return PIN_E_NOSPC;
    memset(xrgb, 0x40, 640u * 360u * 4u);
    return 0;
}
static int k_still_info(const char *id, struct pin_live_still *out) { return k_still_read(id, 0, 0, out); }

int main(void)
{
    CHECK(PIN_LIVE_VIEW_ABI == 0x31564C50u);                /* "PLV1", little-endian */
    CHECK(!memcmp(&(uint32_t){ PIN_LIVE_VIEW_ABI }, "PLV1", 4));
    CHECK(sizeof(struct pin_live_info) == 28 + 72 + 32);
    CHECK(offsetof(struct pin_live_info, state) == 4 && offsetof(struct pin_live_info, flags) == 8);
    CHECK(offsetof(struct pin_live_info, view_w) == 12 && offsetof(struct pin_live_info, min_w) == 20);
    CHECK(offsetof(struct pin_live_info, id) == 28 && offsetof(struct pin_live_info, _reserved) == 100);
    CHECK(sizeof(struct pin_live_place) == 40);
    CHECK(offsetof(struct pin_live_place, x) == 8 && offsetof(struct pin_live_place, w) == 16 && offsetof(struct pin_live_place, alpha) == 24);
    CHECK(sizeof(struct pin_live_still) == 48);
    CHECK(offsetof(struct pin_live_still, stride) == 12 && offsetof(struct pin_live_still, created_unix_us) == 24);
    CHECK(offsetof(struct pin_live_view_api, info) == 16);
    CHECK(offsetof(struct pin_live_view_api, place) == 16 + sizeof(void *));
    CHECK(offsetof(struct pin_live_view_api, still_read) == 16 + 6 * sizeof(void *));
    CHECK(sizeof(struct pin_live_view_api) == 16 + 7 * sizeof(void *));
    CHECK(PIN_LIVE_NONE == 0 && PIN_LIVE_FROZEN == 1 && PIN_LIVE_RUNNING == 2);
    CHECK(PIN_LIVE_AUDIO_OPEN == 0 && PIN_LIVE_AUDIO_MUFFLED == 1 && PIN_LIVE_AUDIO_CLOSED == 2);
    CHECK(PIN_LIVE_F_VIEW == 1 && PIN_LIVE_F_STILL == 2 && PIN_LIVE_PLACE_UNDER == 1 && PIN_LIVE_STILL_MEMORY == 1);
    /* pin_abi.h: the events and suspend-list flags that go with it */
    CHECK(PIN_EV_BACKGROUNDED == 43 && PIN_EV_FOREGROUNDED == 44 && PIN_EV_VIEW_CHANGED == 45);
    CHECK(PIN_BG_NO_INPUT == 1 && PIN_BG_THROTTLED == 2);
    CHECK(PIN_LIVE_PLACE_REST == 2 && (PIN_LIVE_PLACE_REST & PIN_LIVE_PLACE_UNDER) == 0);
    CHECK(PIN_SUSPEND_F_SAVES_CHANGED == 1 && PIN_SUSPEND_F_STILL == 2);

    const struct pin_live_view_api api = { PIN_LIVE_VIEW_ABI, 1, sizeof api, 0,
        k_info, k_place, k_audio, k_nosys, k_nosys, k_still_info, k_still_read };
    struct pin_live_info inf;
    memset(&inf, 0xEE, sizeof inf);
    inf.size = sizeof inf;
    CHECK(api.info(&inf) == 0 && inf.size == sizeof inf && inf.state == PIN_LIVE_FROZEN && !strcmp(inf.id, "dev.example.game"));
    struct { struct pin_live_info i; uint32_t guard; } old;      /* an older caller: a shorter struct is not overrun */
    old.guard = 0xA5A5A5A5u;
    old.i.size = 28;
    CHECK(api.info(&old.i) == 0 && old.i.size == 28 && old.guard == 0xA5A5A5A5u);
    struct pin_live_place pl = { sizeof pl, PIN_LIVE_PLACE_UNDER, 96, 652, 384, 216, 255, { 0 } };
    CHECK(api.place(&pl) == 0 && placed.w == 384 && placed.flags == PIN_LIVE_PLACE_UNDER);
    CHECK(api.audio(PIN_LIVE_AUDIO_MUFFLED, 250) == 0 && api.audio(3, 0) == PIN_E_INVAL);
    CHECK(api.focus(1) == PIN_E_NOSYS && api.checkpoint(0) == PIN_E_NOSYS);
    struct pin_live_still st = { .size = sizeof st };
    CHECK(api.still_info("dev.example.game", &st) == 0 && st.width == 640 && st.height == 360 && st.stride == st.width * 4);
    CHECK(api.still_info("dev.example.other", &st) == PIN_E_NOENT);
    static uint32_t px[640 * 360];
    CHECK(api.still_read("dev.example.game", px, 16, &st) == PIN_E_NOSPC);
    CHECK(api.still_read("dev.example.game", px, sizeof px, &st) == 0 && px[640 * 360 - 1] == 0x40404040u);
    printf("live view header: %s\n", fails ? "FAIL" : "PASS");
    return fails != 0;
}
