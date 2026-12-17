// gd.h - Guides: the pure parts (no files, no network, no drawing), so the
// host test runs them: text conversion into the guide format, matching
// folders to the game, StrategyWiki API replies, the cache header and the
// reading positions. SPDX-License-Identifier: MIT
#ifndef GD_H
#define GD_H
#include <stddef.h>
#include <stdint.h>

/* The guide format (also what the OS overlay draws, pin_guide.h): '\n'
 * lines, "# x" a section, "## x" a sub-heading, ASCII only. */
#define GD_TEXT_MAX (384u * 1024u)
#define GD_TITLE    96

struct gd_buf { char *p; size_t n, cap; int full; };   /* grows up to GD_TEXT_MAX, then sets full */
void gd_buf_free(struct gd_buf *b);
void gd_add(struct gd_buf *b, const char *s, size_t n);
void gd_adds(struct gd_buf *b, const char *s);

/* UTF-8 -> ASCII: quotes, dashes, ellipsis, nbsp mapped; other characters '?'.
 * Returns the bytes written (out NUL-terminated). */
size_t gd_ascii(char *out, size_t cap, const char *in, size_t n);
/* Lower-case letters and digits only ("Super Mario Bros." -> "supermariobros"). */
void gd_norm(char *out, size_t cap, const char *s);
/* Does a folder / file name (extension ignored) belong to this game? By id,
 * by the last part of the id, or by title. */
int gd_match(const char *name, const char *game_id, const char *game_title);

/* Conversions, appended to b in the guide format. */
void gd_from_extract(struct gd_buf *b, const char *page, const char *text, size_t n);  /* TextExtracts plain text */
void gd_from_html(struct gd_buf *b, const char *html, size_t n);
void gd_from_md(struct gd_buf *b, const char *md, size_t n);
void gd_from_txt(struct gd_buf *b, const char *t, size_t n);   /* plain text; "Title\n=====" underlines become sections */
/* By file extension (.txt .md .htm .html); 0 = not a guide file. */
int  gd_kind(const char *name);
void gd_convert(struct gd_buf *b, int kind, const char *t, size_t n);

/* The header a downloaded guide starts with ("%% key: value" lines). */
struct gd_meta { char title[GD_TITLE], source[200], licence[96], authors[96]; };
size_t gd_meta_parse(const char *t, size_t n, struct gd_meta *m);   /* -> where the text starts */
void   gd_meta_write(struct gd_buf *b, const struct gd_meta *m);
/* "StrategyWiki, CC BY-SA 4.0 - strategywiki.org/wiki/X" for the panel's footer. */
void   gd_credit(char *out, size_t cap, const struct gd_meta *m);

/* StrategyWiki (MediaWiki API, JSON formatversion=2). */
#define GD_SW_API "https://strategywiki.org/w/api.php"
#define GD_SW_WIKI "https://strategywiki.org/wiki/"
#define GD_UA "PinstantGuides/1.0 (Pinstant console microapp; https://pinstant.ezmuze.co.uk/)"
void gd_urlenc(char *out, size_t cap, const char *s);
void gd_wiki_url(char *out, size_t cap, const char *title);
void gd_url_search(char *out, size_t cap, const char *q);
void gd_url_subpages(char *out, size_t cap, const char *root);
void gd_url_wikitext(char *out, size_t cap, const char *title);
void gd_url_extract(char *out, size_t cap, const char *title);
/* Guide roots found by a search (no '/' in the title), best first. */
int gd_parse_search(const char *js, size_t n, char out[][GD_TITLE], int max);
int gd_parse_subpages(const char *js, size_t n, char out[][GD_TITLE], int max);
/* The page's wikitext (malloc'd, NULL if none). */
char *gd_parse_wikitext(const char *js, size_t n);
/* The page's plain text (malloc'd) and its title. */
char *gd_parse_extract(const char *js, size_t n, char *title, size_t tcap);
/* Subpages of root linked from wikitext, in link order ("[[/World 1]]",
 * "[[Root/World 1|...]]"), no duplicates. */
int gd_wiki_links(const char *wt, const char *root, char out[][GD_TITLE], int max);
/* The download order: root, then the table of contents' order, then the rest
 * as listed; "Table of Contents" itself left out. -> count in order[]. */
int gd_order(const char *root, char sub[][GD_TITLE], int nsub, char toc[][GD_TITLE], int ntoc,
             char order[][GD_TITLE], int max);

/* A file name for a title: letters, digits, space, - _ ( ) . kept, the rest '_'. */
void gd_file_name(char *out, size_t cap, const char *title);

/* Reading positions: "key\tline\n" lines. */
long gd_pos_get(const char *db, const char *key);              /* -1 none */
void gd_pos_set(struct gd_buf *out, const char *db, const char *key, long line);
#endif
