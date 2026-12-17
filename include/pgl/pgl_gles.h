// SPDX-License-Identifier: MIT
#ifndef PINSTANT_PGL_GLES_H
#define PINSTANT_PGL_GLES_H
#ifdef __cplusplus
extern "C" {
#endif
/* One current GLES context on the calling Pinstant main thread. Use
 * <GLES2/gl2.h> for the standard entry points. 0 success, <0 PIN_E_*.
 * The framebuffer has RGBA8 colour and depth24/stencil8. */
int pgl_es_init(int width, int height);
int pgl_es_swap_buffers(void);
void pgl_es_shutdown(void);
typedef void (*pgl_es_proc)(void);
pgl_es_proc pgl_es_get_proc_address(const char *name);
#ifdef __cplusplus
}
#endif
#endif
