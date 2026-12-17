/*
Copyright (C) 1996-1997 Id Software, Inc.

This program is free software; you can redistribute it and/or
modify it under the terms of the GNU General Public License
as published by the Free Software Foundation; either version 2
of the License, or (at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  

See the GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program; if not, write to the Free Software
Foundation, Inc., 59 Temple Place - Suite 330, Boston, MA  02111-1307, USA.

*/
#include "quakedef.h"

#include "net_loop.h"
#include "pi_platform.h"
#include <pinstant/pin_duo_link.h>

/* The second endpoint is always the other process on this console. Driver 0
 * remains Quake's normal loopback for the listen server's local client. */
static int Duo_Init(void) { return plat_duo_player() ? 0 : -1; }
static void Duo_Nop(qboolean flag) { (void)flag; }
static void Duo_Shutdown(void) {}
static qsocket_t *Duo_Open(unsigned op)
{
    if (plat_duo_call(op, NULL, 0) != 1) return NULL;
    qsocket_t *s = NET_NewQSocket();
    if (!s) {
        plat_duo_call(PIN_DUO_CLOSE, NULL, 0);
        return NULL;
    }
    Q_strcpy(s->address, op == PIN_DUO_JOIN ? "duo-host" : "duo-guest");
    Sys_Printf("Quake Duo: linked to %s\n", s->address);
    return s;
}
static qsocket_t *Duo_Connect(char *host)
{
    return plat_duo_player() == 2 && host && !Q_strcasecmp(host, "duo")
        ? Duo_Open(PIN_DUO_JOIN) : NULL;
}
static qsocket_t *Duo_Accept(void)
{
    return plat_duo_player() == 1 ? Duo_Open(PIN_DUO_ACCEPT) : NULL;
}
static int Duo_Read(qsocket_t *s)
{
    int r = plat_duo_call(PIN_DUO_RECV, net_message.data, net_message.maxsize);
    if (r <= 0) return r;
    net_message.cursize = r & ~PIN_DUO_FAST_FLAG;
    return (r & PIN_DUO_FAST_FLAG) ? 2 : 1;
}
static int Duo_Write(qsocket_t *s, sizebuf_t *m)
{
    return plat_duo_call(PIN_DUO_SEND, m->data, m->cursize);
}
static int Duo_Fast(qsocket_t *s, sizebuf_t *m)
{
    return plat_duo_call(PIN_DUO_FAST, m->data, m->cursize);
}
static qboolean Duo_Ready(qsocket_t *s)
{
    return plat_duo_call(PIN_DUO_SPACE, NULL, 0) > 0;
}
static qboolean Duo_FastReady(qsocket_t *s)
{
    return plat_duo_call(PIN_DUO_SPACE, NULL, 0) > 1;
}
static void Duo_Close(qsocket_t *s) { plat_duo_call(PIN_DUO_CLOSE, NULL, 0); }

net_driver_t net_drivers[MAX_NET_DRIVERS] =
{
	{
	"Loopback",
	false,
	Loop_Init,
	Loop_Listen,
	Loop_SearchForHosts,
	Loop_Connect,
	Loop_CheckNewConnections,
	Loop_GetMessage,
	Loop_SendMessage,
	Loop_SendUnreliableMessage,
	Loop_CanSendMessage,
	Loop_CanSendUnreliableMessage,
	Loop_Close,
	Loop_Shutdown
	},
    {
        "Duo", false, Duo_Init, Duo_Nop, Duo_Nop, Duo_Connect, Duo_Accept,
        Duo_Read, Duo_Write, Duo_Fast, Duo_Ready, Duo_FastReady, Duo_Close, Duo_Shutdown
    }
};
int net_numdrivers = 2;

net_landriver_t	net_landrivers[MAX_NET_DRIVERS];
int net_numlandrivers = 0;
