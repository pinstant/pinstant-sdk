// main.c - Guides: game guides in the mini-dash, and over the game while you
// play. Your own guide files on the card, or StrategyWiki's (CC BY-SA),
// downloaded once and kept. ui.c is the window; the OS draws a pinned guide
// over the game (pin_guide.h, GDO1). SPDX-License-Identifier: MIT
#include <pinstant/pin.h>
#include <pinstant/pin_guide.h>
#include "app.h"

#ifndef GUIDES_HOST_API
const struct pin_guide_api *guides_api(void) { return pin_guide_get(); }
#endif

#ifndef GUIDES_NO_MAIN
int pin_main(int argc, char **argv) { return guides_ui(argc, argv); }
#endif
