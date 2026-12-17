// SPDX-License-Identifier: MIT
// Single-window Pinstant frontend for Mesa's OpenGL state tracker.
#include <pinstant/pin.h>
#include <pgl/pgl_gles.h>
#include "state_tracker/st_context.h"
#include "glapi/glapi/glapi.h"
#include "util/u_inlines.h"
#include "v3d_context.h"
#include "v3d_resource.h"
#include "v3d_bufmgr.h"
#include "transport.h"

static struct {
   struct pipe_frontend_screen frontend;
   struct pipe_frontend_drawable window;
   struct st_visual visual;
   struct st_context *st;
   struct pipe_resource *colors[2], *depth;
   unsigned back;
   bool current, presented;
} es;

/* Double buffering only. The display changes on explicit swap. */
static bool flush_front(struct st_context *st, struct pipe_frontend_drawable *d,
                        enum st_attachment_type att)
{
   return false;
}

static bool validate(struct st_context *st, struct pipe_frontend_drawable *drawable,
                     const enum st_attachment_type *atts, unsigned count,
                     struct pipe_resource **out, struct pipe_resource **resolve)
{
   for (unsigned i = 0; i < count; ++i) {
      switch (atts[i]) {
      case ST_ATTACHMENT_BACK_LEFT: pipe_resource_reference(&out[i], es.colors[es.back]); break;
      case ST_ATTACHMENT_FRONT_LEFT: pipe_resource_reference(&out[i], es.colors[es.back ^ 1]); break;
      case ST_ATTACHMENT_DEPTH_STENCIL: pipe_resource_reference(&out[i], es.depth); break;
      default: break;
      }
   }
   return true;
}

static struct pipe_resource *attachment(int w, int h, enum pipe_format fmt, unsigned bind)
{
   struct pipe_resource desc = {
      .target = PIPE_TEXTURE_2D, .format = fmt, .bind = bind,
      .width0 = w, .height0 = h, .depth0 = 1, .array_size = 1
   };
   struct pipe_screen *screen = es.frontend.screen;
   return screen->resource_create(screen, &desc);
}

int pgl_es_init(int w, int h)
{
   if (es.frontend.screen || w < 1 || h < 1 || w > 4096 || h > 4096)
      return PIN_E_INVAL;
   int result = pgl_transport_init();
   if (result < 0) return result;
   struct pipe_screen_config config = {0};
   es.frontend.screen = v3d_screen_create(PGL_DEVICE_FD, &config, NULL);
   if (!es.frontend.screen) goto fail;
   es.visual = (struct st_visual){
      .buffer_mask = ST_ATTACHMENT_BACK_LEFT_MASK | ST_ATTACHMENT_DEPTH_STENCIL_MASK,
      .color_format = PIPE_FORMAT_B8G8R8A8_UNORM,
      .depth_stencil_format = PIPE_FORMAT_S8_UINT_Z24_UNORM
   };
   es.window = (struct pipe_frontend_drawable){
      .ID = 1, .stamp = 1, .fscreen = &es.frontend, .visual = &es.visual,
      .validate = validate, .flush_front = flush_front
   };
   struct st_context_attribs attrs = {
      .profile = API_OPENGLES2, .major = 2, .minor = 0, .visual = es.visual
   };
   enum st_context_error error;
   es.st = st_api_create_context(&es.frontend, &attrs, &error, NULL);
   if (!es.st) {
      pin_log("pgl-gles: context error %d", error);
      goto fail;
   }
   for (int i = 0; i < 2; ++i) {
      pgl_scanout_allocating = true;
      es.colors[i] = attachment(w, h, es.visual.color_format,
            PIPE_BIND_RENDER_TARGET | PIPE_BIND_LINEAR | PIPE_BIND_SCANOUT);
      pgl_scanout_allocating = false;
      if (!es.colors[i] || v3d_resource(es.colors[i])->tiled) goto fail;
   }
   es.depth = attachment(w, h, es.visual.depth_stencil_format, PIPE_BIND_DEPTH_STENCIL);
   if (!es.depth || !st_api_make_current(es.st, &es.window, &es.window)) goto fail;
   es.current = true;
   return 0;
fail:
   pgl_es_shutdown();
   return PIN_E_IO;
}

int pgl_es_swap_buffers(void)
{
   if (!es.current) return PIN_E_INVAL;
   /* Submit all rendering before waiting for the displayed buffer. */
   st_context_flush(es.st, 0, NULL, NULL, NULL);
   struct v3d_resource *color = v3d_resource(es.colors[es.back]);
   int rc = pgl_transport_finish();
   if (rc < 0) return rc;
   struct pin_plane plane = {
      .bo_handle = color->bo->handle, .format = PIN_FMT_XRGB8888,
      .pitch = color->slices[0].stride, .src_w = color->base.width0,
      .src_h = color->base.height0, .alpha = 255, .filter = PIN_FILTER_DEFAULT
   };
   rc = pin_abi()->display_commit(&plane, 1, PIN_COMMIT_WAIT);
   if (rc < 0) return rc;
   es.presented = true;
   es.back ^= 1;
   es.window.stamp++;
   st_context_invalidate_state(es.st, ST_INVALIDATE_FB_STATE);
   return 0;
}

void pgl_es_shutdown(void)
{
   if (!es.frontend.screen) return;
   if (es.current) {
      st_context_flush(es.st, 0, NULL, NULL, NULL);
      pgl_transport_finish();
      st_api_make_current(NULL, NULL, NULL);
   }
   if (es.presented) pin_abi()->display_commit(NULL, 0, PIN_COMMIT_WAIT);
   if (es.st) {
      st_api_destroy_drawable(&es.window);
      st_destroy_context(es.st);
   }
   pipe_resource_reference(&es.colors[0], NULL);
   pipe_resource_reference(&es.colors[1], NULL);
   pipe_resource_reference(&es.depth, NULL);
   if (es.frontend.st_screen) st_screen_destroy(&es.frontend);
   es.frontend.screen->destroy(es.frontend.screen);
   memset(&es, 0, sizeof es);
}

pgl_es_proc pgl_es_get_proc_address(const char *name)
{
   return name && es.current ? _mesa_glapi_get_proc_address(name) : NULL;
}
