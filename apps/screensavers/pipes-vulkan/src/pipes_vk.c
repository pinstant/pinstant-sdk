/* SPDX-License-Identifier: MIT
 * Vulkan Pipes backend: two linear BGRA scanout images, GPU depth and vertex
 * buffers, real completion fences, direct OS HVS presentation. No readback.
 */
#define VK_NO_PROTOTYPES
#include <pinstant/pin.h>
#include <pinstant/pin_vulkan.h>
#include <pinstant/pin_threads.h>
#include <stdlib.h>
#include <string.h>
#include "pipes_vk.h"
#include "pipes_shaders.h"
#define FUNCTIONS(X) \
 X(CreateInstance) X(DestroyInstance) X(EnumeratePhysicalDevices) \
 X(GetPhysicalDeviceQueueFamilyProperties) X(GetPhysicalDeviceMemoryProperties) \
 X(CreateDevice) X(DestroyDevice) X(GetDeviceQueue) X(DeviceWaitIdle) \
 X(CreateImage) X(DestroyImage) X(GetImageMemoryRequirements) X(BindImageMemory) \
 X(GetImageSubresourceLayout) X(CreateImageView) X(DestroyImageView) \
 X(AllocateMemory) X(FreeMemory) X(MapMemory) X(UnmapMemory) \
 X(CreateBuffer) X(DestroyBuffer) X(GetBufferMemoryRequirements) X(BindBufferMemory) \
 X(CreateRenderPass) X(DestroyRenderPass) X(CreateFramebuffer) X(DestroyFramebuffer) \
 X(CreateShaderModule) X(DestroyShaderModule) X(CreatePipelineLayout) X(DestroyPipelineLayout) \
 X(CreateGraphicsPipelines) X(DestroyPipeline) X(CreateCommandPool) X(DestroyCommandPool) \
 X(AllocateCommandBuffers) X(ResetCommandPool) X(BeginCommandBuffer) X(EndCommandBuffer) \
 X(CmdBeginRenderPass) X(CmdEndRenderPass) X(CmdBindPipeline) X(CmdBindVertexBuffers) \
 X(CmdPushConstants) X(CmdDraw) X(CreateFence) X(DestroyFence) X(WaitForFences) \
 X(ResetFences) X(QueueSubmit) X(CreateSemaphore) X(DestroySemaphore)
