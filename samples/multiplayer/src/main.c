// Multiplayer sample: libpinmm (pin_mm.h). Quick match for two players, a
// direct encrypted link, a ping each second each way. Accepted invites
// (Social app, --social-join) join their lobby instead. Logs only.
// SPDX-License-Identifier: MIT
#include <pinstant/pin.h>
#include <pinstant/pin_mm.h>
#include <pinstant/pin_social.h>
#include <stdio.h>
#include <string.h>

static void say(const char *s) { pin_log("%s", s); }

int pin_main(int argc, char **argv)
{
    struct pin_mm_config c = PIN_MM_CONFIG_INIT;
    c.protocol = 1;
    c.mode = "duel";
    c.max_players = 2;
    int r = pin_mm_init(&c);
    if (r != PIN_MM_OK) {
        say(r == PIN_MM_E_SIGNED_OUT ? "multiplayer: sign in to a store first" : "multiplayer: this OS has no matchmaking");
        return 0;
    }
    int ready = 0, started = 0;
    uint64_t next_ping = 0;
    uint32_t seq = 0;
    for (;;) {
        struct pin_event ev;
        while (pin_input_poll(&ev)) if (ev.type == PIN_EV_QUIT_REQUEST) { pin_mm_shutdown(); return 0; }
        pin_mm_poll();
        struct pin_mm_event e;
        while (pin_mm_event(&e)) {
            char t[200];
            snprintf(t, sizeof t, "multiplayer: event %d slot %d value %d %s %s", e.type, e.slot, e.value, e.user, e.text);
            say(t);
            if (e.type == PIN_MM_EV_READY) ready = 1;
            if (e.type == PIN_MM_EV_CONNECT_FAILED) say(e.text);    // the player sees this in a real game
        }
        if (ready && !started && !pin_mm_lobby()) {
            struct pin_social_invite in;                         // an accepted invite wins over quick match
            int joined = 0;
            while (pin_social_invite_take(&in) == 1)
                if ((in.flags & PIN_SOCIAL_INV_ACCEPTED) && pin_mm_join_invite(in.data, in.len) == PIN_MM_OK) { joined = 1; break; }
            if (joined || pin_mm_quick() == PIN_MM_OK) started = 1;
        }
        uint64_t now = pin_time_us();
        if (pin_mm_lobby() && now >= next_ping) {
            char m[32];
            int n = snprintf(m, sizeof m, "ping %u", (unsigned)++seq);
            pin_mm_broadcast(m, (size_t)n);
            next_ping = now + 1000000;
        }
        char buf[PIN_MM_MAX_PAYLOAD + 1];
        int from;
        long n;
        while ((n = pin_mm_recv(&from, buf, sizeof buf - 1)) > 0) {
            buf[n] = 0;
            char t[160];
            snprintf(t, sizeof t, "multiplayer: from %d: %s", from, buf);
            say(t);
        }
        pin_abi()->sys_yield();
    }
    (void)argc; (void)argv;
}
