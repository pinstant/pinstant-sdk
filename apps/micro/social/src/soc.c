// soc.c - Social microapp: parsing the store's social replies, building
// requests, deciding toasts. SPDX-License-Identifier: MIT
#include "soc.h"
#include <stdio.h>
#include <string.h>
#include "json.h"                       /* libpinsys's tokenizer */

#define TOKS 8192
static json_tok_t T[TOKS];              /* one parse at a time (each instance is single-threaded) */

static void str(const char *js, int n, int obj, const char *key, char *out, size_t cap)
{
    if (json_get_str(js, T, n, obj, key, out, cap) < 0) out[0] = 0;
}
static int boolean(const char *js, int n, int obj, const char *key)
{
    int v = json_obj_get(js, T, n, obj, key), b = 0;
    return v >= 0 && json_bool(js, &T[v], &b) == 0 && b;
}
static int64_t integer(const char *js, int n, int obj, const char *key, int64_t dflt)
{
    int64_t v = dflt;
    json_get_int(js, T, n, obj, key, &v);
    return v;
}
static int array(const char *js, int n, int obj, const char *key)
{
    int a = json_obj_get(js, T, n, obj, key);
    return a >= 0 && T[a].type == JSON_ARR ? a : -1;
}
static int object(const char *js, int n, int obj, const char *key)
{
    int a = json_obj_get(js, T, n, obj, key);
    return a >= 0 && T[a].type == JSON_OBJ ? a : -1;
}

static void person(const char *js, int n, int o, struct soc_person *p)
{
    str(js, n, o, "username", p->name, sizeof p->name);
    str(js, n, o, "display", p->shown, sizeof p->shown);
    str(js, n, o, "standing", p->standing, sizeof p->standing);
    if (!p->shown[0]) memcpy(p->shown, p->name, sizeof p->name);
}

static void message(const char *js, int n, int o, struct soc_msg *m)
{
    memset(m, 0, sizeof *m);
    m->seq = integer(js, n, o, "seq", 0);
    str(js, n, o, "from", m->from, sizeof m->from);
    str(js, n, o, "to", m->to, sizeof m->to);
    str(js, n, o, "sent", m->sent, sizeof m->sent);
    str(js, n, o, "body", m->body, sizeof m->body);
    m->read = boolean(js, n, o, "read");
}

int soc_parse_pulse(const char *js, size_t len, struct soc_state *s)
{
    int n = json_parse(js, len, T, TOKS);
    if (n <= 0 || T[0].type != JSON_OBJ) return -1;
    int64_t keep = s->cursor;
    memset(s, 0, sizeof *s);
    s->cursor = integer(js, n, 0, "cursor", keep);
    int a = array(js, n, 0, "friends");
    for (int i = 0; a >= 0 && i < T[a].size && s->nf < SOC_FRIENDS; i++) {
        int o = json_arr_get(T, n, a, i);
        if (o < 0 || T[o].type != JSON_OBJ) continue;
        struct soc_friend *f = &s->f[s->nf++];
        struct soc_person p;
        person(js, n, o, &p);
        memcpy(f->name, p.name, sizeof f->name);
        memcpy(f->shown, p.shown, sizeof f->shown);
        f->unread = (int)integer(js, n, o, "unread", 0);
        int pr = object(js, n, o, "presence");
        if (pr >= 0) {
            f->online = boolean(js, n, pr, "online");
            f->idle = boolean(js, n, pr, "idle");
            str(js, n, pr, "detail", f->detail, sizeof f->detail);
            int g = object(js, n, pr, "playing");
            if (g >= 0) {
                str(js, n, g, "id", f->game, sizeof f->game);
                str(js, n, g, "title", f->title, sizeof f->title);
            }
        }
    }
    const char *lists[2] = { "incoming", "outgoing" };
    for (int l = 0; l < 2; l++) {
        a = array(js, n, 0, lists[l]);
        struct soc_person *dst = l ? s->out : s->in;
        int *cnt = l ? &s->nout : &s->nin;
        for (int i = 0; a >= 0 && i < T[a].size && *cnt < SOC_REQS; i++) {
            int o = json_arr_get(T, n, a, i);
            if (o >= 0 && T[o].type == JSON_OBJ) person(js, n, o, &dst[(*cnt)++]);
        }
    }
    a = array(js, n, 0, "invites");
    for (int i = 0; a >= 0 && i < T[a].size && s->ninv < SOC_INVITES; i++) {
        int o = json_arr_get(T, n, a, i);
        if (o < 0 || T[o].type != JSON_OBJ) continue;
        struct soc_invite *v = &s->inv[s->ninv];
        memset(v, 0, sizeof *v);
        str(js, n, o, "id", v->id, sizeof v->id);
        int fr = object(js, n, o, "from"), g = object(js, n, o, "game");
        if (fr >= 0) { str(js, n, fr, "username", v->from, sizeof v->from); str(js, n, fr, "display", v->shown, sizeof v->shown); }
        if (g >= 0) { str(js, n, g, "id", v->game, sizeof v->game); str(js, n, g, "title", v->title, sizeof v->title); }
        char b64[PIN_SOCIAL_DATA * 4 / 3 + 8];
        str(js, n, o, "data", b64, sizeof b64);
        int k = soc_b64_decode(b64, v->data, sizeof v->data);
        if (!v->id[0] || !v->game[0] || k < 0) continue;            // malformed: skip it
        v->len = (uint32_t)k;
        if (!v->shown[0]) memcpy(v->shown, v->from, sizeof v->from);
        s->ninv++;
    }
    a = array(js, n, 0, "messages");
    for (int i = 0; a >= 0 && i < T[a].size && s->nmsg < SOC_MSGS; i++) {
        int o = json_arr_get(T, n, a, i);
        if (o >= 0 && T[o].type == JSON_OBJ) message(js, n, o, &s->msg[s->nmsg++]);
    }
    return 0;
}

