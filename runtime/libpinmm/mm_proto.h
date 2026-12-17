/* mm_proto.h - libpinmm's pure part: STUN, candidate strings, sealed peer
 * packets and the replay window. No ABI calls, so it runs on the host
 * (tests/host/run_mm.py).
 *
 * Copyright (c) 2026 The Pinstant SDK authors
 * SPDX-License-Identifier: MIT
 */
#ifndef MM_PROTO_H
#define MM_PROTO_H
#include <stdint.h>
#include <stddef.h>

/* ---- STUN (RFC 5389 binding request / response) ---- */
#define MM_STUN_REQ_LEN 20
void mm_stun_request(uint8_t out[MM_STUN_REQ_LEN], const uint8_t txid[12]);
/* 1 and the mapped address (ip network order) if this is the answer to txid, else 0 */
int  mm_stun_parse(const uint8_t *p, size_t n, const uint8_t txid[12], uint32_t *ip_be, uint16_t *port);

/* ---- candidates: "a.b.c.d:port" ---- */
int  mm_cand_parse(const char *s, uint32_t *ip_be, uint16_t *port);         /* 0 ok, -1 bad */
int  mm_cand_format(char *out, size_t cap, uint32_t ip_be, uint16_t port);   /* chars written */
int  mm_ip_private(uint32_t ip_be);                                          /* RFC 1918 / link-local */

/* ---- peer packets ----
 * header (20 bytes, authenticated): "PMM1" | type | from | to | 0 | salt(4) | counter(8, big endian)
 * then the ChaCha20-Poly1305 ciphertext and its 16-byte tag. The nonce is
 * salt | counter: each member picks a random salt when it joins and never
 * repeats a counter under it. */
#define MM_HDR     20
#define MM_TAG     16
#define MM_OVERHEAD (MM_HDR + MM_TAG)
#define MM_MAX_PAYLOAD 1200
enum { MM_T_PROBE = 1, MM_T_ACK = 2, MM_T_DATA = 3, MM_T_KEEPALIVE = 4, MM_T_BYE = 5 };
struct mm_hdr { uint8_t type, from, to; uint32_t salt; uint64_t ctr; };
/* -> packet length, or -1 (payload too big / cap) */
int  mm_seal(const uint8_t key[32], const struct mm_hdr *h, const void *payload, size_t n, uint8_t *out, size_t cap);
/* -> payload length (written to out), or -1 (not ours / forged / truncated) */
int  mm_open(const uint8_t key[32], const uint8_t *pkt, size_t n, struct mm_hdr *h, void *out, size_t cap);

/* ---- replay window (per peer, per salt) ---- */
struct mm_replay { uint32_t salt; uint64_t top, bits; int any; };
/* 1 = new (and now recorded), 0 = a replay or too old */
int  mm_replay_check(struct mm_replay *r, uint32_t salt, uint64_t ctr);

/* ---- base64 (the lobby key) ---- */
int  mm_b64_decode(const char *s, uint8_t *out, size_t cap);                 /* bytes, -1 bad */
#endif
