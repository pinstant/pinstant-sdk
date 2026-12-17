// gd.c - see gd.h. SPDX-License-Identifier: MIT
#include "gd.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "json.h"

// ------------------------------------------------------------------ buffer
void gd_buf_free(struct gd_buf *b) { free(b->p); memset(b, 0, sizeof *b); }

void gd_add(struct gd_buf *b, const char *s, size_t n)
{
    if (b->full) return;
    if (b->n + n + 1 > GD_TEXT_MAX) { b->full = 1; return; }
    if (b->n + n + 1 > b->cap) {
        size_t c = b->cap ? b->cap : 16384;
        while (c < b->n + n + 1) c *= 2;
        if (c > GD_TEXT_MAX) c = GD_TEXT_MAX;
        char *p = realloc(b->p, c);
        if (!p) { b->full = 1; return; }
        b->p = p; b->cap = c;
    }
    memcpy(b->p + b->n, s, n);
    b->n += n;
    b->p[b->n] = 0;
}
void gd_adds(struct gd_buf *b, const char *s) { gd_add(b, s, strlen(s)); }

// ------------------------------------------------------------------ text
static const struct { uint32_t cp; const char *a; } MAP[] = {
    { 0xA0, " " }, { 0xA9, "(c)" }, { 0xAE, "(R)" }, { 0xB0, " deg" }, { 0xB7, "-" }, { 0xD7, "x" }, { 0xF7, "/" },
    { 0x2010, "-" }, { 0x2011, "-" }, { 0x2012, "-" }, { 0x2013, "-" }, { 0x2014, " - " }, { 0x2015, "-" },
    { 0x2018, "'" }, { 0x2019, "'" }, { 0x201A, "'" }, { 0x201C, "\"" }, { 0x201D, "\"" }, { 0x201E, "\"" },
    { 0x2022, "*" }, { 0x2026, "..." }, { 0x2032, "'" }, { 0x2033, "\"" }, { 0x2122, "(TM)" },
    { 0x2190, "<-" }, { 0x2192, "->" }, { 0x2191, "^" }, { 0x2193, "v" }, { 0x2605, "*" }, { 0x2606, "*" },
};
static const char LATIN[] =   /* U+00C0..U+00FF without accents */
    "AAAAAAACEEEEIIIIDNOOOOOxOUUUUYTs" "aaaaaaaceeeeiiiidnooooo/ouuuuyty";

size_t gd_ascii(char *out, size_t cap, const char *in, size_t n)
{
    size_t o = 0;
    if (!cap) return 0;
    for (size_t i = 0; i < n && o + 1 < cap;) {
        unsigned char c = (unsigned char)in[i];
        if (c < 0x80) { out[o++] = c == '\t' ? ' ' : (c < 32 && c != '\n') ? ' ' : (char)c; i++; continue; }
        uint32_t cp = 0; int len = c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : c >= 0xC0 ? 2 : 1;
        if (len == 1 || i + (size_t)len > n) { out[o++] = '?'; i++; continue; }
        cp = c & (0xFF >> (len + 1));
        for (int k = 1; k < len; k++) cp = cp << 6 | ((unsigned char)in[i + k] & 0x3F);
        i += (size_t)len;
        const char *a = 0;
        char one[2] = { 0, 0 };
        for (size_t k = 0; k < sizeof MAP / sizeof MAP[0]; k++) if (MAP[k].cp == cp) a = MAP[k].a;
        if (!a && cp >= 0xC0 && cp <= 0xFF) { one[0] = LATIN[cp - 0xC0]; a = one; }
        if (!a && cp == 0xFEFF) continue;                       // byte-order mark
        if (!a) a = "?";
        for (; *a && o + 1 < cap; a++) out[o++] = *a;
    }
    out[o] = 0;
    return o;
}

void gd_norm(char *out, size_t cap, const char *s)
{
    size_t o = 0;
    for (; s && *s && o + 1 < cap; s++) {
        char c = *s;
        if (c >= 'A' && c <= 'Z') c = (char)(c + 32);
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) out[o++] = c;
    }
    out[o] = 0;
}

