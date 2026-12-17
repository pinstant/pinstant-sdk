// app.h - Social microapp: the pieces main.c ties together. SPDX-License-Identifier: MIT
#ifndef SOC_APP_H
#define SOC_APP_H
#include <stdint.h>
#include <pinstant/pin_social.h>
const struct pin_social_api *social_api(void);   /* SOC1 incl. the app-only entries, or NULL */
int social_background(void);
int idle_tick(uint32_t budget_us);
int social_ui(int argc, char **argv);
#endif
