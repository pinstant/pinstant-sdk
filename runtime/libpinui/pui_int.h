// pui_int.h - libpinui internals. SPDX-License-Identifier: MIT
#ifndef PUI_INT_H
#define PUI_INT_H
#include <pinstant/pinui.h>

struct pui_glyph { int16_t x, y, w, h, ox, oy; int32_t adv64; };   // adv in 1/64 px
#define PUI_NCODES 198                 // pui_codes[]: ASCII, Latin-1, Œ œ Ÿ € • … (tools/bake_font.py)
struct pui_face { int px, ascent, descent; struct pui_glyph g[PUI_NCODES]; };
extern const unsigned short pui_codes[PUI_NCODES];
extern const int pui_atlas_w, pui_atlas_h;
extern const struct pui_face pui_faces[PUI_FONT_COUNT];
extern const unsigned char pui_atlas[];

static inline uint32_t pui_over(uint32_t d, uint32_t s, unsigned cov)
{
    unsigned sa = ((s >> 24) * cov + 127) / 255;
    if (!sa) return d;
    if (sa == 255) return s | 0xFF000000u;
    unsigned da = d >> 24;
    unsigned dw = da * (255 - sa) / 255;              // destination weight
    unsigned oa = sa + dw;
    uint32_t o = oa << 24;
    for (int sh = 0; sh < 24; sh += 8) {
        unsigned sc = (s >> sh) & 255, dc = (d >> sh) & 255;
        o |= ((sc * sa + dc * dw + oa / 2) / oa) << sh;
    }
    return o;
}
// Hooks the text field (pui_textfield.c) sets on first use, so the rest of
// the kit links without it: events for its own keyboard (1 = taken), the
// end of a frame, and the start / end of a drawing pass.
extern int  (*pui_hook_event)(struct pui_input *in, const struct pin_event *ev);
extern void (*pui_hook_frame)(struct pui_input *in);
extern void (*pui_hook_begin)(struct pui *u);
extern void (*pui_hook_end)(struct pui *u);
void pui_input_translate(struct pui_input *in, const struct pin_event *ev);   // the plain event -> nav / text
int  pui_take(struct pui *u, uint32_t bit);                                    // a press not yet used this frame
int  pui_add_item(struct pui *u, uint32_t id, int x, int y, int w, int h);      // 1 = it has the focus
#endif
