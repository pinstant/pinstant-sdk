/* pin_mm.h - matchmaking for "multiplayer" games: lobbies on the store,
 * direct encrypted UDP between consoles (libpinmm).
 *
 * Copyright (c) 2026 The Pinstant SDK authors
 * SPDX-License-Identifier: MIT
 *
 * Link it with "build": {"libs": ["pinmm"]} and ask for the permission:
 * "permissions": ["multiplayer"] (the store reviews it). Full guide:
 * docs/matchmaking.md.
 *
 * Model (as pin_http): nothing blocks, no threads. Call pin_mm_poll() every
 * frame, take events with pin_mm_event(), send and receive with
 * pin_mm_send() / pin_mm_recv(). One lobby at a time.
 *
 *   struct pin_mm_config c = PIN_MM_CONFIG_INIT;
 *   c.protocol = 3;                    // bump when your netcode changes
 *   c.mode = "race";
 *   c.max_players = 4;
 *   if (pin_mm_init(&c) == PIN_MM_OK) pin_mm_quick();
 *   ... every frame:
 *   pin_mm_poll();
 *   struct pin_mm_event ev;
 *   while (pin_mm_event(&ev)) switch (ev.type) { ... }
 *   while ((n = pin_mm_recv(&from, buf, sizeof buf)) > 0) handle(from, buf, n);
 *
 * Topology: host-client. The host is the earliest member still there; it
 * talks to every client, clients only to the host (pin_mm_send to a
 * client from a client fails with PIN_MM_E_NOPEER). If the host goes, the
 * store names the next one (PIN_MM_EV_HOST_CHANGED): moving the game state
 * is the game's job.
 *
 * Connections are direct only (no relay). If no address pair works (both
 * players behind carrier NAT, for example) the peer gets
 * PIN_MM_EV_CONNECT_FAILED; show ev.text, which says so plainly.
 *
 * Packets are encrypted and authenticated (ChaCha20-Poly1305) with a key the
 * store gives the lobby's members over HTTPS; anything else is dropped.
 * Payloads are at most PIN_MM_MAX_PAYLOAD bytes; delivery is unreliable and
 * unordered (UDP): number and resend what matters.
 */
#ifndef PIN_MM_H
#define PIN_MM_H
#include <stdint.h>
#include <stddef.h>

#define PIN_MM_MAX_PAYLOAD 1200
#define PIN_MM_MAX_PLAYERS 16

#define PIN_MM_OK            0
#define PIN_MM_E_NOSYS     (-1)   /* this OS has no matchmaking (or the game lacks "multiplayer") */
#define PIN_MM_E_SIGNED_OUT (-2)  /* no store account on this console */
#define PIN_MM_E_BUSY      (-3)   /* a lobby call is under way */
#define PIN_MM_E_STATE     (-4)   /* not in a lobby / already in one / not the host */
#define PIN_MM_E_NOPEER    (-5)   /* no such member, or not connected to it */
#define PIN_MM_E_INVAL     (-6)
#define PIN_MM_E_NET       (-7)   /* no network / UDP socket */

struct pin_mm_config {
    uint32_t    protocol;      /* only equal protocols match */
    const char *mode;          /* game-defined, up to 32 of [A-Za-z0-9._:-]; "" any */
    uint32_t    max_players;   /* 2..16 */
    const char *visibility;    /* "public" (default), "friends", "invite" (pin_mm_create) */
    const char *attrs;         /* up to 512 bytes the game shows in lists */
    int         drop_in;       /* joins allowed after pin_mm_start */
    const char *region;        /* NULL: the player's setting (Social > Settings) */
    uint16_t    port;          /* local UDP port; 0 = any */
};
#define PIN_MM_CONFIG_INIT { 0, "", 2, "public", "", 0, 0, 0 }

enum {
    PIN_MM_EV_NONE = 0,
    PIN_MM_EV_READY,          /* token and STUN done: lobby calls may start */
    PIN_MM_EV_JOINED,         /* in a lobby (created, quick-matched or joined) */
    PIN_MM_EV_LIST,           /* pin_mm_list results: pin_mm_listed() */
    PIN_MM_EV_MEMBER_JOINED,  /* .slot, .user */
    PIN_MM_EV_MEMBER_LEFT,    /* .slot, .user */
    PIN_MM_EV_HOST_CHANGED,   /* .slot = the new host, .value = host epoch */
    PIN_MM_EV_STARTED,        /* the host started the match */
    PIN_MM_EV_CONNECTED,      /* .slot: direct link up */
    PIN_MM_EV_CONNECT_FAILED, /* .slot: no direct path; .text says so */
    PIN_MM_EV_LEFT,           /* out of the lobby (left, kicked, closed) */
    PIN_MM_EV_ERROR,          /* .value = HTTP status or PIN_MM_E_*, .text */
};
struct pin_mm_event {
    int  type;
    int  slot;                /* member slot, -1 if none */
    int  value;
    char user[32];
    char text[128];
};

struct pin_mm_member {
    char user[32], display[48];
    int  slot, ready, host, connected, me;
};
struct pin_mm_lobby {
    char     id[24];
    char     mode[33], region[8], state[12], attrs[513];
    uint32_t protocol, max_players, host_epoch;
    int      n, host_slot, my_slot;
    struct pin_mm_member m[PIN_MM_MAX_PLAYERS];
};
struct pin_mm_listing {
    char id[24], host[32], mode[33], region[8], attrs[129];
    int  players, max_players;
};

int  pin_mm_init(const struct pin_mm_config *c);  /* gets the token, opens UDP, asks STUN */
void pin_mm_shutdown(void);                        /* leaves, closes everything */
int  pin_mm_poll(void);                            /* every frame */
int  pin_mm_event(struct pin_mm_event *ev);        /* 1 = one taken */

int  pin_mm_quick(void);                           /* join the fullest fitting public lobby, else create one */
int  pin_mm_create(void);
int  pin_mm_list(void);                            /* -> PIN_MM_EV_LIST */
int  pin_mm_listed(struct pin_mm_listing *out, int max);
int  pin_mm_join(const char *lobby_id);
/* An invite (pin_social_invite_take) from pin_mm_invite: joins its lobby.
 * PIN_MM_E_INVAL if it isn't a matchmaking invite. */
int  pin_mm_join_invite(const void *data, uint32_t len);
int  pin_mm_leave(void);
int  pin_mm_ready(int ready);
int  pin_mm_start(void);                           /* host */
int  pin_mm_kick(const char *user);                /* host */
int  pin_mm_invite(const char *friend_user);       /* a social invite with a one-use ticket */
const struct pin_mm_lobby *pin_mm_lobby(void);     /* NULL when not in one */

int  pin_mm_send(int slot, const void *p, size_t n);   /* PIN_MM_OK or PIN_MM_E_* */
int  pin_mm_broadcast(const void *p, size_t n);        /* host: every connected client; client: the host */
long pin_mm_recv(int *slot, void *buf, size_t cap);    /* bytes, 0 none */
#endif
