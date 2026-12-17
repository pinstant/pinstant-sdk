// test_soc.c - host test of soc.c (run.py). SPDX-License-Identifier: MIT
#include <stdio.h>
#include <string.h>
#include "soc.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)

static const char *pulse(int cursor, const char *msgs, const char *incoming, const char *invites)
{
    static char b[4096];
    snprintf(b, sizeof b,
        "{\"friends\":[{\"username\":\"ann\",\"display\":\"Ann\",\"unread\":2,\"presence\":{\"online\":true,\"idle\":false,"
        "\"playing\":{\"id\":\"org.test.kart\",\"title\":\"Kart\"},\"detail\":\"Lap 2\"}},"
        "{\"username\":\"bob\",\"display\":\"\",\"unread\":0,\"presence\":{\"online\":true,\"idle\":true,\"playing\":null,\"detail\":null}},"
        "{\"username\":\"cy\",\"display\":\"Cy\",\"unread\":0,\"presence\":{\"online\":false}}],"
        "\"incoming\":[%s],\"outgoing\":[],\"invites\":[%s],\"messages\":[%s],\"cursor\":%d}", incoming, invites, msgs, cursor);
    return b;
}

int main(void)
{
    static struct soc_state s;
    struct soc_seen seen;
    struct soc_toast t[4];
    memset(&s, 0, sizeof s);
    memset(&seen, 0, sizeof seen);
    const char *eve = "{\"username\":\"eve\",\"display\":\"Eve\"}";
    const char *inv = "{\"id\":\"i1\",\"from\":{\"username\":\"ann\",\"display\":\"Ann\"},\"game\":{\"id\":\"org.test.kart\",\"title\":\"Kart\"},\"data\":\"cm9vbT00Mg==\"}";
    const char *p = pulse(10, "", eve, "");
    CHECK(soc_parse_pulse(p, strlen(p), &s) == 0);
    CHECK(s.nf == 3 && s.nin == 1 && s.cursor == 10);
    CHECK(!strcmp(s.f[0].game, "org.test.kart") && !strcmp(s.f[0].detail, "Lap 2") && s.f[0].unread == 2);
    CHECK(!strcmp(s.f[1].shown, "bob"));                     // no display name: the username
    char b[160];
    CHECK(!strcmp(soc_presence_text(&s.f[0], b, sizeof b), "Playing Kart - Lap 2"));
    CHECK(!strcmp(soc_presence_text(&s.f[1], b, sizeof b), "Away"));
    CHECK(!strcmp(soc_presence_text(&s.f[2], b, sizeof b), "Offline"));
    struct pin_social_friend abi[4];
    CHECK(soc_to_abi(&s, abi, 4) == 3 && abi[0].state == PIN_SOCIAL_PLAYING && abi[1].state == PIN_SOCIAL_AWAY &&
          abi[2].state == PIN_SOCIAL_OFFLINE && !strcmp(abi[0].game_title, "Kart"));
    CHECK(soc_badge(&s) == 3);
    // the first pulse sets the baseline: no toasts for old news
    CHECK(soc_news(&seen, &s, t, 4) == 0 && seen.msg_seq == 10);
    // new message + new request + invite
    const char *m = "{\"seq\":11,\"from\":\"ann\",\"to\":\"me\",\"body\":\"race?\"},{\"seq\":12,\"from\":\"ann\",\"to\":\"me\",\"body\":\"now?\"},"
                    "{\"seq\":13,\"from\":\"me\",\"to\":\"ann\",\"body\":\"mine\"}";
    const char *ev2 = "{\"username\":\"eve\",\"display\":\"Eve\"},{\"username\":\"gus\",\"display\":\"Gus\"}";
    p = pulse(13, m, ev2, inv);
    CHECK(soc_parse_pulse(p, strlen(p), &s) == 0 && s.nmsg == 3 && s.ninv == 1);
    CHECK(s.inv[0].len == 7 && !memcmp(s.inv[0].data, "room=42", 7));
    int k = soc_news(&seen, &s, t, 4);
    CHECK(k == 3);
    CHECK(!strcmp(t[0].title, "Ann") && !strcmp(t[0].body, "now?") && !strcmp(t[0].arg, "chat=ann"));   // one per sender, newest
    CHECK(!strcmp(t[1].arg, "requests") && strstr(t[1].body, "Gus"));
    CHECK(!strcmp(t[2].arg, "invites") && strstr(t[2].body, "Kart"));
    CHECK(seen.msg_seq == 13);
    CHECK(soc_news(&seen, &s, t, 4) == 0);                  // the same again: nothing new
    // bodies
    char out[600];
    CHECK(soc_pulse_body(out, sizeof out, -1, 0, 0) > 0 && !strcmp(out, "{}"));
    CHECK(soc_pulse_body(out, sizeof out, 13, "org.test.kart", "Lap \"3\"") > 0 &&
          !strcmp(out, "{\"after\":13,\"playing\":{\"game_id\":\"org.test.kart\",\"detail\":\"Lap \\\"3\\\"\"}}"));
    struct pin_social_outgoing o;
    memset(&o, 0, sizeof o);
    strcpy(o.to, "ann"); strcpy(o.game, "org.test.kart"); o.len = 7; memcpy(o.data, "room=42", 7);
    CHECK(soc_invite_body(out, sizeof out, &o) > 0 && !strcmp(out, "{\"user\":\"ann\",\"game_id\":\"org.test.kart\",\"data\":\"cm9vbT00Mg==\"}"));
    CHECK(soc_text_body(out, sizeof out, "body", "hi \"you\"\n") > 0 && !strcmp(out, "{\"body\":\"hi \\\"you\\\"\\n\"}"));
    // base64 both ways, every length
    for (int n = 0; n <= 256; n++) {
        uint8_t in[256], back[256];
        char e[400];
        for (int i = 0; i < n; i++) in[i] = (uint8_t)(i * 37 + n);
        CHECK(soc_b64_encode(in, (size_t)n, e, sizeof e) >= 0);
        CHECK(soc_b64_decode(e, back, sizeof back) == n && !memcmp(in, back, (size_t)n));
    }
    uint8_t small[2];
    CHECK(soc_b64_decode("!!", small, 2) == -1 && soc_b64_decode("cm9vbT00Mg==", small, 2) == -1);
    CHECK(soc_urlenc(out, sizeof out, "a b/c") && !strcmp(out, "a%20b%2Fc"));
    // messages and search
    const char *msgs = "{\"messages\":[{\"seq\":5,\"from\":\"ann\",\"body\":\"x\"}]}";
    struct soc_msg mm[2];
    CHECK(soc_parse_messages(msgs, strlen(msgs), mm, 2) == 1 && mm[0].seq == 5);
    const char *fnd = "{\"results\":[{\"username\":\"gus\",\"display\":\"Gus\",\"standing\":\"none\"}]}";
    struct soc_person pp[2];
    CHECK(soc_parse_found(fnd, strlen(fnd), pp, 2) == 1 && !strcmp(pp[0].standing, "none"));
    const char *err = "{\"error\":\"you're not friends\",\"code\":\"not_friends\"}";
    CHECK(soc_parse_error(err, strlen(err), out, sizeof out) == 0 && !strcmp(out, "you're not friends"));
    CHECK(soc_parse_pulse("nope", 4, &s) == -1);
    {   // matchmaking token answer
        struct soc_mmtok m;
        const char *j = "{\"token\":\"mm_abcdefghijklmnop\",\"game_id\":\"g\",\"expires_in\":3600,"
                        "\"stun\":[\"stun.l.google.com:19302\",\"a.example\"],\"region\":\"eu\"}";
        CHECK(soc_parse_mmtok(j, strlen(j), &m) == 0 && !strcmp(m.tok, "mm_abcdefghijklmnop") && m.ttl == 3600 && m.nstun == 2);
        struct soc_mmtok m2;
        CHECK(soc_parse_mmtok("{\"token\":\"x\",\"expires_in\":3600}", 34, &m2) < 0);
        char h[96]; uint16_t pt;
        CHECK(soc_split_hostport(m.stun[0], h, sizeof h, &pt) == 0 && !strcmp(h, "stun.l.google.com") && pt == 19302);
        CHECK(soc_split_hostport(m.stun[1], h, sizeof h, &pt) == 0 && pt == 3478);
        CHECK(soc_split_hostport("bad host:1", h, sizeof h, &pt) < 0 && soc_split_hostport("h:0", h, sizeof h, &pt) < 0);
    }
    printf(fails ? "%d FAILED\n" : "soc: all passed\n", fails);
    return fails != 0;
}
