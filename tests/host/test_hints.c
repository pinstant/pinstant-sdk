// SPDX-License-Identifier: MIT
// Host test of the control hints (pin_hints.h): glyph choice per controller,
// what each device leaves out, bar layout; draws a contact sheet of every
// family through the pinui canvas backend (pui_hints.c).
//   bash tests/host/run_hints_test.sh [out dir]
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pinstant/pin_hints.h>
#include <pinstant/pinui.h>

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

#include <pinstant/pin.h>
const struct pin_abi *__pin_abi;               // pui_theme.c's console calls are not used here

// pui_hint_bar's state, as the kernel would give it
static struct pin_input_hint fake;
int pin_hints_query(struct pin_input_hint *out) { *out = fake; return 0; }

// A recording backend: what the glyph code asked to draw.
static char texts[64][16]; static int ntext, nshape; static uint32_t fills[64]; static int nfill;
static void r_rrect(void *u, float x, float y, float w, float h, float r, uint32_t c) { (void)u; (void)x; (void)y; (void)w; (void)h; (void)r; nshape++; if (nfill < 64) fills[nfill++] = c; }
static void r_ring(void *u, float x, float y, float w, float h, float r, float t, uint32_t c) { (void)u; (void)x; (void)y; (void)w; (void)h; (void)r; (void)t; (void)c; nshape++; }
static float r_text(void *u, int f, float x, float y, uint32_t c, const char *s) { (void)u; (void)f; (void)x; (void)y; (void)c; if (ntext < 64) snprintf(texts[ntext++], 16, "%s", s); return 10.0f * (float)strlen(s); }
static float r_text_w(void *u, int f, const char *s) { (void)u; (void)f; return 10.0f * (float)strlen(s); }
static float r_line(void *u, int f) { (void)u; return f ? 24 : 20; }
static const struct pin_hints_draw rec = { 0, r_rrect, r_ring, r_text, r_text_w, r_line };
static void rec_reset(void) { ntext = nshape = nfill = 0; }

static struct pin_hints_ctx ctx(int dev, int kind, int swapped)
{
    struct pin_input_hint h = { sizeof h, 1, (uint8_t)dev, (uint8_t)pin_hints_family_of(kind), (uint16_t)kind, swapped ? PIN_HINT_F_SWAPPED : 0, { 0 } };
    struct pin_hints_ctx cx;
    pin_hints_ctx_init(&cx, &h, 0);
    return cx;
}
static const char *letter(struct pin_hints_ctx cx, int action)
{
    rec_reset();
    pin_hints_glyph(&rec, &cx, 0, 0, action, 0, 1);
    return ntext ? texts[0] : "";
}

static void checks(void)
{
    struct pin_hints_ctx kb = ctx(PIN_HINT_DEV_KEYBOARD, 0, 0), xb = ctx(PIN_HINT_DEV_PAD, 3, 0), xbs = ctx(PIN_HINT_DEV_PAD, 3, 1);
    struct pin_hints_ctx ns = ctx(PIN_HINT_DEV_PAD, 6, 1), nx = ctx(PIN_HINT_DEV_PAD, 6, 0), gen = ctx(PIN_HINT_DEV_PAD, 1, 0);
    struct pin_hints_ctx ms = ctx(PIN_HINT_DEV_MOUSE, 6, 1);
    CHECK(!strcmp(letter(kb, PIN_HINT_CONFIRM), "Enter") && !strcmp(letter(kb, PIN_HINT_BACK), "Esc"));
    CHECK(!strcmp(letter(ms, PIN_HINT_CONFIRM), "Enter"));                  // the mouse: keyboard caps
    CHECK(!strcmp(letter(xb, PIN_HINT_CONFIRM), "A") && !strcmp(letter(xb, PIN_HINT_BACK), "B"));
    letter(xb, PIN_HINT_CONFIRM); CHECK(fills[0] == xb.style.face[0]);       // A in green
    CHECK(!strcmp(letter(xbs, PIN_HINT_CONFIRM), "B") && !strcmp(letter(xbs, PIN_HINT_INFO), "X"));   // Xbox pad, Nintendo layout
    CHECK(!strcmp(letter(ns, PIN_HINT_CONFIRM), "A") && !strcmp(letter(ns, PIN_HINT_BACK), "B"));     // Switch pad, its own layout
    CHECK(!strcmp(letter(ns, PIN_HINT_ALT), "X") && !strcmp(letter(ns, PIN_HINT_INFO), "Y"));
    CHECK(fills[0] == ns.style.slate);                                       // Nintendo buttons are neutral
    CHECK(!strcmp(letter(nx, PIN_HINT_CONFIRM), "B"));                       // Switch pad on the Xbox layout: the south button is B
    CHECK(!strcmp(letter(gen, PIN_HINT_CONFIRM), "A") && fills[0] == gen.style.slate);
    CHECK(!strcmp(letter(xb, PIN_HINT_LB), "LB") && !strcmp(letter(ns, PIN_HINT_RT), "ZR"));
    struct pin_hints_ctx ps = ctx(PIN_HINT_DEV_PAD, 5, 0);
    CHECK(!strcmp(letter(ps, PIN_HINT_LT), "L2"));
    rec_reset(); pin_hints_glyph(&rec, &ps, 0, 0, PIN_HINT_CONFIRM, 0, 1); CHECK(ntext == 0 && nshape > 4);   // the cross: strokes, no letter
    // what each device leaves out
    struct pin_hint ko = { PIN_HINT_KEYS_ONLY, "Quake", "Q" }, nk = { PIN_HINT_ALT, "Delete", "" };
    CHECK(!pin_hints_shown(&xb, &ko) && pin_hints_shown(&kb, &ko));
    CHECK(pin_hints_shown(&xb, &nk) && !pin_hints_shown(&kb, &nk));
    // bar layout: glyph 34, gap 10, label, 36 to the next
    struct pin_hint two[2] = { { PIN_HINT_CONFIRM, "Go", 0 }, { PIN_HINT_BACK, "Back", 0 } };
    float end = pin_hints_bar_ex(&rec, &xb, 100, 50, two, 2, 0, 0, 0);
    CHECK(end == 100 + 34 + 10 + 20 + 36 + 34 + 10 + 40);
    float left = pin_hints_bar_ex(&rec, &xb, 1000, 50, two, 2, PIN_HINTS_RIGHT, 0, 0);
    CHECK(left == 1000 - (end - 100));
    float tight = pin_hints_bar_ex(&rec, &xb, 0, 50, two, 2, 0, 160, 0);
    CHECK(tight == 34 + 10 + 20 + 14 + 34 + 10 + 40);                       // closed up to the minimum
    // keyboard caps: lists and arrows
    rec_reset(); float w = pin_hints_glyph(&rec, &kb, 0, 0, PIN_HINT_TABS, 0, 1);
    CHECK(ntext == 2 && !strcmp(texts[0], "Q") && !strcmp(texts[1], "E") && w == 34 + 6 + 34);
    rec_reset(); pin_hints_glyph(&rec, &kb, 0, 0, PIN_HINT_LEFT_RIGHT, 0, 1); CHECK(ntext == 0 && nshape > 10);
    rec_reset(); pin_hints_glyph(&rec, &kb, 0, 0, PIN_HINT_KEYS_ONLY, "\xE2\x86\x90\xE2\x86\x92", 1); CHECK(ntext == 0);
}