int gd_match(const char *name, const char *id, const char *title)
{
    char base[256], n[256], k[128];
    snprintf(base, sizeof base, "%s", name);
    char *dot = strrchr(base, '.');
    if (dot && gd_kind(base)) *dot = 0;                 // a file: its extension
    gd_norm(n, sizeof n, base);
    if (!n[0]) return 0;
    if (id && id[0]) {
        gd_norm(k, sizeof k, id);
        if (!strcmp(n, k)) return 1;
        const char *last = strrchr(id, '.');
        gd_norm(k, sizeof k, last ? last + 1 : id);
        if (k[0] && !strcmp(n, k)) return 1;
    }
    if (title && title[0]) {
        gd_norm(k, sizeof k, title);
        if (k[0] && (!strcmp(n, k) || (strlen(n) >= 4 && strstr(k, n)) || (strlen(k) >= 4 && strstr(n, k)))) return 1;
    }
    return 0;
}

// One output line: ASCII, trimmed; blank lines collapse to one and never
// follow a heading or start the text.
static void line(struct gd_buf *b, const char *s, size_t n)
{
    while (n && (s[n - 1] == ' ' || s[n - 1] == '\r' || s[n - 1] == '\t')) n--;
    while (n && (*s == ' ' || *s == '\t')) { s++; n--; }
    if (!n) {
        if (!b->n || (b->n >= 2 && b->p[b->n - 2] == '\n' && b->p[b->n - 1] == '\n')) return;
        // after a heading line: no gap
        size_t a = b->n - 1;
        while (a && b->p[a - 1] != '\n') a--;
        if (b->p[a] == '#') return;
        gd_add(b, "\n", 1);
        return;
    }
    char tmp[2048];
    size_t k = gd_ascii(tmp, sizeof tmp, s, n < 1500 ? n : 1500);
    gd_add(b, tmp, k);
    gd_add(b, "\n", 1);
}

static void heading(struct gd_buf *b, int level, const char *s, size_t n)
{
    while (n && (*s == ' ' || *s == '=' || *s == '#')) { s++; n--; }
    while (n && (s[n - 1] == ' ' || s[n - 1] == '=' || s[n - 1] == '#' || s[n - 1] == '\r')) n--;
    if (!n) return;
    if (b->n && !(b->n >= 2 && b->p[b->n - 2] == '\n' && b->p[b->n - 1] == '\n')) {   // a gap before, not after a heading
        size_t a = b->n - 1;
        while (a && b->p[a - 1] != '\n') a--;
        if (b->p[a] != '#') gd_add(b, "\n", 1);
    }
    char t[600];
    size_t k = (size_t)snprintf(t, sizeof t, "%s", level <= 1 ? "# " : "## ");
    k += gd_ascii(t + k, sizeof t - k, s, n < 400 ? n : 400);
    t[k++] = '\n';
    gd_add(b, t, k);
}

void gd_from_extract(struct gd_buf *b, const char *page, const char *t, size_t n)
{
    if (page) heading(b, 1, page, strlen(page));
    for (size_t i = 0; i < n;) {
        size_t e = i;
        while (e < n && t[e] != '\n') e++;
        const char *s = t + i; size_t l = e - i;
        int eq = 0;
        while (eq < (int)l && s[eq] == '=') eq++;
        if (eq >= 2 && l > (size_t)eq * 2 && s[l - 1] == '=') heading(b, page ? 2 : eq - 1, s, l);
        else line(b, s, l);
        i = e + 1;
    }
}

static int starts(const char *s, size_t n, const char *w)
{
    size_t k = strlen(w);
    if (n < k) return 0;
    for (size_t i = 0; i < k; i++) {
        char c = s[i];
        if (c >= 'A' && c <= 'Z') c = (char)(c + 32);
        if (c != w[i]) return 0;
    }
    return n == k || !((s[k] | 32) >= 'a' && (s[k] | 32) <= 'z') ;
}

