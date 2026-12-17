/* GPL-2.0. Run both Quake drivers against the kernel link, with the
 * platform calls and socket allocator supplied by the test. */
#include <assert.h>
#include "quakedef.h"
#include "duo.h"

static int player, next_socket;
static qsocket_t sockets[4];
static byte rx[NET_MAXMESSAGE];
sizebuf_t net_message;
client_static_t cls;
server_t sv;
server_static_t svs;
cvar_t hostname;
int net_activeconnections, net_driverlevel, hostCacheCount;
hostcache_t hostcache[HOSTCACHESIZE];
void Con_Printf(char *fmt, ...) {}
void Sys_Error(char *fmt, ...) { abort(); }
void Sys_Printf(char *fmt, ...) {}
int plat_duo_player(void) { return player; }
int plat_duo_call(unsigned op, void *buf, unsigned n)
{
    return duo_link_call(player - 1, op, buf, n);
}
qsocket_t *NET_NewQSocket(void)
{
    assert(next_socket < 4);
    return &sockets[next_socket++];
}

int main(void)
{
    net_driver_t *loop = net_drivers, *duo = net_drivers + 1;
    net_message.data = rx;
    net_message.maxsize = sizeof rx;
    assert(net_numdrivers == 2 && duo->Init() < 0);
    duo_link_reset(0);
    player = 2;
    assert(duo->Init() == 0 && !duo->Connect("local"));
    qsocket_t *guest = duo->Connect("duo");
    assert(guest && !duo->Connect("duo"));
    sizebuf_t msg = {.data = (byte *)"hello", .cursize = 6};
    assert(duo->QSendMessage(guest, &msg) == 1);
    player = 1;
    qsocket_t *local = loop->Connect("local");
    qsocket_t *one = loop->CheckNewConnections();
    qsocket_t *two = duo->CheckNewConnections();
    assert(local && one && two && !duo->CheckNewConnections());
    assert(duo->QGetMessage(two) == 1 && !memcmp(rx, "hello", 6));
    assert(duo->QGetMessage(two) == 0 && loop->QGetMessage(one) == 0);
    msg.data = (byte *)"world";
    assert(duo->SendUnreliableMessage(two, &msg) == 1);
    msg.data = (byte *)"local";
    assert(loop->QSendMessage(one, &msg) == 1);
    assert(loop->QGetMessage(local) == 1 && !memcmp(rx, "local", 6));
    player = 2;
    assert(duo->QGetMessage(guest) == 2 && !memcmp(rx, "world", 6));
    duo->Close(guest);
    player = 1;
    assert(duo->QGetMessage(two) < 0 && !duo->CanSendMessage(two));
    puts("Quake Duo: early join, loopback isolation, both directions and close passed");
    return 0;
}
