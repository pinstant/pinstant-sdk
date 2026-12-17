// SPDX-License-Identifier: MIT
// Host test of pin_social.h: the SOC1 helpers on an OS with the table, and
// "unsupported" (PIN_E_NOSYS) on one without. Built and run by run_social.py.
#include <stdio.h>
#include <string.h>
#include <pinstant/pin_social.h>

const struct pin_abi *__pin_abi;
static struct pin_boot boot;
static int table;
static char detail[64], sent_to[32];
static uint32_t sent_len;

const struct pin_boot *pin_boot_info(void) { return &boot; }
static int t_status(uint32_t *g) { if (g) *g = 5; return PIN_SOCIAL_S_READY; }
static int t_friends(struct pin_social_friend *o, uint32_t max)
{
    if (max) { memset(o, 0, sizeof *o); strcpy(o->name, "ann"); o->state = PIN_SOCIAL_PLAYING; }
    return 2;
}
static int t_detail(const char *t) { snprintf(detail, sizeof detail, "%s", t ? t : ""); return 0; }
static int t_invite(const char *n, const void *d, uint32_t len) { (void)d; snprintf(sent_to, sizeof sent_to, "%s", n); sent_len = len; return 0; }
static int t_take(struct pin_social_invite *o) { memset(o, 0, sizeof *o); strcpy(o->from, "ann"); o->len = 3; memcpy(o->data, "abc", 3); return 1; }
static int t_launch(const char *id) { (void)id; return 0; }
/* the first kernel with SOC1 (10 entries): what OS 7 test builds serve */
static struct pin_social_api api = { PIN_SOCIAL_ABI, 0, 16 + 8 * 10, 0, t_status, t_friends, t_detail, t_invite, t_take, 0, 0, 0, 0, 0, t_launch, 0, 0, 0 };
static const struct pin_abi *get_abi(uint32_t major, uint32_t min_size)
{
    return table && major == PIN_SOCIAL_ABI && min_size <= api.size ? (const struct pin_abi *)&api : 0;
}

static int fails;
#define CHECK(c, m) do { if (!(c)) { printf("FAIL: %s\n", m); fails++; } } while (0)

int main(void)
{
    boot.size = sizeof boot;
    boot.get_abi = get_abi;
    struct pin_social_friend f[4];
    struct pin_social_invite in;
    uint32_t g = 99;
    table = 0;                                       // OS 6: no SOC1
    CHECK(!pin_social_available(), "old OS: not available");
    CHECK(pin_social_status(&g) == PIN_E_NOSYS && g == 0, "old OS: status unsupported");
    CHECK(pin_social_friends(f, 4) == PIN_E_NOSYS && pin_social_set_detail("x") == PIN_E_NOSYS &&
          pin_social_invite("ann", "r", 1) == PIN_E_NOSYS && pin_social_invite_take(&in) == PIN_E_NOSYS, "old OS: all unsupported");
    boot.get_abi = 0;
    CHECK(pin_social_status(0) == PIN_E_NOSYS, "no get_abi at all");
    boot.get_abi = get_abi;
    table = 1;
    CHECK(pin_social_available() && pin_social_status(&g) == PIN_SOCIAL_S_READY && g == 5, "status");
    CHECK(pin_social_friends(f, 4) == 2 && !strcmp(f[0].name, "ann"), "friends");
    CHECK(pin_social_set_detail("Lap 2") == 0 && !strcmp(detail, "Lap 2"), "detail");
    CHECK(pin_social_invite("bob", "room", 4) == 0 && !strcmp(sent_to, "bob") && sent_len == 4, "invite");
    CHECK(pin_social_invite_take(&in) == 1 && in.len == 3 && !memcmp(in.data, "abc", 3), "take");
    CHECK(sizeof(struct pin_social_friend) == 288 && sizeof(struct pin_social_invite) == 448 &&
          sizeof(struct pin_social_outgoing) == 368 && sizeof(struct pin_social_api) == 16 + 8 * 14 && sizeof(struct pin_social_mm) == 256, "wire layout");
    CHECK(!pin_social_has(pin_social_get(), launch), "10-entry table: no launch (and the rest still works)");
    api.size = sizeof api;
    CHECK(pin_social_available() && pin_social_has(pin_social_get(), launch), "11 entries: launch");
    printf(fails ? "%d FAILED\n" : "pin_social: all passed\n", fails);
    return fails != 0;
}