void gd_from_html(struct gd_buf *b, const char *h, size_t n)
{
    struct gd_buf cur = { 0 };                       // the text line being built
    int head = 0, space = 0;
    #define FLUSH() do { if (head) heading(b, head, cur.p ? cur.p : "", cur.n); else line(b, cur.p ? cur.p : "", cur.n); \
                         cur.n = 0; if (cur.p) cur.p[0] = 0; head = 0; space = 0; } while (0)
    for (size_t i = 0; i < n;) {
        char c = h[i];
        if (c == '<') {
            size_t e = i + 1;
            while (e < n && h[e] != '>') e++;
            const char *tag = h + i + 1; size_t tl = e - i - 1;
            int close = tl && tag[0] == '/';
            if (close) { tag++; tl--; }
            if (!close && (starts(tag, tl, "script") || starts(tag, tl, "style"))) {   // skip to the end tag
                const char *end = starts(tag, tl, "script") ? "</script" : "</style";
                size_t j = e;
                while (j < n && !(h[j] == '<' && j + strlen(end) <= n && starts(h + j + 1, n - j - 1, end + 1))) j++;
                while (j < n && h[j] != '>') j++;
                i = j + 1;
                continue;
            }
            if (tl >= 2 && (tag[0] | 32) == 'h' && tag[1] >= '1' && tag[1] <= '6' && (tl == 2 || tag[2] == ' ' || tag[2] == '>')) {
                FLUSH();
                if (!close) head = tag[1] <= '2' ? 1 : 2;
            } else if (starts(tag, tl, "p") || starts(tag, tl, "br") || starts(tag, tl, "div") || starts(tag, tl, "tr") ||
                       starts(tag, tl, "ul") || starts(tag, tl, "ol") || starts(tag, tl, "table") || starts(tag, tl, "pre")) {
                FLUSH();
                if (starts(tag, tl, "p") && !close) line(b, "", 0);
            } else if (starts(tag, tl, "li") && !close) {
                FLUSH();
                gd_add(&cur, "- ", 2);
            } else if ((starts(tag, tl, "td") || starts(tag, tl, "th")) && !close && cur.n) {
                gd_add(&cur, " | ", 3);
            }
            i = e + 1;
            continue;
        }
        if (c == '&') {
            static const struct { const char *e, *t; } ENT[] = { { "&amp;", "&" }, { "&lt;", "<" }, { "&gt;", ">" },
                { "&quot;", "\"" }, { "&#39;", "'" }, { "&apos;", "'" }, { "&nbsp;", " " }, { "&ndash;", "-" },
                { "&mdash;", " - " }, { "&hellip;", "..." }, { "&rsquo;", "'" }, { "&lsquo;", "'" }, { "&ldquo;", "\"" }, { "&rdquo;", "\"" } };
            size_t k;
            for (k = 0; k < sizeof ENT / sizeof ENT[0]; k++) {
                size_t l = strlen(ENT[k].e);
                if (i + l <= n && !memcmp(h + i, ENT[k].e, l)) { gd_adds(&cur, ENT[k].t); i += l; break; }
            }
            if (k < sizeof ENT / sizeof ENT[0]) { space = 0; continue; }
            if (i + 2 < n && h[i + 1] == '#') {
                size_t j = i + 2; long v = 0; int hex = j < n && (h[j] | 32) == 'x';
                if (hex) j++;
                while (j < n && j < i + 10 && h[j] != ';') {
                    char d = h[j];
                    v = v * (hex ? 16 : 10) + (d >= '0' && d <= '9' ? d - '0' : hex ? ((d | 32) - 'a' + 10) : 0);
                    j++;
                }
                if (j < n && h[j] == ';') {
                    char u[5]; int ul = 0;
                    if (v < 0x80) u[ul++] = (char)v;
                    else if (v < 0x800) { u[ul++] = (char)(0xC0 | v >> 6); u[ul++] = (char)(0x80 | (v & 63)); }
                    else { u[ul++] = (char)(0xE0 | (v >> 12 & 15)); u[ul++] = (char)(0x80 | (v >> 6 & 63)); u[ul++] = (char)(0x80 | (v & 63)); }
                    gd_add(&cur, u, (size_t)ul);
                    i = j + 1;
                    continue;
                }
            }
        }
        if (c == ' ' || c == '\n' || c == '\r' || c == '\t') {
            if (cur.n && !space) gd_add(&cur, " ", 1);
            space = 1; i++;
            continue;
        }
        gd_add(&cur, &h[i], 1);
        space = 0; i++;
    }
    FLUSH();
    #undef FLUSH
    gd_buf_free(&cur);
}

