// {title} - a Pinstant game (3D template, Vulkan). Build: pin build; package: pin package.
// Vulkan on Pinstant (docs/vulkan.md) needs an OS with the Vulkan GPU interface.
//
// This draws nothing but a slowly changing clear colour: instance, surface, device, swapchain,
// one render pass, then acquire / record / submit / present every frame. Add pipelines from there.
// Vulkan functions are looked up at run time (VK_NO_PROTOTYPES): add the ones you need to VK_FUNCS.
#define VK_NO_PROTOTYPES
#include <pinstant/pin.h>
#include <pinstant/pin_vulkan.h>
#include <vulkan/vulkan.h>
#include <math.h>

#define VK_FUNCS(X) \
    X(CreateDevice) X(EnumeratePhysicalDevices) X(GetPhysicalDeviceQueueFamilyProperties) \
    X(GetPhysicalDeviceSurfaceSupportKHR) X(GetPhysicalDeviceSurfaceCapabilitiesKHR) \
    X(GetDeviceQueue) X(CreateSwapchainKHR) X(GetSwapchainImagesKHR) X(CreateImageView) \
    X(CreateRenderPass) X(CreateFramebuffer) X(CreateCommandPool) X(AllocateCommandBuffers) \
    X(CreateSemaphore) X(CreateFence) X(WaitForFences) X(ResetFences) X(AcquireNextImageKHR) \
    X(ResetCommandBuffer) X(BeginCommandBuffer) X(CmdBeginRenderPass) X(CmdEndRenderPass) \
    X(EndCommandBuffer) X(QueueSubmit) X(QueuePresentKHR) X(DeviceWaitIdle) \
    X(DestroyFence) X(DestroySemaphore) X(DestroyCommandPool) X(DestroyFramebuffer) \
    X(DestroyRenderPass) X(DestroyImageView) X(DestroySwapchainKHR) X(DestroyDevice) \
    X(DestroySurfaceKHR) X(DestroyInstance)
#define X(name) static PFN_vk##name vk##name;
VK_FUNCS(X)
#undef X

#define WIDTH 1280
#define HEIGHT 720
#define MAX_IMAGES 8   // FIFO chains have 2-3 images, MAILBOX chains 5
#define OK(call) do { VkResult r_ = (call); if (r_ != VK_SUCCESS) { pin_log("Vulkan: %s failed: %d", #call, (int)r_); return 1; } } while (0)

