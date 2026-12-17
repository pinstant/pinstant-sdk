/* Pinstant local Doom multiplayer. GPL-2.0.
 * Same engine and content for both copies. Feed the other player's
 * commands through Crispy's existing lockstep and consistency checks. */
#include <string.h>
#include <pinstant/pin.h>
#include <pinstant/pin_duo_link.h>
#include "doomtype.h"
#include "d_loop.h"
#include "i_system.h"
#include "net_client.h"

void I_PinPump(void);
static const struct pin_duo_link *duo_api;
static int side, started, received;
static uint64_t deadline;
typedef struct { int tic; ticcmd_t command; } duo_packet;

int I_DuoSide(void)
{
#ifndef HOST_PIN_H
    const struct pin_boot *b = pin_boot_info();
    if (b && b->get_abi)
        duo_api = (const void *)b->get_abi(PIN_DUO_LINK_ABI, sizeof *duo_api);
#endif
    return duo_api && duo_api->major == PIN_DUO_LINK_ABI && duo_api->call
         ? duo_api->call(PIN_DUO_INDEX, NULL, 0) : -1;
}

boolean I_DuoConnect(void)
{
    side = I_DuoSide();
    if (side == -1) return false;
    if ((side != 0 && side != 1) || (side && duo_api->call(PIN_DUO_JOIN, NULL, 0) != 1))
        I_Error("Doom Duo join failed");
    deadline = pin_time_us() + 30000000;
    net_client_connected = true;
    return true;
}

void NET_CL_StartGame(net_gamesettings_t *settings) { (void)settings; }
boolean NET_CL_GetSettings(net_gamesettings_t *settings)
{
    if (!net_client_connected) return false;
    /* BlockUntilStart polls with this settings object, then D_StartNetGame
     * asks again. Never consume the first tic as another setup packet. */
    if (started) return true;
    I_PinPump();
    if (pin_time_us() >= deadline) I_Error("Doom Duo startup timed out");
    if (!side) {
        int ok = duo_api->call(PIN_DUO_ACCEPT, NULL, 0);
        if (!ok) return false;
        if (ok < 0) I_Error("Doom Duo accept failed");
        settings->num_players = 2;
        settings->deathmatch = duo_api->call(PIN_DUO_MODE, NULL, 0) == 1;
        settings->nomonsters = settings->deathmatch;
        settings->new_sync = true;
        settings->ticdup = 1;
        settings->loadgame = -1;
        if (duo_api->call(PIN_DUO_SEND, settings, sizeof *settings) != 1)
            I_Error("Doom Duo setup failed");
    } else {
        int n = duo_api->call(PIN_DUO_RECV, settings, sizeof *settings);
        if (!n) return false;
        if (n != sizeof *settings || settings->num_players != 2)
            I_Error("Doom Duo invalid setup");
    }
    settings->consoleplayer = side;
    started = 1;
    received = 0;
    pin_log("Doom Duo: P%d %s episode %d map %d", side + 1,
            settings->deathmatch ? "deathmatch" : "co-op", settings->episode, settings->map);
    return true;
}

void NET_CL_SendTiccmd(ticcmd_t *cmd, int tic)
{
    /* BuildNewTic limits either player to nine outstanding commands.
     * DU1L carries sixteen reliable packets in each direction. */
    duo_packet p = { tic, *cmd };
    if (duo_api->call(PIN_DUO_SEND, &p, sizeof p) != 1)
        I_Error("Doom Duo lost peer at tic %d", tic);
}

void NET_CL_Run(void)
{
    if (!started) return;
    duo_packet p;
    for (;;) {
        int n = duo_api->call(PIN_DUO_RECV, &p, sizeof p);
        if (!n) break;
        if (n != sizeof p || p.tic != received)
            I_Error("Doom Duo unexpected packet at tic %d", received);
        ticcmd_t cmds[NET_MAXPLAYERS] = {0};
        boolean ingame[NET_MAXPLAYERS] = {true, true};
        cmds[1 - side] = p.command;
        D_ReceiveTic(cmds, ingame);
        if (++received == 175)
            pin_log("Doom Duo: P%d received 175 tics", side + 1);
    }
}

void NET_CL_Disconnect(void)
{
    if (net_client_connected) duo_api->call(PIN_DUO_CLOSE, NULL, 0);
    net_client_connected = false;
    started = 0;
}