void gd_from_md(struct gd_buf *b, const char *t, size_t n)
{
    char tmp[2048];
    for (size_t i = 0; i < n;) {
        size_t e = i;
        while (e < n && t[e] != '\n') e++;
        const char *s = t + i; size_t l = e - i;
        int h = 0;
        while (h < (int)l && s[h] == '#') h++;
        // inline: **x** __x__ `x` -> x; [t](u) -> t; ![a](u) -> nothing
        size_t o = 0;
        for (size_t k = (size_t)(h && h < (int)l && s[h] == ' ' ? h : 0); k < l && o + 1 < sizeof tmp; k++) {
            if ((s[k] == '*' || s[k] == '_') && k + 1 < l && s[k + 1] == s[k]) { k++; continue; }
            if (s[k] == '`') continue;
            if (s[k] == '!' && k + 1 < l && s[k + 1] == '[') {
                size_t j = k; while (j < l && s[j] != ')') j++;
                k = j; continue;
            }
            if (s[k] == '[') {
                size_t j = k + 1; while (j < l && s[j] != ']') j++;
                if (j + 1 < l && s[j + 1] == '(') {
                    for (size_t q = k + 1; q < j && o + 1 < sizeof tmp; q++) tmp[o++] = s[q];
                    while (j < l && s[j] != ')') j++;
                    k = j; continue;
                }
            }
            tmp[o++] = s[k];
        }
        if (h && h < (int)l && s[h] == ' ') heading(b, h == 1 ? 1 : 2, tmp, o);
        else line(b, tmp, o);
        i = e + 1;
    }
}

void gd_from_txt(struct gd_buf *b, const char *t, size_t n)
{
    for (size_t i = 0; i < n;) {
        size_t e = i;
        while (e < n && t[e] != '\n') e++;
        const char *s = t + i; size_t l = e - i;
        // the next line all '=' or '-' (3+): this one is a heading
        size_t j = e + 1, je = j;
        while (je < n && t[je] != '\n') je++;
        size_t ul = je > j ? je - j : 0;
        while (ul && (t[j + ul - 1] == '\r' || t[j + ul - 1] == ' ')) ul--;
        int under = 0;
        if (j < n && ul >= 3) {
            char u = t[j];
            under = u == '=' || u == '-';
            for (size_t k = 0; k < ul && under; k++) if (t[j + k] != u) under = 0;
            if (under) under = u == '=' ? 1 : 2;
        }
        size_t tl = l; while (tl && (s[tl - 1] == ' ' || s[tl - 1] == '\r')) tl--;
        if (under && tl) { heading(b, under, s, tl); i = je + 1; continue; }
        if (l >= 2 && s[0] == '#' && (s[1] == ' ' || (s[1] == '#' && l >= 3 && s[2] == ' '))) heading(b, s[1] == ' ' ? 1 : 2, s, l);
        else line(b, s, l);
        i = e + 1;
    }
}

int gd_kind(const char *name)
{
    const char *d = strrchr(name, '.');
    if (!d) return 0;
    char e[8]; size_t k = 0;
    for (d++; *d && k + 1 < sizeof e; d++) e[k++] = (char)(*d >= 'A' && *d <= 'Z' ? *d + 32 : *d);
    e[k] = 0;
    if (!strcmp(e, "txt")) return 1;
    if (!strcmp(e, "md") || !strcmp(e, "markdown")) return 2;
    if (!strcmp(e, "htm") || !strcmp(e, "html")) return 3;
    return 0;
}

void gd_convert(struct gd_buf *b, int kind, const char *t, size_t n)
{
    if (kind == 2) gd_from_md(b, t, n);
    else if (kind == 3) gd_from_html(b, t, n);
    else gd_from_txt(b, t, n);
    while (b->n >= 2 && b->p[b->n - 1] == '\n' && b->p[b->n - 2] == '\n') b->p[--b->n] = 0;   // no blank line at the end
}

