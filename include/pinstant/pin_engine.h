/*
 * pin_engine.h - helpers for engines (PLATFORM_PLAN.md 6d) and for the
 * declarative overlay tab any app may add (6c). SDK code compiled into the
 * program; the kernel contract is pin_abi.h (struct pin_engine_launch,
 * struct pin_overlay_item, overlay_* calls, PIN_EV_OVERLAY_*).
 *
 * An engine is a native program ("type": "engine" in pin.json) that runs
 * games of one or more formats. When a player starts an engine-run game
 * the kernel starts the default engine for its format:
 *
 *     const struct pin_engine_launch *l = pin_engine_launch();
 *     if (!l) { show "open a game from the dashboard"; }
 *     void *rom = pin_game_load(l->content[0], &len);   // game folder (ro)
 *     pin_save_write("battery.sav", ...);                // game's save folder (rw)
 *     pin_engine_settings_write("settings.ini", ...);    // engine-wide (rw)
 *
 * See docs/making-an-engine.md.
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 The Pinstant SDK authors
 */
#ifndef PINSTANT_PIN_ENGINE_H
#define PINSTANT_PIN_ENGINE_H

#include <stdint.h>
#include <stddef.h>
#include <pinstant/pin_abi.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---- launch info ---- */
/* NULL when not started for a game (a plain game, or an engine opened on
 * its own). Valid until exit. */
const struct pin_engine_launch *pin_engine_launch(void);
int         pin_is_engine(void);                      /* app_type == PIN_APP_ENGINE */
const char *pin_engine_format(void);                  /* "nes"; "" without a game */
const char *pin_engine_game_id(void);                 /* the GAME's id; "" without a game */
int         pin_engine_content_count(void);
const char *pin_engine_content(int i);                /* relative to the game folder; NULL if out of range */
const char *pin_engine_manifest(void);                /* the game's manifest.json text; "" without a game */
/* Find "key" (top level, or "a.b" one level down) in the game's manifest as
 * a string: copies it to out, returns its length, -1 if absent/not a string. */
int         pin_engine_manifest_str(const char *key, char *out, size_t cap);

/* ---- engine-wide files (PIN_ROOT_ENGINE ro, PIN_ROOT_ENGINE_SAVE rw) ---- */
void   *pin_engine_data_load(const char *path, size_t *len);    /* the engine's own package files */
int     pin_engine_settings_write(const char *path, const void *data, size_t len);   /* atomic */
void   *pin_engine_settings_load(const char *path, size_t *len); /* malloc'd + NUL, NULL if absent */

/* ---- engine settings (manifest "settings"; docs/making-an-engine.md) ----
 * The player changes them in the mini-dash (Home > Engine settings);
 * the OS keeps the values per engine (PES1, pin_engine_settings.h). On an OS
 * without engine settings these return the "default" from your manifest.
 *
 *     if (pin_engine_settings_changed()) {            // once per frame; 1 at the start
 *         char v[24]; pin_engine_setting_get("scale", v, sizeof v); fit = !strcmp(v, "fit");
 *         vol = pin_engine_setting_int("volume", 100);
 *     }
 */
/* The value as text ("true"/"false", the option value, the integer): copies
 * it to buf (NUL-terminated, cut to len-1), returns its length; -1 if the
 * engine declares no setting id. */
int pin_engine_setting_get(const char *id, char *buf, size_t len);
int pin_engine_setting_bool(const char *id, int def);     /* toggle: 1 / 0; def if undeclared */
int pin_engine_setting_int(const char *id, int def);      /* range (or any integer value) */
/* 1 the first time it is called, then once after each change the player
 * makes; 0 otherwise. While the Engine settings page is open your main loop
 * keeps running (pin_paused() is still 1, input is neutral): keep presenting
 * there, so a change shows behind the panel. */
int pin_engine_settings_changed(void);

/* ---- overlay tab (any app; PIN_E_NOSYS on kernels without it) ---- */
int pin_overlay_set(const char *title, const struct pin_overlay_item *items, uint32_t count);
int pin_overlay_update(const struct pin_overlay_item *item);
int pin_overlay_slot_image(uint32_t item_id, uint32_t slot, const void *xrgb8888,
                           uint32_t w, uint32_t h, uint32_t stride_bytes);
int pin_overlay_clear(void);                          /* remove the tab */
/* Next overlay event (PIN_EV_OVERLAY_ACTIVATE / _CHANGE) collected by
 * pin_input_update(); 1 = *ev filled, 0 = none. code = item id. While the
 * overlay is open, your present/vsync returns early when one arrives:
 * handle it (e.g. write a save state), update the items, present again. */
int pin_overlay_next(struct pin_event *ev);

/* ---- save states (in the game's save folder: states/<slot>.state and
 * states/<slot>.thumb, both written atomically) ----
 * The thumb is a small XRGB8888 image with a 16-byte header; keep it at
 * most 320x180 (the overlay's slot size). */
int   pin_state_write(int slot, const void *data, size_t len,
                      const void *thumb_xrgb, uint32_t tw, uint32_t th);   /* thumb may be NULL */
void *pin_state_load(int slot, size_t *len);          /* malloc'd, NULL if empty */
int   pin_state_exists(int slot);
int   pin_state_delete(int slot);
/* Loads slot's thumbnail and hands it to overlay_slot_image(item_id, slot). */
int   pin_state_show_thumb(uint32_t item_id, int slot);

#ifdef __cplusplus
}
#endif
#endif /* PINSTANT_PIN_ENGINE_H */
