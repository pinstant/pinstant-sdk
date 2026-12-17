/*
 * pgl/pgl.h - pgl control functions (the GL calls themselves are in
 * <GL/gl.h>). pgl is a small OpenGL 1.1 subset drawn by the V3D GPU; see
 * docs/graphics-pgl.md for what is supported.
 *
 *     pgl_init(1280, 720);        // render size; the HVS scales it to the screen
 *     for (;;) { ...GL calls...; pgl_swap(); }   // pgl_swap presents (vsync)
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 The Pinstant SDK authors
 */
#ifndef PGL_PGL_H
#define PGL_PGL_H
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

void pgl_init(int width, int height);   /* allocates GPU buffers; logs on failure */
/* Render smaller than pgl_init's size without changing anything the game
 * sees: viewports, coordinates, pgl_width()/pgl_height() and every texture
 * stay as they are; the frame is drawn into w x h pixels of the same buffers
 * and the display scales it. For a game shown small (PIN_EV_VIEW_CHANGED:
 * pgl_render_size(ev.value, ev.value2); PIN_EV_FOREGROUNDED:
 * pgl_render_size(0, 0)). Takes effect at the next frame. 0 = ok, -1 = larger
 * than pgl_init's size or under 16 pixels. Not for frames that use effects
 * (pgl_fx): they are sized for the full frame. */
#define PGL_HAS_RENDER_SIZE 1
int pgl_render_size(int w, int h);      /* 0, 0 = the full size again */
void pgl_swap(void);                    /* end of frame: submit, wait, present at vsync */
/* The last frame's work in milliseconds: CPU recording + GPU time, without the
 * wait for vsync. What pin_dynres_end_frame(..., PIN_DYNRES_WORK_TIME) wants
 * (docs/dynamic-resolution.md). */
#define PGL_HAS_FRAME_MS 1
float pgl_frame_ms(void);
void pgl_shutdown(void);                /* free all textures + GPU memory */
int  pgl_width(void);
int  pgl_height(void);

struct pgl_stats { unsigned draws, verts, flushes_state, frames, dropped; };
extern struct pgl_stats pgl_stats;
/* One line of GPU stats, refreshed every frame: gpu/cpu ms, draws, pool. */
extern char pgl_hud[160];
/* Called with each finished frame (XRGB8888, non-cacheable GPU memory)
 * just before it is shown: draw an overlay (FPS counter...) here. */
extern void (*pgl_present_hook)(void *pixels, int w, int h, int pitch);
/* Scaling filter for the frame plane: PIN_FILTER_* (pin_abi.h). */
extern int pgl_filter;
/* Nonzero: the frame plane is committed with per-pixel alpha (straight, not
 * premultiplied), so what lies under it shows where the frame's alpha is
 * below 1. Default 0: opaque. Ordinary blending leaves the frame's alpha
 * anywhere; write it deliberately (glColorMask) before pgl_swap. A shell
 * uses this over the kernel's live view (pin_live_view.h). */
#define PGL_HAS_PLANE_ALPHA 1
extern int pgl_plane_alpha;

/* Resolve into a dedicated, GPU-only name (linear, clamp-to-edge).
 * Alternate names. Return 1 keeps the previous name, 0 selects this one.
 * Delete and recreate both on resize. No partial CPU updates or mipmaps. */
struct pin_live_surface_api;
int pgl_live_texture(unsigned texture, const struct pin_live_surface_api *api,
                     unsigned w, unsigned h, unsigned radius, uint64_t *serial);

#ifdef __cplusplus
}
#endif
#endif