int soc_parse_messages(const char *js, size_t len, struct soc_msg *out, int max)
{
    int n = json_parse(js, len, T, TOKS);
    if (n <= 0 || T[0].type != JSON_OBJ) return -1;
    int a = array(js, n, 0, "messages"), k = 0;
    for (int i = 0; a >= 0 && i < T[a].size && k < max; i++) {
        int o = json_arr_get(T, n, a, i);
        if (o >= 0 && T[o].type == JSON_OBJ) message(js, n, o, &out[k++]);
    }
    return k;
}

int soc_parse_found(const char *js, size_t len, struct soc_person *out, int max)
{
    int n = json_parse(js, len, T, TOKS);
    if (n <= 0 || T[0].type != JSON_OBJ) return -1;
    int a = array(js, n, 0, "users"), k = 0;
    if (a < 0) a = array(js, n, 0, "results");
    for (int i = 0; a >= 0 && i < T[a].size && k < max; i++) {
        int o = json_arr_get(T, n, a, i);
        if (o >= 0 && T[o].type == JSON_OBJ) person(js, n, o, &out[k++]);
    }
    return k;
}

int soc_parse_error(const char *js, size_t len, char *msg, size_t cap)
{
    msg[0] = 0;
    int n = json_parse(js, len, T, TOKS);
    if (n <= 0 || T[0].type != JSON_OBJ) return -1;
    if (json_get_str(js, T, n, 0, "error", msg, cap) < 0 && json_get_str(js, T, n, 0, "detail", msg, cap) < 0) return -1;
    return 0;
}

int soc_pulse_body(char *out, size_t cap, int64_t cursor, const char *game, const char *detail)
{
    char g[160], d[160];
    size_t k = (size_t)snprintf(out, cap, "{");
    if (cursor >= 0 && k < cap) k += (size_t)snprintf(out + k, cap - k, "\"after\":%lld", (long long)cursor);
    if (game && *game && k < cap) {
        json_escape(g, sizeof g, game);
        json_escape(d, sizeof d, detail ? detail : "");
        k += (size_t)snprintf(out + k, cap - k, "%s\"playing\":{\"game_id\":%s,\"detail\":%s}", cursor >= 0 ? "," : "", g, d);
    }
    if (k < cap) k += (size_t)snprintf(out + k, cap - k, "}");
    return k < cap ? (int)k : -1;
}

int soc_invite_body(char *out, size_t cap, const struct pin_social_outgoing *o)
{
    char to[80], g[160], b64[PIN_SOCIAL_DATA * 4 / 3 + 8];
    if (o->len > PIN_SOCIAL_DATA) return -1;
    json_escape(to, sizeof to, o->to);
    json_escape(g, sizeof g, o->game);
    soc_b64_encode(o->data, o->len, b64, sizeof b64);
    int k = snprintf(out, cap, "{\"user\":%s,\"game_id\":%s,\"data\":\"%s\"}", to, g, b64);
    return k > 0 && (size_t)k < cap ? k : -1;
}