// ------------------------------------------------------------------ cache header
size_t gd_meta_parse(const char *t, size_t n, struct gd_meta *m)
{
    memset(m, 0, sizeof *m);
    size_t i = 0;
    while (i + 3 < n && t[i] == '%' && t[i + 1] == '%' && t[i + 2] == ' ') {
        size_t e = i; while (e < n && t[e] != '\n') e++;
        const char *s = t + i + 3; size_t l = e - i - 3;
        const char *c = memchr(s, ':', l);
        if (c) {
            size_t kl = (size_t)(c - s), vl = l - kl - 1;
            const char *v = c + 1; while (vl && *v == ' ') { v++; vl--; }
            while (vl && (v[vl - 1] == '\r' || v[vl - 1] == ' ')) vl--;
            char *dst = 0; size_t cap = 0;
            if (kl == 5 && !memcmp(s, "title", 5)) { dst = m->title; cap = sizeof m->title; }
            else if (kl == 6 && !memcmp(s, "source", 6)) { dst = m->source; cap = sizeof m->source; }
            else if (kl == 7 && !memcmp(s, "licence", 7)) { dst = m->licence; cap = sizeof m->licence; }
            else if (kl == 7 && !memcmp(s, "authors", 7)) { dst = m->authors; cap = sizeof m->authors; }
            if (dst) snprintf(dst, cap, "%.*s", (int)vl, v);
        }
        i = e < n ? e + 1 : n;
    }
    return i;
}

void gd_meta_write(struct gd_buf *b, const struct gd_meta *m)
{
    char t[600];
    snprintf(t, sizeof t, "%%%% title: %s\n%%%% source: %s\n%%%% licence: %s\n%%%% authors: %s\n",
             m->title, m->source, m->licence, m->authors);
    gd_adds(b, t);
}

void gd_credit(char *out, size_t cap, const struct gd_meta *m)
{
    const char *src = m->source;
    if (!strncmp(src, "https://", 8)) src += 8;
    if (!m->source[0]) { snprintf(out, cap, "%s", m->licence[0] ? m->licence : ""); return; }
    snprintf(out, cap, "%s - %s", m->licence[0] ? m->licence : "see source", src);
}

// ------------------------------------------------------------------ StrategyWiki
void gd_urlenc(char *out, size_t cap, const char *s)
{
    static const char hex[] = "0123456789ABCDEF";
    size_t o = 0;
    for (; *s && o + 4 < cap; s++) {
        unsigned char c = (unsigned char)*s;
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~')
            out[o++] = (char)c;
        else { out[o++] = '%'; out[o++] = hex[c >> 4]; out[o++] = hex[c & 15]; }
    }
    out[o] = 0;
}

void gd_wiki_url(char *out, size_t cap, const char *title)
{
    char t[GD_TITLE * 3], e[GD_TITLE * 3];
    snprintf(t, sizeof t, "%s", title);
    for (char *p = t; *p; p++) if (*p == ' ') *p = '_';
    size_t o = 0;                                    // keep '/', ':' and '_' readable
    for (const char *p = t; *p && o + 4 < sizeof e; p++) {
        if (*p == '/' || *p == ':' || *p == '_') { e[o++] = *p; continue; }
        char one[2] = { *p, 0 }, enc[8];
        gd_urlenc(enc, sizeof enc, one);
        for (char *q = enc; *q && o + 1 < sizeof e; q++) e[o++] = *q;
    }
    e[o] = 0;
    snprintf(out, cap, GD_SW_WIKI "%s", e);
}

#define Q "?action=query&format=json&formatversion=2"
void gd_url_search(char *out, size_t cap, const char *q)
{
    char e[300]; gd_urlenc(e, sizeof e, q);
    snprintf(out, cap, GD_SW_API Q "&redirects=1&generator=search&gsrnamespace=0&gsrlimit=20&gsrsearch=%s", e);
}
void gd_url_subpages(char *out, size_t cap, const char *root)
{
    char p[GD_TITLE + 2], e[300]; snprintf(p, sizeof p, "%s/", root); gd_urlenc(e, sizeof e, p);
    snprintf(out, cap, GD_SW_API Q "&list=allpages&apnamespace=0&apfilterredir=nonredirects&aplimit=200&apprefix=%s", e);
}
void gd_url_wikitext(char *out, size_t cap, const char *title)
{
    char e[300]; gd_urlenc(e, sizeof e, title);
    snprintf(out, cap, GD_SW_API Q "&prop=revisions&rvprop=content&rvslots=main&titles=%s", e);
}
void gd_url_extract(char *out, size_t cap, const char *title)
{
    char e[300]; gd_urlenc(e, sizeof e, title);
    snprintf(out, cap, GD_SW_API Q "&redirects=1&prop=extracts&explaintext=1&exsectionformat=wiki&titles=%s", e);
}

