// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The Pinstant SDK authors
// ---- licence and links (pin_shell.h)
const char *pin_shell_link_label(const char *type)
{
    static const char *const k[][2] = {
        { "website", "Website" }, { "source", "Source code" }, { "license", "Licence text" }, { "licence", "Licence text" },
        { "author", "Author" }, { "support", "Support" }, { "issues", "Report a problem" }, { "docs", "Documentation" },
        { "community", "Community" }, { "donate", "Donate" },
    };
    for (unsigned i = 0; type && i < sizeof k / sizeof k[0]; i++) if (!strcmp(type, k[i][0])) return k[i][1];
    return "Link";
}

void ps_parse_licence(const char *js, const json_tok_t *t, int n, int obj, struct pin_licence *o)
{
    memset(o, 0, sizeof *o);
    json_get_str(js, t, n, obj, "license", o->license, sizeof o->license);
    json_get_str(js, t, n, obj, "license_note", o->note, sizeof o->note);
    json_get_str(js, t, n, obj, "copyright", o->copyright, sizeof o->copyright);
    int64_t v;
    if (!json_get_int(js, t, n, obj, "license_text_size", &v) && v > 0) o->text_size = v > 0x7fffffff ? 0x7fffffff : (int)v;
    int lk = json_obj_get(js, t, n, obj, "links");
    for (int k = 0; lk >= 0 && t[lk].type == JSON_ARR && k < t[lk].size && o->n_links < PIN_LICENCE_MAX_LINKS; k++) {
        int e = json_arr_get(t, n, lk, k);
        struct pin_licence_link *L = &o->links[o->n_links];
        if (e < 0 || t[e].type != JSON_OBJ) continue;
        memset(L, 0, sizeof *L);
        char url[600] = "";
        json_get_str(js, t, n, e, "type", L->type, sizeof L->type);
        json_get_str(js, t, n, e, "label", L->label, sizeof L->label);
        json_get_str(js, t, n, e, "url", url, sizeof url);
        // only whole http(s) addresses: a cut-off one would make a QR code that leads somewhere else
        if (strlen(url) >= sizeof L->url || (strncmp(url, "https://", 8) && strncmp(url, "http://", 7))) continue;
        snprintf(L->url, sizeof L->url, "%s", url);
        if (!L->type[0]) snprintf(L->type, sizeof L->type, "website");
        if (!L->label[0]) snprintf(L->label, sizeof L->label, "%s", pin_shell_link_label(L->type));
        o->n_links++;
    }
    int tp = json_obj_get(js, t, n, obj, "third_party");
    for (int k = 0; tp >= 0 && t[tp].type == JSON_ARR && k < t[tp].size; k++) {
        int e = json_arr_get(t, n, tp, k);
        if (e < 0 || t[e].type != JSON_OBJ) continue;
        struct pin_licence_part P;
        memset(&P, 0, sizeof P);
        json_get_str(js, t, n, e, "name", P.name, sizeof P.name);
        json_get_str(js, t, n, e, "version", P.version, sizeof P.version);
        json_get_str(js, t, n, e, "license", P.license, sizeof P.license);
        json_get_str(js, t, n, e, "copyright", P.copyright, sizeof P.copyright);
        char url[600] = "";
        json_get_str(js, t, n, e, "url", url, sizeof url);
        if (strlen(url) < sizeof P.url && (!strncmp(url, "https://", 8) || !strncmp(url, "http://", 7)))
            snprintf(P.url, sizeof P.url, "%s", url);
        if (!P.name[0]) continue;
        o->parts_total++;
        if (o->n_parts < PIN_LICENCE_MAX_PARTS) o->parts[o->n_parts++] = P;
    }
}