int soc_text_body(char *out, size_t cap, const char *key, const char *value)
{
    char k2[64], v[SOC_BODY * 6 + 8];
    json_escape(k2, sizeof k2, key);
    json_escape(v, sizeof v, value);
    int k = snprintf(out, cap, "{%s:%s}", k2, v);
    return k > 0 && (size_t)k < cap ? k : -1;
}

int soc_to_abi(const struct soc_state *s, struct pin_social_friend *out, int max)
{
    int k = 0;
    for (int i = 0; i < s->nf && k < max; i++) {
        const struct soc_friend *f = &s->f[i];
        struct pin_social_friend *o = &out[k++];
        memset(o, 0, sizeof *o);
        snprintf(o->name, sizeof o->name, "%s", f->name);
        snprintf(o->shown, sizeof o->shown, "%s", f->shown);
        o->state = !f->online ? PIN_SOCIAL_OFFLINE : f->game[0] ? PIN_SOCIAL_PLAYING : f->idle ? PIN_SOCIAL_AWAY : PIN_SOCIAL_ONLINE;
        snprintf(o->game, sizeof o->game, "%s", f->game);
        snprintf(o->game_title, sizeof o->game_title, "%s", f->title);
        snprintf(o->detail, sizeof o->detail, "%s", f->detail);
    }
    return k;
}

int soc_badge(const struct soc_state *s)
{
    int n = s->nin + s->ninv;
    for (int i = 0; i < s->nf; i++) n += s->f[i].unread;
    return n;
}

static int seen_has(char (*list)[32], int n, const char *id)
{
    for (int i = 0; i < n; i++) if (!strcmp(list[i], id)) return 1;
    return 0;
}

static const char *shown_of(const struct soc_state *s, const char *name)
{
    for (int i = 0; i < s->nf; i++) if (!strcmp(s->f[i].name, name)) return s->f[i].shown;
    return name;
}

int soc_news(struct soc_seen *seen, const struct soc_state *s, struct soc_toast *out, int max)
{
    int k = 0, prime = !seen->primed;
    // messages: one toast per sender (the newest), others counted in the badge
    for (int i = 0; i < s->nmsg; i++) {
        const struct soc_msg *m = &s->msg[i];
        if (m->seq <= seen->msg_seq) continue;
        int incoming = 0;
        for (int j = 0; j < s->nf; j++) if (!strcmp(s->f[j].name, m->from)) incoming = 1;
        if (!incoming || prime || k >= max) continue;
        int dup = 0;
        for (int j = 0; j < k; j++) if (!strncmp(out[j].arg, "chat=", 5) && !strcmp(out[j].arg + 5, m->from)) {
            snprintf(out[j].body, sizeof out[j].body, "%s", m->body);    // the newer one
            dup = 1;
        }
        if (dup) continue;
        snprintf(out[k].title, sizeof out[k].title, "%s", shown_of(s, m->from));
        snprintf(out[k].body, sizeof out[k].body, "%s", m->body);
        snprintf(out[k].arg, sizeof out[k].arg, "chat=%s", m->from);
        k++;
    }
    for (int i = 0; i < s->nmsg; i++) if (s->msg[i].seq > seen->msg_seq) seen->msg_seq = s->msg[i].seq;
    if (s->cursor > seen->msg_seq && prime) seen->msg_seq = s->cursor;
    // friend requests
    for (int i = 0; i < s->nin; i++) {
        if (seen_has(seen->req, seen->nreq, s->in[i].name)) continue;
        if (!prime && k < max) {
            snprintf(out[k].title, sizeof out[k].title, "Friend request");
            snprintf(out[k].body, sizeof out[k].body, "%s wants to be friends", s->in[i].shown);
            snprintf(out[k].arg, sizeof out[k].arg, "requests");
            k++;
        }
    }
    seen->nreq = 0;
    for (int i = 0; i < s->nin && i < SOC_REQS; i++) snprintf(seen->req[seen->nreq++], 32, "%s", s->in[i].name);
    // game invites
    for (int i = 0; i < s->ninv; i++) {
        if (seen_has(seen->inv, seen->ninv, s->inv[i].id)) continue;
        if (k < max) {                       // invites toast even on the first pulse: they expire in minutes
            snprintf(out[k].title, sizeof out[k].title, "%s", s->inv[i].shown);
            snprintf(out[k].body, sizeof out[k].body, "invites you to play %s", s->inv[i].title[0] ? s->inv[i].title : s->inv[i].game);
            snprintf(out[k].arg, sizeof out[k].arg, "invites");
            k++;
        }
    }
    seen->ninv = 0;
    for (int i = 0; i < s->ninv && i < SOC_INVITES; i++) snprintf(seen->inv[seen->ninv++], 32, "%s", s->inv[i].id);
    seen->primed = 1;
    return k;
}

