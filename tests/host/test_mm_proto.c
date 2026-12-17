// Host test of libpinmm's pure part (runtime/libpinmm/mm_proto.c): STUN,
// candidates, sealed packets, replay window, base64.   python tests/host/run_mm.py
#include <stdio.h>
#include <string.h>
#include "mm_proto.h"

static int fails, checks;
#define CHECK(c, m) do { checks++; if (!(c)) { printf("FAIL: %s (line %d)\n", m, __LINE__); fails++; } } while (0)

int main(void)
{
    // STUN: request bytes, and a response with XOR-MAPPED-ADDRESS 81.2.3.4:40000
    uint8_t tx[12] = {1,2,3,4,5,6,7,8,9,10,11,12}, rq[MM_STUN_REQ_LEN];
    mm_stun_request(rq, tx);
    CHECK(rq[0] == 0 && rq[1] == 1 && rq[4] == 0x21 && rq[7] == 0x42 && !memcmp(rq + 8, tx, 12), "binding request");
    uint8_t rs[32] = {0x01,0x01,0,12, 0x21,0x12,0xA4,0x42};
    memcpy(rs + 8, tx, 12);
    uint8_t *a = rs + 20;
    a[0] = 0; a[1] = 0x20; a[2] = 0; a[3] = 8; a[4] = 0; a[5] = 1;
    uint16_t xp = 40000 ^ 0x2112; a[6] = (uint8_t)(xp >> 8); a[7] = (uint8_t)xp;
    uint8_t ip[4] = {81,2,3,4}, mg[4] = {0x21,0x12,0xA4,0x42};
    for (int i = 0; i < 4; i++) a[8 + i] = ip[i] ^ mg[i];
    uint32_t got_ip = 0; uint16_t got_port = 0;
    CHECK(mm_stun_parse(rs, 32, tx, &got_ip, &got_port) == 1 && !memcmp(&got_ip, ip, 4) && got_port == 40000, "xor-mapped address");
    uint8_t other[12] = {0};
    CHECK(mm_stun_parse(rs, 32, other, &got_ip, &got_port) == 0, "another transaction: ignored");
    CHECK(mm_stun_parse(rs, 19, tx, &got_ip, &got_port) == 0, "truncated");
    rs[3] = 200;
    CHECK(mm_stun_parse(rs, 32, tx, &got_ip, &got_port) == 0, "length past the packet");

    // candidates
    uint32_t cip; uint16_t cp; char s[32];
    CHECK(mm_cand_parse("192.168.0.10:40000", &cip, &cp) == 0 && cp == 40000 && mm_ip_private(cip), "parse lan");
    mm_cand_format(s, sizeof s, cip, cp);
    CHECK(!strcmp(s, "192.168.0.10:40000"), "format");
    CHECK(mm_cand_parse("81.2.3.4:1", &cip, &cp) == 0 && !mm_ip_private(cip), "public");
    CHECK(mm_cand_parse("100.72.0.1:5", &cip, &cp) == 0 && mm_ip_private(cip), "carrier NAT counts as private");
    CHECK(mm_cand_parse("256.1.1.1:5", &cip, &cp) && mm_cand_parse("1.1.1.1:0", &cip, &cp) &&
          mm_cand_parse("1.1.1.1:70000", &cip, &cp) && mm_cand_parse("1.1.1.1:5x", &cip, &cp) && mm_cand_parse(0, &cip, &cp), "bad ones");

    // sealing
    uint8_t key[32], key2[32], pkt[1400], out[1300];
    for (int i = 0; i < 32; i++) { key[i] = (uint8_t)i; key2[i] = (uint8_t)(i + 1); }
    struct mm_hdr h = { MM_T_DATA, 2, 0, 0xdeadbeef, 7 }, g;
    int n = mm_seal(key, &h, "hello", 5, pkt, sizeof pkt);
    CHECK(n == 5 + MM_OVERHEAD, "sealed length");
    CHECK(mm_open(key, pkt, (size_t)n, &g, out, sizeof out) == 5 && !memcmp(out, "hello", 5) && g.type == MM_T_DATA &&
          g.from == 2 && g.to == 0 && g.salt == 0xdeadbeef && g.ctr == 7, "opens");
    CHECK(mm_open(key2, pkt, (size_t)n, &g, out, sizeof out) < 0, "another lobby's key: refused");
    pkt[5] = 3;
    CHECK(mm_open(key, pkt, (size_t)n, &g, out, sizeof out) < 0, "header changed (from): refused");
    pkt[5] = 2; pkt[MM_HDR] ^= 1;
    CHECK(mm_open(key, pkt, (size_t)n, &g, out, sizeof out) < 0, "ciphertext changed: refused");
    pkt[MM_HDR] ^= 1;
    CHECK(mm_open(key, pkt, (size_t)n - 1, &g, out, sizeof out) < 0, "truncated: refused");
    CHECK(mm_open(key, pkt, (size_t)n, &g, out, 4) < 0, "too small a buffer: refused");
    CHECK(mm_seal(key, &h, out, MM_MAX_PAYLOAD + 1, pkt, sizeof pkt) < 0, "too big");
    memcpy(pkt, "XMM1", 4);
    CHECK(mm_open(key, pkt, (size_t)n, &g, out, sizeof out) < 0, "not ours");

    // replay window
    struct mm_replay r = {0};
    CHECK(mm_replay_check(&r, 1, 10) && !mm_replay_check(&r, 1, 10), "a replay is refused");
    CHECK(mm_replay_check(&r, 1, 12) && mm_replay_check(&r, 1, 11) && !mm_replay_check(&r, 1, 11), "out of order once");
    CHECK(mm_replay_check(&r, 1, 100) && !mm_replay_check(&r, 1, 30), "too old");
    CHECK(mm_replay_check(&r, 2, 1), "a new salt (re-joined) starts over");

    // base64
    uint8_t k[40];
    CHECK(mm_b64_decode("aGVsbG8=", k, sizeof k) == 5 && !memcmp(k, "hello", 5), "b64");
    CHECK(mm_b64_decode("AAECAwQFBgcICQoLDA0ODxAREhMUFRYXGBkaGxwdHh8=", k, sizeof k) == 32 && k[31] == 31, "a 32-byte key");
    CHECK(mm_b64_decode("a*b", k, sizeof k) < 0, "bad b64");
    printf("mm_proto: %d checks, %d failed\n", checks, fails);
    return fails != 0;
}
