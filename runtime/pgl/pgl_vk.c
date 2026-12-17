/* Separate archive member so ordinary pgl clients need no Vulkan library.
 * SPDX-License-Identifier: MIT */
#define VK_NO_PROTOTYPES
#include <pinstant/pin.h>
#include <pgl/pgl_vk.h>
#include "pgl_backend.h"

/* The same driver fence/BO lookup as pin_vk_present, without a display commit. */
extern int pinstant_vk_scanout(VkDevice, VkFence, VkDeviceMemory, uint32_t *);

int pgl_vk_texture(unsigned texture, VkDevice device, VkFence fence,
                   VkDeviceMemory memory, unsigned w, unsigned h, int nearest)
{
    uint32_t handle;
    struct pin_bo bo;
    int r = pinstant_vk_scanout(device, fence, memory, &handle);
    if (r) return r;
    r = pin_abi()->gpu_bo_info(handle, &bo);
    if (r) return r;
    struct pgl_tex *t = pgl_external_texture(texture);
    return t ? pglb_import_rgba(t, bo.offset, bo.size, w, h, nearest) : -1;
}