// ---- the contact sheet ----
static void sheet(const char *path, int light)
{
    enum { SW = 1500, ROWH = 64 };
    static const struct { const char *name; int dev, kind, swapped; } rows[] = {
        { "Keyboard", PIN_HINT_DEV_KEYBOARD, 0, 0 }, { "Xbox", PIN_HINT_DEV_PAD, 3, 0 },
        { "Xbox, Nintendo layout", PIN_HINT_DEV_PAD, 3, 1 }, { "Switch (Nintendo layout)", PIN_HINT_DEV_PAD, 6, 1 },
        { "Switch, Xbox layout", PIN_HINT_DEV_PAD, 6, 0 }, { "PlayStation", PIN_HINT_DEV_PAD, 5, 0 },
        { "Generic pad", PIN_HINT_DEV_PAD, 1, 0 } };
    static const struct pin_hint a[] = { { PIN_HINT_CONFIRM, "Select", 0 }, { PIN_HINT_BACK, "Back", 0 }, { PIN_HINT_ALT, "Delete", 0 },
        { PIN_HINT_INFO, "Details", 0 }, { PIN_HINT_TABS, "Tabs", 0 }, { PIN_HINT_MENU, "Menu", 0 }, { PIN_HINT_OPTIONS, "Options", 0 } };
    static const struct pin_hint b[] = { { PIN_HINT_PAGE, "Page", 0 }, { PIN_HINT_SCROLL, "Scroll", 0 }, { PIN_HINT_MOVE, "Move", 0 },
        { PIN_HINT_LEFT_RIGHT, "Change", 0 }, { PIN_HINT_LS, "Run", 0 }, { PIN_HINT_RT, "Fire", 0 }, { PIN_HINT_HOME, "Mini-dash", 0 } };
    int n = (int)(sizeof rows / sizeof rows[0]), sh = 20 + n * ROWH * 2;
    uint32_t *px = calloc((size_t)SW * sh, 4);
    struct pui_canvas c;
    struct pui_theme th;
    struct pui_input in;
    struct pui u;
    pui_canvas_init(&c, px, SW, sh, SW);
    pui_theme_default(&th, light ? PUI_THEME_LIGHT : PUI_THEME_DARK, PUI_ACCENT_DEFAULT);
    pui_clear(&c, th.color[PUI_C_BG]);
    pui_input_reset(&in);
    pui_begin(&u, &c, &th, &in);
    for (int i = 0; i < n; i++) {
        int y = 20 + i * ROWH * 2;
        fake = (struct pin_input_hint){ sizeof fake, (uint32_t)i + 1, (uint8_t)rows[i].dev, (uint8_t)pin_hints_family_of(rows[i].kind),
                                        (uint16_t)rows[i].kind, rows[i].swapped ? PIN_HINT_F_SWAPPED : 0, { 0 } };
        pui_text(&c, PUI_FONT_CAPTION, 20, y + ROWH / 2 + 7, rows[i].name, th.color[PUI_C_TEXT]);
        pui_hint_bar(&u, 290, y + ROWH / 2, a, 7, 0);
        pui_hint_bar(&u, 290, y + ROWH + ROWH / 2, b, 7, 0);
    }
    FILE *f = fopen(path, "wb");
    if (!f) { perror(path); fails++; free(px); return; }
    fprintf(f, "P6\n%d %d\n255\n", SW, sh);
    for (int i = 0; i < SW * sh; i++) { unsigned char rgb[3] = { (unsigned char)(px[i] >> 16), (unsigned char)(px[i] >> 8), (unsigned char)px[i] }; fwrite(rgb, 1, 3, f); }
    fclose(f);
    free(px);
    printf("  wrote %s\n", path);
}

int main(int argc, char **argv)
{
    checks();
    const char *out = argc > 1 ? argv[1] : ".";
    char p[512];
    snprintf(p, sizeof p, "%s/hints_dark.ppm", out); sheet(p, 0);
    snprintf(p, sizeof p, "%s/hints_light.ppm", out); sheet(p, 1);
    printf(fails ? "control hints: %d failed\n" : "control hints: all checks passed\n", fails);
    return fails != 0;
}
