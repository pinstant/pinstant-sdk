/* GPL-2.0. Test the Doom adapter against the kernel's real ordered link. */
#include <assert.h>
#include <stdlib.h>
#include <stdio.h>
#include "../src/pin/i_duo.c"
#include "duo.h"

boolean net_client_connected;
static int local, got;
void I_Error(const char *fmt, ...) { abort(); }
uint64_t pin_time_us(void) { return 1; }
void I_PinPump(void) {}
void pin_log(const char *fmt, ...) {}
static int relay(unsigned op, void *p, unsigned n) { return duo_link_call(local, op, p, n); }
static int peer(unsigned op, void *p, unsigned n) { return duo_link_call(1-local, op, p, n); }
void D_ReceiveTic(ticcmd_t *cmds, boolean *mask)
{
    assert(mask[0] && mask[1] && !mask[2]);
    assert(cmds[1-local].angleturn == got && cmds[local].angleturn == 0);
    got++;
}

int main(void)
{
    static const struct pin_duo_link api = { PIN_DUO_LINK_ABI, 0, sizeof api, 0, relay };
    assert(!I_DuoConnect());
    duo_api = &api;
    for (local = 0; local <= 1; ++local) for (int mode = 0; mode <= 1; ++mode) {
        duo_link_reset(mode);
        assert(I_DuoConnect());
        net_gamesettings_t m = {0}, other = {0};
        assert(!NET_CL_GetSettings(&m));
        if (local) {
            assert(peer(PIN_DUO_ACCEPT,NULL,0) == 1);
            other.num_players = 2;
            other.deathmatch = mode;
            assert(peer(PIN_DUO_SEND,&other,sizeof other) == 1);
        } else assert(peer(PIN_DUO_JOIN,NULL,0) == 1);
        assert(NET_CL_GetSettings(&m));
        assert(m.deathmatch == mode && m.num_players == 2 && m.consoleplayer == local);
        if (!local) assert(peer(PIN_DUO_RECV,&other,sizeof other) == sizeof other);
        got = 0;
        for (int i = 0; i < 300; ++i) {
            ticcmd_t cmd = { .angleturn = i };
            NET_CL_SendTiccmd(&cmd,i);
            duo_packet p;
            assert(peer(PIN_DUO_RECV,&p,sizeof p) == sizeof p);
            assert(p.tic == i && p.command.angleturn == i);
            assert(peer(PIN_DUO_SEND,&p,sizeof p) == 1);
            if (!i) assert(NET_CL_GetSettings(&m));
            if (i % 9 == 8) NET_CL_Run();
        }
        NET_CL_Run();
        assert(got == 300);
        NET_CL_Disconnect();
        assert(peer(PIN_DUO_SPACE,NULL,0) < 0);
    }
    puts("Doom Duo: both players and modes, 1200 tics and disconnect passed");
}
