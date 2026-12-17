/* SPDX-License-Identifier: MIT */
#ifndef PGL_VK_H
#define PGL_VK_H
#include <pinstant/pin_vulkan.h>
#ifdef __cplusplus
extern "C" {
#endif
/* Wait for the producing fence, then expose a V3DV optimal-tiled, single
 * layer, single mip, single sample R8G8B8A8_UNORM image as an opaque pgl
 * texture. Bind the image at offset zero in its own allocation. Publish
 * before drawing, once per new frame, with an unused texture name on the
 * first call. The image, allocation and extent stay fixed until deletion.
 * The caller retains ownership. After pgl_swap has submitted the last draw,
 * delete the texture before freeing its Vulkan image and allocation. */
int pgl_vk_texture(unsigned texture, VkDevice device, VkFence fence,
                   VkDeviceMemory memory, unsigned w, unsigned h, int nearest);
#ifdef __cplusplus
}
#endif
#endif