static json_tok_t *toks(const char *js, size_t n, int *count)
{
    int cap = 512;
    for (;;) {
        json_tok_t *t = malloc(sizeof *t * (size_t)cap);
        if (!t) return 0;
        int k = json_parse(js, n, t, cap);
        if (k >= 0) { *count = k; return t; }
        free(t);
        if (k != JSON_ERR_NOMEM || cap >= 65536) return 0;
        cap *= 4;
    }
}

static int add_unique(char out[][GD_TITLE], int k, int max, const char *t)
{
    if (k >= max || !t[0]) return k;
    for (int i = 0; i < k; i++) if (!strcmp(out[i], t)) return k;
    snprintf(out[k], GD_TITLE, "%s", t);
    return k + 1;
}

int gd_parse_search(const char *js, size_t n, char out[][GD_TITLE], int max)
{
    int c, k = 0;
    json_tok_t *t = toks(js, n, &c);
    if (!t) return -1;
    int q = json_obj_get(js, t, c, 0, "query"), pages = q < 0 ? -1 : json_obj_get(js, t, c, q, "pages");
    if (pages >= 0 && t[pages].type == JSON_ARR) {
        int np = t[pages].size;
        // by search rank ("index"), then roots: "X/Y" counts as X
        for (int rank = 1; rank <= 64 && k < max; rank++)
            for (int i = 0; i < np; i++) {
                int pg = json_arr_get(t, c, pages, i);
                int64_t ix = 0;
                if (json_get_int(js, t, c, pg, "index", &ix) || ix != rank) continue;
                // gsrnamespace=0 limits the search, but redirects=1 can follow an
                // article into Category:/File:/Template: pages: keep articles only
                int64_t ns = 0;
                if (!json_get_int(js, t, c, pg, "ns", &ns) && ns != 0) continue;
                char title[GD_TITLE * 2];
                if (json_get_str(js, t, c, pg, "title", title, sizeof title) < 0) continue;
                char *slash = strchr(title, '/');
                if (slash) *slash = 0;
                k = add_unique(out, k, max, title);
            }
    }
    free(t);
    return k;
}

int gd_parse_subpages(const char *js, size_t n, char out[][GD_TITLE], int max)
{
    int c, k = 0;
    json_tok_t *t = toks(js, n, &c);
    if (!t) return -1;
    int q = json_obj_get(js, t, c, 0, "query"), ap = q < 0 ? -1 : json_obj_get(js, t, c, q, "allpages");
    for (int i = 0; ap >= 0 && i < t[ap].size; i++) {
        char title[GD_TITLE];
        if (json_get_str(js, t, c, json_arr_get(t, c, ap, i), "title", title, sizeof title) >= 0) k = add_unique(out, k, max, title);
    }
    free(t);
    return k;
}

static int first_page(const char *js, const json_tok_t *t, int c)
{
    int q = json_obj_get(js, t, c, 0, "query"), pages = q < 0 ? -1 : json_obj_get(js, t, c, q, "pages");
    return pages >= 0 && t[pages].type == JSON_ARR && t[pages].size ? json_arr_get(t, c, pages, 0) : -1;
}

static char *dup_str(const char *js, const json_tok_t *tok)
{
    if (tok->type != JSON_STR) return 0;
    size_t cap = (size_t)(tok->end - tok->start) * 3 + 1;   // \uXXXX may grow to 3 bytes... never more than 3x
    char *s = malloc(cap);
    if (s) json_str(js, tok, s, cap);
    return s;
}

char *gd_parse_wikitext(const char *js, size_t n)
{
    int c;
    json_tok_t *t = toks(js, n, &c);
    if (!t) return 0;
    char *r = 0;
    int pg = first_page(js, t, c);
    int rv = pg < 0 ? -1 : json_obj_get(js, t, c, pg, "revisions");
    int r0 = rv < 0 || !t[rv].size ? -1 : json_arr_get(t, c, rv, 0);
    int sl = r0 < 0 ? -1 : json_obj_get(js, t, c, r0, "slots");
    int mn = sl < 0 ? -1 : json_obj_get(js, t, c, sl, "main");
    int ct = mn < 0 ? -1 : json_obj_get(js, t, c, mn, "content");
    if (ct >= 0) r = dup_str(js, &t[ct]);
    free(t);
    return r;
}