#define DECL(name) static PFN_vk##name f##name;
FUNCTIONS(DECL)
#undef DECL
#define CHECK(call) do { VkResult r_=(call);if(r_!=VK_SUCCESS) pin_panic("Pipes Vulkan %s: %d",#call,r_); } while(0)
struct target { VkImage image;VkDeviceMemory memory;VkImageView view;VkFramebuffer framebuffer;VkSubresourceLayout layout; };
static struct {
    VkInstance instance;VkPhysicalDevice gpu;VkDevice device;VkQueue queue;
    uint32_t width,height,max_vertices,family,frame;
    struct target color[2],depth;
    VkBuffer vertices;VkDeviceMemory vertex_memory;void *mapped;
    VkRenderPass render;VkPipelineLayout layout;VkPipeline pipeline;
    VkCommandPool pool;VkCommandBuffer command;VkFence fence;VkSemaphore rendered;
} g;
static uint32_t memory_type(uint32_t bits,VkMemoryPropertyFlags flags) {
    VkPhysicalDeviceMemoryProperties p;fGetPhysicalDeviceMemoryProperties(g.gpu,&p);
    for(uint32_t i=0;i<p.memoryTypeCount;i++)
        if((bits&(1u<<i)) && (p.memoryTypes[i].propertyFlags&flags)==flags) return i;
    pin_panic("Pipes Vulkan: no memory type");return 0;
}
static VkDeviceMemory memory(VkMemoryRequirements r,VkMemoryPropertyFlags flags) {
    VkMemoryAllocateInfo a={.sType=VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
        .allocationSize=r.size,.memoryTypeIndex=memory_type(r.memoryTypeBits,flags)};
    VkDeviceMemory m;CHECK(fAllocateMemory(g.device,&a,NULL,&m));return m;
}
static void image(struct target *t,VkFormat format,VkImageTiling tiling,VkImageUsageFlags usage,VkImageAspectFlags aspect) {
    VkImageCreateInfo i={.sType=VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,.imageType=VK_IMAGE_TYPE_2D,
        .format=format,.extent={g.width,g.height,1},.mipLevels=1,.arrayLayers=1,
        .samples=VK_SAMPLE_COUNT_1_BIT,.tiling=tiling,.usage=usage,.sharingMode=VK_SHARING_MODE_EXCLUSIVE,
        .initialLayout=VK_IMAGE_LAYOUT_UNDEFINED};
    CHECK(fCreateImage(g.device,&i,NULL,&t->image));
    VkMemoryRequirements r;fGetImageMemoryRequirements(g.device,t->image,&r);
    t->memory=memory(r,VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    CHECK(fBindImageMemory(g.device,t->image,t->memory,0));
    VkImageViewCreateInfo v={.sType=VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,.image=t->image,
        .viewType=VK_IMAGE_VIEW_TYPE_2D,.format=format,.subresourceRange={aspect,0,1,0,1}};
    CHECK(fCreateImageView(g.device,&v,NULL,&t->view));
    if(tiling==VK_IMAGE_TILING_LINEAR) {
        VkImageSubresource sub={.aspectMask=aspect};
        fGetImageSubresourceLayout(g.device,t->image,&sub,&t->layout);
    }
}
static VkShaderModule shader(const uint32_t *code,size_t bytes) {
    VkShaderModuleCreateInfo c={.sType=VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,.codeSize=bytes,.pCode=code};
    VkShaderModule s;CHECK(fCreateShaderModule(g.device,&c,NULL,&s));return s;
}
void pipes_vk_init(uint32_t width,uint32_t height,uint32_t max_vertices) {
    memset(&g,0,sizeof(g));g.width=width;g.height=height;g.max_vertices=max_vertices;
    fCreateInstance=(PFN_vkCreateInstance)vkGetInstanceProcAddr(NULL,"vkCreateInstance");
    if(!fCreateInstance) pin_panic("Pipes Vulkan: instance entrypoint missing");
    VkApplicationInfo a={.sType=VK_STRUCTURE_TYPE_APPLICATION_INFO,.pApplicationName="Pipes Vulkan",.apiVersion=VK_API_VERSION_1_0};
    VkInstanceCreateInfo i={.sType=VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,.pApplicationInfo=&a};
    CHECK(fCreateInstance(&i,NULL,&g.instance));
#define LOAD(name) f##name=(PFN_vk##name)vkGetInstanceProcAddr(g.instance,"vk" #name);if(!f##name) pin_panic("Pipes Vulkan missing vk" #name);
    FUNCTIONS(LOAD)
#undef LOAD
    uint32_t count=1;CHECK(fEnumeratePhysicalDevices(g.instance,&count,&g.gpu));
    if(!count) pin_panic("Pipes Vulkan: no GPU");
    count=0;fGetPhysicalDeviceQueueFamilyProperties(g.gpu,&count,NULL);
    VkQueueFamilyProperties *families=calloc(count,sizeof(*families));if(!families) pin_panic("Pipes Vulkan: no queue memory");
    fGetPhysicalDeviceQueueFamilyProperties(g.gpu,&count,families);
    for(g.family=0;g.family<count;g.family++) if(families[g.family].queueFlags&VK_QUEUE_GRAPHICS_BIT) break;
    free(families);if(g.family==count) pin_panic("Pipes Vulkan: no graphics queue");
    float priority=1;
    VkDeviceQueueCreateInfo qi={.sType=VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,.queueFamilyIndex=g.family,.queueCount=1,.pQueuePriorities=&priority};
    VkDeviceCreateInfo di={.sType=VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,.queueCreateInfoCount=1,.pQueueCreateInfos=&qi};
    CHECK(fCreateDevice(g.gpu,&di,NULL,&g.device));fGetDeviceQueue(g.device,g.family,0,&g.queue);
#ifdef PIN_PIPES_HOST_TEST
    /* Headless host tests have no HVS scanout; use conventional optimal
     * render targets. Native linear scanout is accepted separately on Pi. */
    VkImageTiling color_tiling=VK_IMAGE_TILING_OPTIMAL;
#else
    VkImageTiling color_tiling=VK_IMAGE_TILING_LINEAR;
#endif
    image(&g.color[0],VK_FORMAT_B8G8R8A8_UNORM,color_tiling,VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT,VK_IMAGE_ASPECT_COLOR_BIT);
    image(&g.color[1],VK_FORMAT_B8G8R8A8_UNORM,color_tiling,VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT,VK_IMAGE_ASPECT_COLOR_BIT);
    image(&g.depth,VK_FORMAT_D32_SFLOAT,VK_IMAGE_TILING_OPTIMAL,VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT,VK_IMAGE_ASPECT_DEPTH_BIT);
    VkBufferCreateInfo bi={.sType=VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,.size=(VkDeviceSize)max_vertices*16,
        .usage=VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,.sharingMode=VK_SHARING_MODE_EXCLUSIVE};
    CHECK(fCreateBuffer(g.device,&bi,NULL,&g.vertices));
    VkMemoryRequirements r;fGetBufferMemoryRequirements(g.device,g.vertices,&r);
    g.vertex_memory=memory(r,VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    CHECK(fBindBufferMemory(g.device,g.vertices,g.vertex_memory,0));
    CHECK(fMapMemory(g.device,g.vertex_memory,0,VK_WHOLE_SIZE,0,&g.mapped));
    VkAttachmentDescription attachments[2]={
        {.format=VK_FORMAT_B8G8R8A8_UNORM,.samples=VK_SAMPLE_COUNT_1_BIT,.loadOp=VK_ATTACHMENT_LOAD_OP_CLEAR,
         .storeOp=VK_ATTACHMENT_STORE_OP_STORE,.stencilLoadOp=VK_ATTACHMENT_LOAD_OP_DONT_CARE,.stencilStoreOp=VK_ATTACHMENT_STORE_OP_DONT_CARE,
         .initialLayout=VK_IMAGE_LAYOUT_UNDEFINED,.finalLayout=VK_IMAGE_LAYOUT_GENERAL},
        {.format=VK_FORMAT_D32_SFLOAT,.samples=VK_SAMPLE_COUNT_1_BIT,.loadOp=VK_ATTACHMENT_LOAD_OP_CLEAR,
         .storeOp=VK_ATTACHMENT_STORE_OP_DONT_CARE,.stencilLoadOp=VK_ATTACHMENT_LOAD_OP_DONT_CARE,.stencilStoreOp=VK_ATTACHMENT_STORE_OP_DONT_CARE,
         .initialLayout=VK_IMAGE_LAYOUT_UNDEFINED,.finalLayout=VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL}};
    VkAttachmentReference color={0,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL},depth={1,VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
    VkSubpassDescription sub={.pipelineBindPoint=VK_PIPELINE_BIND_POINT_GRAPHICS,.colorAttachmentCount=1,.pColorAttachments=&color,.pDepthStencilAttachment=&depth};
    VkSubpassDependency dep={.srcSubpass=VK_SUBPASS_EXTERNAL,.dstSubpass=0,
        .srcStageMask=VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
        .dstStageMask=VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT|VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT,
        .dstAccessMask=VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT|VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT};
    VkRenderPassCreateInfo rp={.sType=VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO,.attachmentCount=2,.pAttachments=attachments,
        .subpassCount=1,.pSubpasses=&sub,.dependencyCount=1,.pDependencies=&dep};
    CHECK(fCreateRenderPass(g.device,&rp,NULL,&g.render));
    for(unsigned n=0;n<2;n++) {
        VkImageView views[2]={g.color[n].view,g.depth.view};
        VkFramebufferCreateInfo f={.sType=VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO,.renderPass=g.render,
            .attachmentCount=2,.pAttachments=views,.width=width,.height=height,.layers=1};
        CHECK(fCreateFramebuffer(g.device,&f,NULL,&g.color[n].framebuffer));
    }
    VkShaderModule vert=shader(pipes_vert_spv,sizeof(pipes_vert_spv)),frag=shader(pipes_frag_spv,sizeof(pipes_frag_spv));
    VkPipelineShaderStageCreateInfo stages[2]={
        {.sType=VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,.stage=VK_SHADER_STAGE_VERTEX_BIT,.module=vert,.pName="main"},
        {.sType=VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,.stage=VK_SHADER_STAGE_FRAGMENT_BIT,.module=frag,.pName="main"}};
    VkVertexInputBindingDescription binding={0,16,VK_VERTEX_INPUT_RATE_VERTEX};
    VkVertexInputAttributeDescription attributes[2]={{0,0,VK_FORMAT_R32G32B32_SFLOAT,0},{1,0,VK_FORMAT_R8G8B8A8_UNORM,12}};
    VkPipelineVertexInputStateCreateInfo vi={.sType=VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,
        .vertexBindingDescriptionCount=1,.pVertexBindingDescriptions=&binding,.vertexAttributeDescriptionCount=2,.pVertexAttributeDescriptions=attributes};
    VkPipelineInputAssemblyStateCreateInfo ia={.sType=VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,.topology=VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST};
    VkViewport viewport={0,0,(float)width,(float)height,0,1};VkRect2D scissor={{0,0},{width,height}};
    VkPipelineViewportStateCreateInfo vp={.sType=VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,.viewportCount=1,.pViewports=&viewport,.scissorCount=1,.pScissors=&scissor};
    VkPipelineRasterizationStateCreateInfo raster={.sType=VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
        .polygonMode=VK_POLYGON_MODE_FILL,.cullMode=VK_CULL_MODE_NONE,.frontFace=VK_FRONT_FACE_COUNTER_CLOCKWISE,.lineWidth=1};
    VkPipelineMultisampleStateCreateInfo ms={.sType=VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,.rasterizationSamples=VK_SAMPLE_COUNT_1_BIT};
    VkPipelineDepthStencilStateCreateInfo ds={.sType=VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO,
        .depthTestEnable=VK_TRUE,.depthWriteEnable=VK_TRUE,.depthCompareOp=VK_COMPARE_OP_LESS_OR_EQUAL};
    VkPipelineColorBlendAttachmentState ba={.colorWriteMask=15};
    VkPipelineColorBlendStateCreateInfo blend={.sType=VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,.attachmentCount=1,.pAttachments=&ba};
    VkPushConstantRange push={VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT,0,68};
    VkPipelineLayoutCreateInfo pl={.sType=VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,.pushConstantRangeCount=1,.pPushConstantRanges=&push};
    CHECK(fCreatePipelineLayout(g.device,&pl,NULL,&g.layout));
    VkGraphicsPipelineCreateInfo pi={.sType=VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,.stageCount=2,.pStages=stages,
        .pVertexInputState=&vi,.pInputAssemblyState=&ia,.pViewportState=&vp,.pRasterizationState=&raster,
        .pMultisampleState=&ms,.pDepthStencilState=&ds,.pColorBlendState=&blend,.layout=g.layout,.renderPass=g.render};
    CHECK(fCreateGraphicsPipelines(g.device,VK_NULL_HANDLE,1,&pi,NULL,&g.pipeline));
    fDestroyShaderModule(g.device,vert,NULL);fDestroyShaderModule(g.device,frag,NULL);
    VkCommandPoolCreateInfo cp={.sType=VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,.queueFamilyIndex=g.family};
    CHECK(fCreateCommandPool(g.device,&cp,NULL,&g.pool));
    VkCommandBufferAllocateInfo ca={.sType=VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,.commandPool=g.pool,.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY,.commandBufferCount=1};
    CHECK(fAllocateCommandBuffers(g.device,&ca,&g.command));
    VkFenceCreateInfo fc={.sType=VK_STRUCTURE_TYPE_FENCE_CREATE_INFO,.flags=VK_FENCE_CREATE_SIGNALED_BIT};
    CHECK(fCreateFence(g.device,&fc,NULL,&g.fence));
    VkSemaphoreCreateInfo sc={.sType=VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    CHECK(fCreateSemaphore(g.device,&sc,NULL,&g.rendered));
    pin_log("PIPES_VK initialized %ux%u; direct GPU scanout",width,height);
}
void pipes_vk_draw(const void *finished,uint32_t count,const void *live,uint32_t live_count,const float matrix[16],float opacity) {
    if(count>g.max_vertices || live_count>g.max_vertices-count) pin_panic("Pipes Vulkan: vertex capacity");
    CHECK(fWaitForFences(g.device,1,&g.fence,VK_TRUE,UINT64_C(5000000000)));
    memcpy(g.mapped,finished,(size_t)count*16);
    memcpy((unsigned char *)g.mapped+(size_t)count*16,live,(size_t)live_count*16);
    CHECK(fResetFences(g.device,1,&g.fence));CHECK(fResetCommandPool(g.device,g.pool,0));
    VkCommandBufferBeginInfo begin={.sType=VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,.flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
    CHECK(fBeginCommandBuffer(g.command,&begin));
    unsigned back=g.frame&1;
    VkClearValue clear[2]={{{{13.f/255,11.f/255,16.f/255,1}}},{.depthStencil={1,0}}};
    VkRenderPassBeginInfo rp={.sType=VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,.renderPass=g.render,
        .framebuffer=g.color[back].framebuffer,.renderArea={{0,0},{g.width,g.height}},.clearValueCount=2,.pClearValues=clear};
    fCmdBeginRenderPass(g.command,&rp,VK_SUBPASS_CONTENTS_INLINE);
    fCmdBindPipeline(g.command,VK_PIPELINE_BIND_POINT_GRAPHICS,g.pipeline);
    VkDeviceSize zero=0;fCmdBindVertexBuffers(g.command,0,1,&g.vertices,&zero);
    float push[17];memcpy(push,matrix,64);push[16]=opacity;
    fCmdPushConstants(g.command,g.layout,VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT,0,sizeof(push),push);
    if(count+live_count) fCmdDraw(g.command,count+live_count,1,0,0);
    fCmdEndRenderPass(g.command);CHECK(fEndCommandBuffer(g.command));
    VkPipelineStageFlags stage=VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
    VkSubmitInfo submit[2]={
        {.sType=VK_STRUCTURE_TYPE_SUBMIT_INFO,.commandBufferCount=1,.pCommandBuffers=&g.command,
         .signalSemaphoreCount=1,.pSignalSemaphores=&g.rendered},
        {.sType=VK_STRUCTURE_TYPE_SUBMIT_INFO,.waitSemaphoreCount=1,.pWaitSemaphores=&g.rendered,.pWaitDstStageMask=&stage}};
#ifndef PIN_PIPES_HOST_TEST
    extern uint64_t pinstant_v3d_completed_jobs(void);
    const struct pin_threads_api *threads=(const void *)pin_boot_info()->get_abi(PIN_THREADS_ABI,sizeof(*threads));
    uint64_t before=pinstant_v3d_completed_jobs();
#endif
    CHECK(fQueueSubmit(g.queue,2,submit,g.fence));
#ifndef PIN_PIPES_HOST_TEST
    if(!g.frame) {
        /* No main pump, yield, wait or ordinary ABI calls in this loop. The
         * submission worker and OS core must independently finish real work. */
        uint64_t start=threads->clock_us();
        volatile unsigned spins=0;
        while(pinstant_v3d_completed_jobs()==before && threads->clock_us()-start<2000000)spins++;
        if(pinstant_v3d_completed_jobs()==before)pin_panic("Pipes Vulkan: worker GPU needs main pump");
        pin_log("PIPES_VK independent GPU progress PASS; CPU spins %u",spins);
    }
#endif
    int r=pin_vk_present(g.device,g.fence,g.color[back].memory,g.color[back].layout.offset,g.width,g.height,(uint32_t)g.color[back].layout.rowPitch);
    if(r) pin_panic("Pipes Vulkan present: %d",r);
    g.frame++;
    if(g.frame==1 || !(g.frame%120)) pin_log("PIPES_VK frame %u vertices %u",g.frame,count+live_count);
}
void pipes_vk_finish(void) {
    if(!g.device) return;
    CHECK(fDeviceWaitIdle(g.device));
    pin_abi()->display_commit(NULL,0,PIN_COMMIT_WAIT);
    fUnmapMemory(g.device,g.vertex_memory);fDestroyBuffer(g.device,g.vertices,NULL);fFreeMemory(g.device,g.vertex_memory,NULL);
    fDestroySemaphore(g.device,g.rendered,NULL);
    fDestroyFence(g.device,g.fence,NULL);fDestroyCommandPool(g.device,g.pool,NULL);
    fDestroyPipeline(g.device,g.pipeline,NULL);fDestroyPipelineLayout(g.device,g.layout,NULL);
    for(unsigned n=0;n<2;n++) fDestroyFramebuffer(g.device,g.color[n].framebuffer,NULL);
    fDestroyRenderPass(g.device,g.render,NULL);
    for(unsigned n=0;n<3;n++) {
        struct target *t=n<2 ? &g.color[n] : &g.depth;
        fDestroyImageView(g.device,t->view,NULL);fDestroyImage(g.device,t->image,NULL);fFreeMemory(g.device,t->memory,NULL);
    }
    fDestroyDevice(g.device,NULL);fDestroyInstance(g.instance,NULL);
    pin_log("PIPES_VK clean exit after %u frames",g.frame);memset(&g,0,sizeof(g));
}
