// main.c - Social: friends, requests, chat and game invites in the mini-dash.
// Two instances of this program run: the window (ui.c), opened from the
// mini-dash, and the background tick (bg.c), which polls the store between
// game frames, posts toasts and keeps the SOC1 table that games read.
// SPDX-License-Identifier: MIT
#include <pinstant/pin.h>
#include <pinstant/pin_micro.h>
#include <pinstant/pin_social.h>
#include "app.h"

const struct pin_social_api *social_api(void)
{
    const struct pin_social_api *a = pin_social_get();
    return a && a->publish && a->outgoing_take && a->deliver && a->taken_take && a->playing ? a : 0;
}

#ifndef SOCIAL_NO_MAIN
int pin_main(int argc, char **argv)
{
    if (pin_micro_is_background()) return social_background();
    return social_ui(argc, argv);
}
#endif
