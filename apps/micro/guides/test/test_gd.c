// test_gd.c - host test of gd.c: conversions, matching, the StrategyWiki
// replies (synthetic, in the API's shape), positions.
// With "--samples DIR" also parses real replies saved there (search.json,
// sub.json, toc.json, ex.json) and prints what it got.
// SPDX-License-Identifier: MIT
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gd.h"

static int fails;
#define CHECK(c) do { if (!(c)) { fails++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

static char *conv(int kind, const char *in)
{
    static struct gd_buf b;
    gd_buf_free(&b);
    if (kind < 0) gd_from_extract(&b, "Kart/World 1", in, strlen(in));
    else gd_convert(&b, kind, in, strlen(in));
    return b.p ? b.p : "";
}

static char *slurp(const char *dir, const char *name, size_t *n)
{
    char p[512]; snprintf(p, sizeof p, "%s/%s", dir, name);
    FILE *f = fopen(p, "rb"); if (!f) return 0;
    fseek(f, 0, SEEK_END); long l = ftell(f); fseek(f, 0, SEEK_SET);
    char *s = malloc((size_t)l + 1); *n = fread(s, 1, (size_t)l, f); s[*n] = 0; fclose(f);
    return s;
}

int main(int argc, char **argv)
{
    // text
    char a[64];
    static const char U8[] = "It\xe2\x80\x99s \xe2\x80\x9c" "fun\xe2\x80\x9d \xe2\x80\x94 caf\xc3\xa9\xe2\x80\xa6";
    gd_ascii(a, sizeof a, U8, strlen(U8));
    CHECK(!strcmp(a, "It's \"fun\"  -  cafe..."));
    char n[64]; gd_norm(n, sizeof n, "Super Mario Bros.: The Lost Levels");
    CHECK(!strcmp(n, "supermariobrosthelostlevels"));
    CHECK(gd_match("org.test.kart", "org.test.kart", "Kart Racer"));
    CHECK(gd_match("kart", "org.test.kart", "Kart Racer"));
    CHECK(gd_match("Kart Racer.txt", "org.x.y", "Kart Racer"));
    CHECK(gd_match("kart racer tips.md", "org.x.y", "Kart Racer"));
    CHECK(!gd_match("Doom", "org.test.kart", "Kart Racer"));

    CHECK(!strcmp(conv(-1, "\n== World 1-1 ==\n\n\n=== Part 1 ===\n\nFirst, a Goomba.\nThen \xe2\x80\x9c" "pipes\xe2\x80\x9d.\n\n\n\nEnd.\n"),
                  "# Kart/World 1\n## World 1-1\n## Part 1\nFirst, a Goomba.\nThen \"pipes\".\n\nEnd.\n"));
    CHECK(!strcmp(conv(1, "Walkthrough\n===========\nGo left.\n\nItems\n-----\n\tSword\n# Mine\n"),
                  "# Walkthrough\nGo left.\n\n## Items\nSword\n\n# Mine\n"));
    CHECK(!strcmp(conv(2, "# Title\nSome **bold** and [a link](http://x) ![img](y.png)\n### Deep\n`code`\n"),
                  "# Title\nSome bold and a link\n\n## Deep\ncode\n"));
    CHECK(!strcmp(conv(3, "<html><head><style>p{}</style><script>var x='<p>';</script></head><body><h1>Boss  guide</h1>"
                          "<p>Hit it &amp; run&nbsp;away&#33;</p><ul><li>one</li><li>two</li></ul><h3>Tips</h3><p>x</p></body></html>"),
                  "# Boss guide\nHit it & run away!\n\n- one\n- two\n\n## Tips\nx\n"));

    // meta
    struct gd_meta m = { "Kart Racer", "https://strategywiki.org/wiki/Kart_Racer", "CC BY-SA 4.0", "StrategyWiki contributors" }, m2;
    struct gd_buf b = { 0 };
    gd_meta_write(&b, &m);
    gd_adds(&b, "# One\n");
    size_t at = gd_meta_parse(b.p, b.n, &m2);
    CHECK(!strcmp(b.p + at, "# One\n") && !strcmp(m2.title, "Kart Racer") && !strcmp(m2.licence, "CC BY-SA 4.0") && !strcmp(m2.source, m.source));
    char cr[200]; gd_credit(cr, sizeof cr, &m2);
    CHECK(!strcmp(cr, "CC BY-SA 4.0 - strategywiki.org/wiki/Kart_Racer"));
    gd_buf_free(&b);

    // StrategyWiki
    char u[600];
    gd_wiki_url(u, sizeof u, "Super Mario Bros./World 1");
    CHECK(!strcmp(u, "https://strategywiki.org/wiki/Super_Mario_Bros./World_1"));
    gd_url_extract(u, sizeof u, "A&B/C");
    CHECK(strstr(u, "titles=A%26B%2FC") && strstr(u, "explaintext=1"));
    static const char *S = "{\"query\":{\"pages\":[{\"title\":\"Kart Racer/Items\",\"index\":2},{\"title\":\"Kart Racer\",\"index\":3},"
                           "{\"title\":\"Kart Racer 2\",\"index\":1}]}}";
    char r[8][GD_TITLE];
    CHECK(gd_parse_search(S, strlen(S), r, 8) == 2 && !strcmp(r[0], "Kart Racer 2") && !strcmp(r[1], "Kart Racer"));
    static const char *SN = "{\"query\":{\"pages\":[{\"ns\":14,\"title\":\"Category:Tetris Online\",\"index\":1},{\"ns\":0,\"title\":\"Tetris\",\"index\":2},"
                            "{\"ns\":6,\"title\":\"File:T.png\",\"index\":3},{\"ns\":10,\"title\":\"Template:T\",\"index\":4}]}}";
    CHECK(gd_parse_search(SN, strlen(SN), r, 8) == 1 && !strcmp(r[0], "Tetris"));   // articles only
    static const char *AP = "{\"query\":{\"allpages\":[{\"title\":\"K/B\"},{\"title\":\"K/Table of Contents\"},{\"title\":\"K/A\"},{\"title\":\"K/C\"}]}}";
    char sub[8][GD_TITLE], toc[8][GD_TITLE], ord[8][GD_TITLE];
    int ns = gd_parse_subpages(AP, strlen(AP), sub, 8);
    CHECK(ns == 4);
    static const char *WT = "{\"query\":{\"pages\":[{\"revisions\":[{\"slots\":{\"main\":{\"content\":\"* [[K/C|Third]]\\n* [[/A]]\\n[[Other/X]] [[K/C]] [[K/Gone]]\"}}}]}]}}";
    char *wt = gd_parse_wikitext(WT, strlen(WT));
    CHECK(wt && strstr(wt, "[[/A]]"));
    int nt = gd_wiki_links(wt, "K", toc, 8);
    CHECK(nt == 3 && !strcmp(toc[0], "K/C") && !strcmp(toc[1], "K/A") && !strcmp(toc[2], "K/Gone"));
    int no = gd_order("K", sub, ns, toc, nt, ord, 8);
    CHECK(no == 4 && !strcmp(ord[0], "K") && !strcmp(ord[1], "K/C") && !strcmp(ord[2], "K/A") && !strcmp(ord[3], "K/B"));
    free(wt);
    static const char *EX = "{\"query\":{\"pages\":[{\"title\":\"K/A\",\"extract\":\"\\n== One ==\\nText \\u2014 more.\"}]}}";
    char tt[GD_TITLE]; char *ex = gd_parse_extract(EX, strlen(EX), tt, sizeof tt);
    CHECK(ex && !strcmp(tt, "K/A") && strstr(ex, "== One =="));
    free(ex);
    char fn[100]; gd_file_name(fn, sizeof fn, "Zelda: A Link/Past.");
    CHECK(!strcmp(fn, "Zelda_ A Link_Past"));

    // positions
    struct gd_buf p1 = { 0 }, p2 = { 0 };
    gd_pos_set(&p1, "", "org.a\tKart.txt", 12);
    gd_pos_set(&p2, p1.p, "org.b\tX.txt", 3);
    CHECK(gd_pos_get(p2.p, "org.a\tKart.txt") == 12 && gd_pos_get(p2.p, "org.b\tX.txt") == 3 && gd_pos_get(p2.p, "nope") == -1);
    gd_buf_free(&p1);
    gd_pos_set(&p1, p2.p, "org.a\tKart.txt", 40);
    CHECK(gd_pos_get(p1.p, "org.a\tKart.txt") == 40);
    gd_buf_free(&p1); gd_buf_free(&p2);

    if (argc > 2 && !strcmp(argv[1], "--samples")) {
        size_t l; char *s;
        if ((s = slurp(argv[2], "search.json", &l))) { int k = gd_parse_search(s, l, r, 8); printf("search: %d:", k); for (int i = 0; i < k; i++) printf(" [%s]", r[i]); printf("\n"); free(s); }
        if ((s = slurp(argv[2], "sub.json", &l))) {
            static char big[200][GD_TITLE], bt[200][GD_TITLE], bo[200][GD_TITLE];
            int k = gd_parse_subpages(s, l, big, 200); free(s);
            int kt = 0;
            if ((s = slurp(argv[2], "toc.json", &l))) { char *w = gd_parse_wikitext(s, l); kt = w ? gd_wiki_links(w, "Super Mario Bros.", bt, 200) : -1; free(w); free(s); }
            int ko = gd_order("Super Mario Bros.", big, k, bt, kt, bo, 200);
            printf("subpages %d, toc links %d, order %d:", k, kt, ko); for (int i = 0; i < ko; i++) printf(" [%s]", bo[i]); printf("\n");
        }
        if ((s = slurp(argv[2], "ex.json", &l))) {
            char *e = gd_parse_extract(s, l, tt, sizeof tt);
            struct gd_buf g = { 0 };
            if (e) gd_from_extract(&g, tt, e, strlen(e));
            printf("extract %s: %zu bytes ->\n%.600s\n", tt, g.n, g.p ? g.p : "");
            free(e); gd_buf_free(&g); free(s);
        }
    }
    printf("guides gd: %s\n", fails ? "FAILED" : "all passed");
    return fails != 0;
}
