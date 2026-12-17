# Matchmaking (libpinmm, `pin_mm.h`)

Online play between Pinstant consoles: lobbies on the store, then a direct,
encrypted UDP link between the players. Header: `include/pinstant/pin_mm.h`.
Sample: `samples/multiplayer`.

## What you need

- `"permissions": ["multiplayer"]` in the manifest (`pin.json` `manifest`).
  It is the only permission a game may ask for, and the store reviews it.
- `"build": {"libs": ["pinmm"]}` (links libpinhttp, libpinsys and mbedTLS).
- A console signed in to a store with the Social app installed (it fetches
  the game's matchmaking token), on an OS with SOC1 matchmaking. Otherwise
  `pin_mm_init` returns `PIN_MM_E_NOSYS` or `PIN_MM_E_SIGNED_OUT`: hide your
  online menu.

What `"multiplayer"` lets a game do (and nothing more): UDP to any address;
HTTPS to its store (the only host name it can resolve, port 443 only);
read the system's root certificates. It never sees the player's account.

## The flow

```c
struct pin_mm_config c = PIN_MM_CONFIG_INIT;
c.protocol = 3;            // bump when your netcode changes: only equal ones match
c.mode = "race";           // your own string; lists and quick match filter on it
c.max_players = 4;         // 2..16
pin_mm_init(&c);           // token (from the Social app), UDP socket, STUN
// every frame:
pin_mm_poll();
while (pin_mm_event(&ev)) ...
```

1. `PIN_MM_EV_READY`: lobby calls may start.
2. `pin_mm_quick()` (the fullest public lobby that fits, else a new one),
   `pin_mm_create()` with `c.visibility` `"public"` / `"friends"` /
   `"invite"`, or `pin_mm_list()` then `pin_mm_join(id)`.
3. `PIN_MM_EV_JOINED`, then `MEMBER_JOINED` / `MEMBER_LEFT` as people come
   and go (`pin_mm_lobby()` has the members, the host and your slot).
4. `PIN_MM_EV_CONNECTED` per peer once the direct link works.
5. The host calls `pin_mm_start()`; everyone gets `PIN_MM_EV_STARTED`.
6. `pin_mm_send(slot, ...)`, `pin_mm_broadcast(...)`, `pin_mm_recv(...)`.

## Rules

- **Host-client.** The host is the earliest member still there. It talks to
  every client; clients talk only to the host. If the host goes, the store
  names the next one: `PIN_MM_EV_HOST_CHANGED` (`.slot` = new host,
  `.value` = epoch). Moving your game state there is up to you.
- **Direct only, no relay.** Each console posts its LAN address and what
  STUN saw; both ends send probes to every address at once (hole punching).
  If nothing answers within 10 s you get `PIN_MM_EV_CONNECT_FAILED`: show
  its `.text` ("Couldn't connect directly to ...: your network or theirs
  blocks direct connections (both behind carrier NAT?) ...").
- **Encrypted.** ChaCha20-Poly1305 with a 32-byte key the store gives the
  lobby's members over HTTPS; a random per-join salt and a counter make each
  nonce; old and repeated packets are dropped. Strangers can't read or
  inject.
- **Unreliable.** UDP, up to `PIN_MM_MAX_PAYLOAD` (1200) bytes, no order:
  sequence and resend what matters.
- **Who can join.** Public: anyone signed in. Friends: the host's friends.
  Invite: whoever got an invite. Blocked players never match, either way.
  There is no lobby chat.
- **Region** is the player's setting (Social > Settings: auto, eu, na, sa,
  asia, oce, af); set `c.region` only to override it.

## Invites

`pin_mm_invite("friend")` sends a social invite to your game carrying a
one-use ticket for the lobby. When the friend accepts it in the Social app,
the OS starts (or resumes) your game with `--social-join`, and the invite
comes from `pin_social_invite_take()` with `PIN_SOCIAL_INV_ACCEPTED`:

```c
struct pin_social_invite in;
while (pin_social_invite_take(&in) == 1)
    if (in.flags & PIN_SOCIAL_INV_ACCEPTED) pin_mm_join_invite(in.data, in.len);
```

Without the flag (an invite that arrived while playing), ask first.

## Store side

`/api/v1/mm` on the store (`app/mm.py`): token (`POST /token`, the Social
app's), `GET/POST /lobbies`, `POST /quick`, `POST /lobbies/<id>/join`,
`poll` (about once a second: heartbeat, ready, addresses), `leave`, `start`,
`kick`, `invite`. Members silent for 20 s are dropped; a host silent for 10 s
is replaced.
