// test_shell_licence.c - host test of libpinshell's licence parsing (pin_shell.h
// "Licence and links"): a full entry, an old one without the fields, link
// labels, and addresses that are refused (not http(s), or too long to keep whole).
//   sh tests/host/run_shell_licence_test.sh
// SPDX-License-Identifier: MIT
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <pinstant/pin_shell.h>
#include "json.h"

void ps_parse_licence(const char *js, const json_tok_t *t, int n, int obj, struct pin_licence *o);

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)

static void parse(const char *js, struct pin_licence *o)
{
    static json_tok_t t[4096];
    int n = json_parse(js, strlen(js), t, 4096);
    CHECK(n > 0);
    ps_parse_licence(js, t, n, 0, o);
}

int main(void)
{
    static struct pin_licence L;
    static char longurl[400], js[8192];
    parse("{\"id\":\"org.x.old\",\"title\":\"Old\",\"links\":[]}", &L);
    CHECK(!L.license[0] && !L.note[0] && !L.copyright[0] && !L.n_links && !L.n_parts && !L.text_size);

    memset(longurl, 'a', sizeof longurl - 1);
    memcpy(longurl, "https://example.org/", 20);
    snprintf(js, sizeof js,
        "{\"license\":\"GPL-2.0-only\",\"license_note\":\"Game data is not included.\",\"copyright\":\"(c) 1996 id Software\","
        "\"license_text_size\":18092,"
        "\"links\":[{\"type\":\"source\",\"url\":\"https://example.org/src\"},"
        "{\"type\":\"website\",\"url\":\"https://example.org\",\"label\":\"Home page\"},"
        "{\"type\":\"donate\",\"url\":\"javascript:alert(1)\"},{\"type\":\"docs\",\"url\":\"%s\"},"
        "{\"url\":\"http://example.org/plain\"},{\"type\":\"mystery\",\"url\":\"https://example.org/m\"}],"
        "\"third_party\":[{\"name\":\"Pinstant SDK\",\"license\":\"MIT\",\"version\":\"1.0.0\",\"url\":\"https://example.org/sdk\"},"
        "{\"license\":\"MIT\"},{\"name\":\"zlib\",\"license\":\"Zlib\",\"copyright\":\"(c) Gailly and Adler\",\"url\":\"ftp://x\"}]}", longurl);
    parse(js, &L);
    CHECK(!strcmp(L.license, "GPL-2.0-only") && !strcmp(L.note, "Game data is not included.") && !strcmp(L.copyright, "(c) 1996 id Software"));
    CHECK(L.text_size == 18092);
    CHECK(L.n_links == 4);
    CHECK(!strcmp(L.links[0].type, "source") && !strcmp(L.links[0].label, "Source code") && !strcmp(L.links[0].url, "https://example.org/src"));
    CHECK(!strcmp(L.links[1].label, "Home page"));
    CHECK(!strcmp(L.links[2].type, "website") && !strcmp(L.links[2].label, "Website") && !strcmp(L.links[2].url, "http://example.org/plain"));
    CHECK(!strcmp(L.links[3].label, "Link"));
    CHECK(L.n_parts == 2 && L.parts_total == 2);
    CHECK(!strcmp(L.parts[0].name, "Pinstant SDK") && !strcmp(L.parts[0].version, "1.0.0") && !strcmp(L.parts[0].license, "MIT") && !strcmp(L.parts[0].url, "https://example.org/sdk"));
    CHECK(!strcmp(L.parts[1].name, "zlib") && !L.parts[1].url[0] && !strcmp(L.parts[1].copyright, "(c) Gailly and Adler"));

    // more links and parts than fit: the first ones, and the true count of parts
    int at = snprintf(js, sizeof js, "{\"links\":[");
    for (int i = 0; i < 12; i++) at += snprintf(js + at, sizeof js - at, "%s{\"type\":\"other\",\"url\":\"https://example.org/%d\"}", i ? "," : "", i);
    at += snprintf(js + at, sizeof js - at, "],\"third_party\":[");
    for (int i = 0; i < 30; i++) at += snprintf(js + at, sizeof js - at, "%s{\"name\":\"part %d\",\"license\":\"MIT\"}", i ? "," : "", i);
    snprintf(js + at, sizeof js - at, "]}");
    parse(js, &L);
    CHECK(L.n_links == PIN_LICENCE_MAX_LINKS && L.n_parts == PIN_LICENCE_MAX_PARTS && L.parts_total == 30);
    CHECK(!strcmp(pin_shell_link_label("license"), "Licence text") && !strcmp(pin_shell_link_label(0), "Link"));
    printf(fails ? "shell licence: %d failure(s)\n" : "shell licence: all checks pass\n", fails);
    return fails != 0;
}