const char *soc_presence_text(const struct soc_friend *f, char *buf, size_t cap)
{
    if (!f->online) snprintf(buf, cap, "Offline");
    else if (f->game[0] && f->detail[0]) snprintf(buf, cap, "Playing %s - %s", f->title[0] ? f->title : f->game, f->detail);
    else if (f->game[0]) snprintf(buf, cap, "Playing %s", f->title[0] ? f->title : f->game);
    else if (f->idle) snprintf(buf, cap, "Away");
    else snprintf(buf, cap, "Online");
    return buf;
}

static const char B64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
int soc_b64_encode(const uint8_t *in, size_t n, char *out, size_t cap)
{
    size_t need = (n + 2) / 3 * 4 + 1, k = 0;
    if (cap < need) { if (cap) out[0] = 0; return -1; }
    for (size_t i = 0; i < n; i += 3) {
        uint32_t v = (uint32_t)in[i] << 16 | (i + 1 < n ? (uint32_t)in[i + 1] << 8 : 0) | (i + 2 < n ? in[i + 2] : 0);
        out[k++] = B64[v >> 18 & 63];
        out[k++] = B64[v >> 12 & 63];
        out[k++] = i + 1 < n ? B64[v >> 6 & 63] : '=';
        out[k++] = i + 2 < n ? B64[v & 63] : '=';
    }
    out[k] = 0;
    return (int)k;
}
int soc_b64_decode(const char *in, uint8_t *out, size_t cap)
{
    size_t k = 0;
    uint32_t v = 0;
    int bits = 0, pad = 0;
    for (const char *p = in; *p; p++) {
        int d;
        if (*p == '=') { pad++; continue; }
        if (pad) return -1;
        const char *q = strchr(B64, *p);
        if (!q) return -1;
        d = (int)(q - B64);
        v = v << 6 | (uint32_t)d;
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            if (k >= cap) return -1;
            out[k++] = (uint8_t)(v >> bits);
        }
    }
    return pad > 2 ? -1 : (int)k;
}

size_t soc_urlenc(char *out, size_t cap, const char *s)
{
    static const char hex[] = "0123456789ABCDEF";
    size_t k = 0;
    for (; *s && k + 4 < cap; s++) {
        unsigned char c = (unsigned char)*s;
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~')
            out[k++] = (char)c;
        else { out[k++] = '%'; out[k++] = hex[c >> 4]; out[k++] = hex[c & 15]; }
    }
    if (cap) out[k] = 0;
    return k;
}

int soc_parse_mmtok(const char *js, size_t len, struct soc_mmtok *o)
{
    memset(o, 0, sizeof o[0]);
    int n = json_parse(js, len, T, TOKS);
    if (n <= 0 || T[0].type != JSON_OBJ) return -1;
    str(js, n, 0, "token", o->tok, sizeof o->tok);
    int64_t ttl = integer(js, n, 0, "expires_in", 0);
    if (strncmp(o->tok, "mm_", 3) || ttl < 60) return -1;
    o->ttl = (uint32_t)(ttl > 86400 ? 86400 : ttl);
    int a = array(js, n, 0, "stun");
    for (int i = 0; a >= 0 && i < T[a].size && o->nstun < 4; i++) {
        int e = json_arr_get(T, n, a, i);
        if (e >= 0 && json_str(js, &T[e], o->stun[o->nstun], sizeof o->stun[0]) >= 0 && o->stun[o->nstun][0]) o->nstun++;
    }
    return 0;
}

int soc_split_hostport(const char *s, char *host, size_t cap, uint16_t *port)
{
    const char *c = strrchr(s, ':');
    unsigned p = 3478;                                  /* STUN's default */
    size_t hn = c ? (size_t)(c - s) : strlen(s);
    if (c && (sscanf(c + 1, "%u", &p) != 1 || !p || p > 65535)) return -1;
    if (!hn || hn >= cap) return -1;
    for (size_t i = 0; i < hn; i++) {
        char ch = s[i];
        if (!((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == '.' || ch == '-')) return -1;
    }
    memcpy(host, s, hn); host[hn] = 0;
    *port = (uint16_t)p;
    return 0;
}