int pin_main(int argc, char **argv)
{
    (void)argc; (void)argv;
    PFN_vkCreateInstance create_instance = (PFN_vkCreateInstance)vkGetInstanceProcAddr(NULL, "vkCreateInstance");
    const char *instance_ext = VK_KHR_SURFACE_EXTENSION_NAME, *device_ext = VK_KHR_SWAPCHAIN_EXTENSION_NAME;
    VkApplicationInfo app = {.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO, .pApplicationName = "{title}",
                             .apiVersion = VK_API_VERSION_1_0};
    VkInstanceCreateInfo ici = {.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, .pApplicationInfo = &app,
                                .enabledExtensionCount = 1, .ppEnabledExtensionNames = &instance_ext};
    VkInstance instance;
    OK(create_instance(&ici, NULL, &instance));
#define X(name) vk##name = (PFN_vk##name)vkGetInstanceProcAddr(instance, "vk" #name);
    VK_FUNCS(X)
#undef X

    uint32_t n = 1;
    VkPhysicalDevice gpu;
    VkResult found = vkEnumeratePhysicalDevices(instance, &n, &gpu);
    if ((found != VK_SUCCESS && found != VK_INCOMPLETE) || !n) { pin_log("Vulkan: no GPU"); return 1; }
    VkQueueFamilyProperties families[8];
    uint32_t family_count = 8, family = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(gpu, &family_count, families);
    while (family < family_count && !(families[family].queueFlags & VK_QUEUE_GRAPHICS_BIT)) family++;
    if (family == family_count) { pin_log("Vulkan: no graphics queue"); return 1; }

    VkSurfaceKHR surface;
    OK(pin_vk_create_surface(instance, WIDTH, HEIGHT, &surface));   // one fullscreen surface, scaled to the display
    VkBool32 presentable = VK_FALSE;
    OK(vkGetPhysicalDeviceSurfaceSupportKHR(gpu, family, surface, &presentable));
    VkSurfaceCapabilitiesKHR caps;
    OK(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(gpu, surface, &caps));
    if (!presentable) { pin_log("Vulkan: surface not presentable"); return 1; }

    float priority = 1;
    VkDeviceQueueCreateInfo qci = {.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, .queueFamilyIndex = family,
                                   .queueCount = 1, .pQueuePriorities = &priority};
    VkDeviceCreateInfo dci = {.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, .queueCreateInfoCount = 1,
                              .pQueueCreateInfos = &qci, .enabledExtensionCount = 1,
                              .ppEnabledExtensionNames = &device_ext};
    VkDevice device;
    OK(vkCreateDevice(gpu, &dci, NULL, &device));
    VkQueue queue;
    vkGetDeviceQueue(device, family, 0, &queue);

    // FIFO shows every frame in order at the display rate. VK_PRESENT_MODE_MAILBOX_KHR is also
    // offered: it never blocks on the display and shows only the newest finished frame.
    const VkFormat format = VK_FORMAT_B8G8R8A8_UNORM;
    VkSwapchainCreateInfoKHR sci = {
        .sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR, .surface = surface, .minImageCount = 2,
        .imageFormat = format, .imageColorSpace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR,
        .imageExtent = {WIDTH, HEIGHT}, .imageArrayLayers = 1, .imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT,
        .imageSharingMode = VK_SHARING_MODE_EXCLUSIVE, .preTransform = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR,
        .compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR, .presentMode = VK_PRESENT_MODE_FIFO_KHR,
        .clipped = VK_TRUE};
    VkSwapchainKHR swapchain;
    OK(vkCreateSwapchainKHR(device, &sci, NULL, &swapchain));
    VkImage images[MAX_IMAGES];
    uint32_t image_count = MAX_IMAGES;
    VkResult got = vkGetSwapchainImagesKHR(device, swapchain, &image_count, images);
    if (got != VK_SUCCESS && got != VK_INCOMPLETE) { pin_log("Vulkan: no swapchain images: %d", (int)got); return 1; }

    VkAttachmentDescription color = {
        .format = format, .samples = VK_SAMPLE_COUNT_1_BIT, .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
        .storeOp = VK_ATTACHMENT_STORE_OP_STORE, .stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
        .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE, .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
        .finalLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR};
    VkAttachmentReference color_ref = {0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    VkSubpassDescription subpass = {.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS,
                                    .colorAttachmentCount = 1, .pColorAttachments = &color_ref};
    VkRenderPassCreateInfo rpci = {.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO, .attachmentCount = 1,
                                   .pAttachments = &color, .subpassCount = 1, .pSubpasses = &subpass};
    VkRenderPass pass;
    OK(vkCreateRenderPass(device, &rpci, NULL, &pass));
    VkImageView views[MAX_IMAGES];
    VkFramebuffer framebuffers[MAX_IMAGES];
    for (uint32_t i = 0; i < image_count; i++) {
        VkImageViewCreateInfo vci = {.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = images[i],
                                     .viewType = VK_IMAGE_VIEW_TYPE_2D, .format = format,
                                     .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
        OK(vkCreateImageView(device, &vci, NULL, &views[i]));
        VkFramebufferCreateInfo fci = {.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO, .renderPass = pass,
                                       .attachmentCount = 1, .pAttachments = &views[i],
                                       .width = WIDTH, .height = HEIGHT, .layers = 1};
        OK(vkCreateFramebuffer(device, &fci, NULL, &framebuffers[i]));
    }

    VkCommandPoolCreateInfo pci = {.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
                                   .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT, .queueFamilyIndex = family};
    VkCommandPool pool;
    OK(vkCreateCommandPool(device, &pci, NULL, &pool));
    VkCommandBufferAllocateInfo cai = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool = pool,
                                       .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY, .commandBufferCount = 1};
    VkCommandBuffer cmd;
    OK(vkAllocateCommandBuffers(device, &cai, &cmd));
    VkSemaphoreCreateInfo semaphore_info = {.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    VkSemaphore acquired, rendered;
    OK(vkCreateSemaphore(device, &semaphore_info, NULL, &acquired));
    OK(vkCreateSemaphore(device, &semaphore_info, NULL, &rendered));
    VkFenceCreateInfo fence_info = {.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO, .flags = VK_FENCE_CREATE_SIGNALED_BIT};
    VkFence fence;
    OK(vkCreateFence(device, &fence_info, NULL, &fence));

    float t = 0;
    while (!pin_quit_requested()) {
        pin_input_update();
        if (pin_key_pressed(PIN_KEY_ESCAPE)) break;
        OK(vkWaitForFences(device, 1, &fence, VK_TRUE, UINT64_MAX));   // the previous frame's GPU work
        uint32_t index;
        OK(vkAcquireNextImageKHR(device, swapchain, UINT64_MAX, acquired, VK_NULL_HANDLE, &index));
        t += 0.02f;
        VkClearValue clear = {.color = {.float32 = {0.5f + 0.5f * sinf(t), 0.5f + 0.5f * sinf(t + 2.1f),
                                                    0.5f + 0.5f * sinf(t + 4.2f), 1}}};
        VkCommandBufferBeginInfo begin = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
                                          .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
        OK(vkResetCommandBuffer(cmd, 0));
        OK(vkBeginCommandBuffer(cmd, &begin));
        VkRenderPassBeginInfo rp = {.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, .renderPass = pass,
                                    .framebuffer = framebuffers[index], .renderArea = {{0, 0}, {WIDTH, HEIGHT}},
                                    .clearValueCount = 1, .pClearValues = &clear};
        vkCmdBeginRenderPass(cmd, &rp, VK_SUBPASS_CONTENTS_INLINE);
        // bind a pipeline and draw here
        vkCmdEndRenderPass(cmd);
        OK(vkEndCommandBuffer(cmd));
        OK(vkResetFences(device, 1, &fence));
        VkPipelineStageFlags wait_stage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        VkSubmitInfo submit = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .waitSemaphoreCount = 1,
                               .pWaitSemaphores = &acquired, .pWaitDstStageMask = &wait_stage,
                               .commandBufferCount = 1, .pCommandBuffers = &cmd,
                               .signalSemaphoreCount = 1, .pSignalSemaphores = &rendered};
        OK(vkQueueSubmit(queue, 1, &submit, fence));
        VkPresentInfoKHR present = {.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR, .waitSemaphoreCount = 1,
                                    .pWaitSemaphores = &rendered, .swapchainCount = 1,
                                    .pSwapchains = &swapchain, .pImageIndices = &index};
        OK(vkQueuePresentKHR(queue, &present));
    }

    vkDeviceWaitIdle(device);
    vkDestroyFence(device, fence, NULL);
    vkDestroySemaphore(device, rendered, NULL);
    vkDestroySemaphore(device, acquired, NULL);
    vkDestroyCommandPool(device, pool, NULL);
    for (uint32_t i = 0; i < image_count; i++) {
        vkDestroyFramebuffer(device, framebuffers[i], NULL);
        vkDestroyImageView(device, views[i], NULL);
    }
    vkDestroyRenderPass(device, pass, NULL);
    vkDestroySwapchainKHR(device, swapchain, NULL);
    vkDestroyDevice(device, NULL);
    vkDestroySurfaceKHR(instance, surface, NULL);
    vkDestroyInstance(instance, NULL);
    return 0;
}