char *gd_parse_extract(const char *js, size_t n, char *title, size_t tcap)
{
    int c;
    json_tok_t *t = toks(js, n, &c);
    if (!t) return 0;
    char *r = 0;
    int pg = first_page(js, t, c);
    if (pg >= 0) {
        if (title) json_get_str(js, t, c, pg, "title", title, tcap);
        int ex = json_obj_get(js, t, c, pg, "extract");
        if (ex >= 0) r = dup_str(js, &t[ex]);
    }
    free(t);
    return r;
}

int gd_wiki_links(const char *wt, const char *root, char out[][GD_TITLE], int max)
{
    int k = 0;
    size_t rl = strlen(root);
    for (const char *p = wt; p && (p = strstr(p, "[[")) && k < max; p += 2) {
        const char *e = p + 2;
        while (*e && *e != ']' && *e != '|' && *e != '#' && e - p < 200) e++;
        char t[GD_TITLE * 2];
        size_t l = (size_t)(e - p - 2);
        if (!l || l >= sizeof t) continue;
        memcpy(t, p + 2, l); t[l] = 0;
        for (char *q = t; *q; q++) if (*q == '_') *q = ' ';
        while (l && t[l - 1] == ' ') t[--l] = 0;
        if (l && t[l - 1] == '/') t[--l] = 0;            // [[/World 1/]]
        char full[GD_TITLE * 3];
        if (t[0] == '/') snprintf(full, sizeof full, "%s%s", root, t);
        else snprintf(full, sizeof full, "%s", t);
        if (strncmp(full, root, rl) || full[rl] != '/' || !full[rl + 1]) continue;
        if (strlen(full) >= GD_TITLE) continue;
        k = add_unique(out, k, max, full);
    }
    return k;
}

int gd_order(const char *root, char sub[][GD_TITLE], int nsub, char toc[][GD_TITLE], int ntoc,
             char order[][GD_TITLE], int max)
{
    char skip[GD_TITLE];
    snprintf(skip, sizeof skip, "%s/Table of Contents", root);
    int k = add_unique(order, 0, max, root);
    for (int i = 0; i < ntoc; i++) {
        int known = 0;
        for (int j = 0; j < nsub; j++) if (!strcmp(sub[j], toc[i])) known = 1;
        if (known && strcmp(toc[i], skip)) k = add_unique(order, k, max, toc[i]);
    }
    for (int j = 0; j < nsub; j++) if (strcmp(sub[j], skip)) k = add_unique(order, k, max, sub[j]);
    return k;
}

void gd_file_name(char *out, size_t cap, const char *title)
{
    size_t o = 0;
    for (const char *p = title; *p && o + 1 < cap && o < 80; p++) {
        char c = *p;
        int ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == ' ' || c == '-' ||
                 c == '_' || c == '(' || c == ')' || c == '.';
        out[o++] = ok ? c : '_';
    }
    while (o && (out[o - 1] == '.' || out[o - 1] == ' ')) o--;   // FAT: no trailing dot or space
    out[o] = 0;
    if (!o) snprintf(out, cap, "guide");
}

// ------------------------------------------------------------------ positions
long gd_pos_get(const char *db, const char *key)
{
    size_t kl = strlen(key);
    for (const char *p = db; p && *p;) {
        const char *e = strchr(p, '\n');
        if (!strncmp(p, key, kl) && p[kl] == '\t') return strtol(p + kl + 1, 0, 10);
        p = e ? e + 1 : 0;
    }
    return -1;
}

void gd_pos_set(struct gd_buf *out, const char *db, const char *key, long line)
{
    size_t kl = strlen(key);
    char t[400];
    snprintf(t, sizeof t, "%s\t%ld\n", key, line);
    gd_adds(out, t);                                   // newest first; others kept (at most 200)
    int kept = 0;
    for (const char *p = db; p && *p && kept < 199;) {
        const char *e = strchr(p, '\n');
        size_t l = e ? (size_t)(e - p) : strlen(p);
        if (!(l > kl && !strncmp(p, key, kl) && p[kl] == '\t') && l) { gd_add(out, p, l); gd_add(out, "\n", 1); kept++; }
        p = e ? e + 1 : 0;
    }
}
