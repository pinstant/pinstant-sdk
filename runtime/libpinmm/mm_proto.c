/* mm_proto.c - see mm_proto.h.
 *
 * Copyright (c) 2026 The Pinstant SDK authors
 * SPDX-License-Identifier: MIT
 */
#include "mm_proto.h"
#include <string.h>
#include <stdio.h>
#include "mbedtls/chachapoly.h"

#define STUN_MAGIC 0x2112A442u

static void be16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }
static void be32(uint8_t *p, uint32_t v) { for (int i = 0; i < 4; i++) p[i] = (uint8_t)(v >> (24 - 8 * i)); }
static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] << 8 | p[1]); }
static uint32_t rd32(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }

void mm_stun_request(uint8_t out[MM_STUN_REQ_LEN], const uint8_t txid[12])
{
    be16(out, 0x0001);              /* Binding Request */
    be16(out + 2, 0);
    be32(out + 4, STUN_MAGIC);
    memcpy(out + 8, txid, 12);
}

int mm_stun_parse(const uint8_t *p, size_t n, const uint8_t txid[12], uint32_t *ip_be, uint16_t *port)
{
    if (n < 20 || rd16(p) != 0x0101 || rd32(p + 4) != STUN_MAGIC || memcmp(p + 8, txid, 12)) return 0;
    size_t len = rd16(p + 2);
    if (20 + len > n) return 0;
    int got = 0;
    for (size_t o = 20; o + 4 <= 20 + len;) {
        uint16_t t = rd16(p + o), l = rd16(p + o + 2);
        const uint8_t *v = p + o + 4;
        if (o + 4 + l > 20 + len) break;
        if ((t == 0x0020 || (t == 0x0001 && !got)) && l >= 8 && v[1] == 0x01) {   /* IPv4 */
            uint16_t pt = rd16(v + 2);
            uint32_t ip = rd32(v + 4);
            if (t == 0x0020) { pt ^= (uint16_t)(STUN_MAGIC >> 16); ip ^= STUN_MAGIC; }
            uint8_t b[4]; be32(b, ip);
            memcpy(ip_be, b, 4);        /* network order in memory */
            *port = pt;
            got = 1 + (t == 0x0020);
        }
        o += 4 + ((l + 3u) & ~3u);
    }
    return got ? 1 : 0;
}

int mm_cand_parse(const char *s, uint32_t *ip_be, uint16_t *port)
{
    unsigned a, b, c, d, pt;
    char tail;
    if (!s || sscanf(s, "%u.%u.%u.%u:%u%c", &a, &b, &c, &d, &pt, &tail) != 5) return -1;
    if (a > 255 || b > 255 || c > 255 || d > 255 || !pt || pt > 65535) return -1;
    uint8_t q[4] = { (uint8_t)a, (uint8_t)b, (uint8_t)c, (uint8_t)d };
    memcpy(ip_be, q, 4);
    *port = (uint16_t)pt;
    return 0;
}

int mm_cand_format(char *out, size_t cap, uint32_t ip_be, uint16_t port)
{
    uint8_t q[4];
    memcpy(q, &ip_be, 4);
    return snprintf(out, cap, "%u.%u.%u.%u:%u", q[0], q[1], q[2], q[3], port);
}

int mm_ip_private(uint32_t ip_be)
{
    uint8_t q[4];
    memcpy(q, &ip_be, 4);
    return q[0] == 10 || (q[0] == 172 && (q[1] & 0xf0) == 16) || (q[0] == 192 && q[1] == 168) ||
           (q[0] == 169 && q[1] == 254) || (q[0] == 100 && (q[1] & 0xc0) == 64);   /* 100.64/10: carrier NAT */
}

static void hdr_write(uint8_t *p, const struct mm_hdr *h)
{
    memcpy(p, "PMM1", 4);
    p[4] = h->type; p[5] = h->from; p[6] = h->to; p[7] = 0;
    be32(p + 8, h->salt);
    be32(p + 12, (uint32_t)(h->ctr >> 32));
    be32(p + 16, (uint32_t)h->ctr);
}

int mm_seal(const uint8_t key[32], const struct mm_hdr *h, const void *payload, size_t n, uint8_t *out, size_t cap)
{
    if (n > MM_MAX_PAYLOAD || cap < n + MM_OVERHEAD) return -1;
    hdr_write(out, h);
    uint8_t nonce[12];
    memcpy(nonce, out + 8, 12);                 /* salt | counter */
    mbedtls_chachapoly_context c;
    mbedtls_chachapoly_init(&c);
    int r = mbedtls_chachapoly_setkey(&c, key) ||
            mbedtls_chachapoly_encrypt_and_tag(&c, n, nonce, out, MM_HDR, payload, out + MM_HDR, out + MM_HDR + n);
    mbedtls_chachapoly_free(&c);
    return r ? -1 : (int)(n + MM_OVERHEAD);
}

int mm_open(const uint8_t key[32], const uint8_t *pkt, size_t n, struct mm_hdr *h, void *out, size_t cap)
{
    if (n < MM_OVERHEAD || memcmp(pkt, "PMM1", 4) || pkt[7]) return -1;
    size_t m = n - MM_OVERHEAD;
    if (m > cap || m > MM_MAX_PAYLOAD) return -1;
    uint8_t nonce[12];
    memcpy(nonce, pkt + 8, 12);
    mbedtls_chachapoly_context c;
    mbedtls_chachapoly_init(&c);
    int r = mbedtls_chachapoly_setkey(&c, key) ||
            mbedtls_chachapoly_auth_decrypt(&c, m, nonce, pkt, MM_HDR, pkt + MM_HDR + m, pkt + MM_HDR, out);
    mbedtls_chachapoly_free(&c);
    if (r) return -1;
    h->type = pkt[4]; h->from = pkt[5]; h->to = pkt[6];
    h->salt = rd32(pkt + 8);
    h->ctr = (uint64_t)rd32(pkt + 12) << 32 | rd32(pkt + 16);
    return (int)m;
}

int mm_replay_check(struct mm_replay *r, uint32_t salt, uint64_t ctr)
{
    if (!r->any || r->salt != salt) {           /* a new session of that peer (it re-joined) */
        r->any = 1; r->salt = salt; r->top = ctr; r->bits = 1;
        return 1;
    }
    if (ctr > r->top) {
        uint64_t d = ctr - r->top;
        r->bits = d >= 64 ? 1 : (r->bits << d) | 1;
        r->top = ctr;
        return 1;
    }
    uint64_t d = r->top - ctr;
    if (d >= 64 || (r->bits >> d & 1)) return 0;
    r->bits |= 1ull << d;
    return 1;
}

static int b64v(char c)
{
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+' || c == '-') return 62;
    if (c == '/' || c == '_') return 63;
    return -1;
}

int mm_b64_decode(const char *s, uint8_t *out, size_t cap)
{
    uint32_t acc = 0;
    int bits = 0;
    size_t n = 0;
    for (; *s && *s != '='; s++) {
        int v = b64v(*s);
        if (v < 0) return -1;
        acc = acc << 6 | (uint32_t)v;
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            if (n >= cap) return -1;
            out[n++] = (uint8_t)(acc >> bits);
        }
    }
    return (int)n;
}
