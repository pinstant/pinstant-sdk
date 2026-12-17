// app.h - Guides microapp: the pieces main.c ties together. SPDX-License-Identifier: MIT
#ifndef GD_APP_H
#define GD_APP_H
struct pin_guide_api;
const struct pin_guide_api *guides_api(void);   /* GDO1, or NULL (OS 6 and older) */
int guides_ui(int argc, char **argv);
#endif
