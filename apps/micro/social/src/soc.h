// soc.h - Social microapp: the store's social API as data (no I/O; host-tested
// in ../test/test_soc.c). SPDX-License-Identifier: MIT
#ifndef SOC_H
#define SOC_H
#include <stddef.h>
#include <stdint.h>
#include <pinstant/pin_social.h>

#define SOC_FRIENDS  PIN_SOCIAL_FRIENDS_MAX
#define SOC_REQS     50
#define SOC_INVITES  20
#define SOC_MSGS     40
#define SOC_BODY     504          /* the store allows 500 characters */
#define SOC_FOUND    10

struct soc_friend {
    char name[32], shown[48];
    int  online, idle, unread;
    char game[72], title[64], detail[64];
};
struct soc_person { char name[32], shown[48], standing[16]; };
struct soc_invite {
    char id[32], from[32], shown[48], game[72], title[64];
    uint32_t len;
    uint8_t data[PIN_SOCIAL_DATA];
};
struct soc_msg { int64_t seq; char from[32], to[32], sent[24]; int read; char body[SOC_BODY]; };

struct soc_state {
    int nf, nin, nout, ninv, nmsg;
    struct soc_friend f[SOC_FRIENDS];
    struct soc_person in[SOC_REQS], out[SOC_REQS];
    struct soc_invite inv[SOC_INVITES];
    struct soc_msg msg[SOC_MSGS];       /* new since the cursor (pulse) */
    int64_t cursor;
};

/* What the background tick has already told the player about. */
struct soc_seen {
    int64_t msg_seq;                    /* messages up to here */
    int primed;                         /* the first pulse sets the baseline, no toasts */
    int nreq; char req[SOC_REQS][32];
    int ninv; char inv[SOC_INVITES][32];
};
struct soc_toast { char title[64], body[96], arg[48]; };

int  soc_parse_pulse(const char *js, size_t n, struct soc_state *s);           /* 0 ok, -1 bad */
int  soc_parse_messages(const char *js, size_t n, struct soc_msg *out, int max); /* count, -1 bad */
int  soc_parse_found(const char *js, size_t n, struct soc_person *out, int max); /* count, -1 bad */
int  soc_parse_error(const char *js, size_t n, char *msg, size_t cap);           /* the store's "error" text */
/* {"after":cursor (when >= 0),"playing":{"game_id","detail"} (when game)} */
int  soc_pulse_body(char *out, size_t cap, int64_t cursor, const char *game, const char *detail);
int  soc_invite_body(char *out, size_t cap, const struct pin_social_outgoing *o);
int  soc_text_body(char *out, size_t cap, const char *key, const char *value);   /* {"key":"value"} */
/* The SOC1 list: online first (as the store sorts), state from presence. */
int  soc_to_abi(const struct soc_state *s, struct pin_social_friend *out, int max);
int  soc_badge(const struct soc_state *s);                     /* unread + incoming requests + invites */
/* Up to max toasts for news since *seen (updates it). */
int  soc_news(struct soc_seen *seen, const struct soc_state *s, struct soc_toast *out, int max);
const char *soc_presence_text(const struct soc_friend *f, char *buf, size_t cap);
/* POST /api/v1/mm/token's answer: the token, its life, up to 4 STUN
 * "host:port". 0 ok, -1 bad. */
struct soc_mmtok { char tok[96]; uint32_t ttl; int nstun; char stun[4][96]; };
int  soc_parse_mmtok(const char *js, size_t len, struct soc_mmtok *o);
/* "host:port" -> host and port; 0 ok */
int  soc_split_hostport(const char *s, char *host, size_t cap, uint16_t *port);
int  soc_b64_encode(const uint8_t *in, size_t n, char *out, size_t cap);
int  soc_b64_decode(const char *in, uint8_t *out, size_t cap);  /* bytes, -1 bad */
size_t soc_urlenc(char *out, size_t cap, const char *s);
#endif
