/* SPDX-License-Identifier: MIT */
#define VK_NO_PROTOTYPES
#include <assert.h>
#include <setjmp.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stddef.h>
#include <pinstant/pin.h>
#include <pinstant/pin_thread_libc.h>
#include <pinstant/pin_vulkan.h>
void pin___pin_platform_init(void);
int pin_pin_vk_present(VkDevice,VkFence,VkDeviceMemory,VkDeviceSize,uint32_t,uint32_t,uint32_t);
static unsigned context,initialized,waited,commits,infos,surfaces,resizes;
static int fence_error;
static uint32_t current(void) { return context; }
static int64_t gpu_submit(const struct pin_v3d_submit_cl *s) { (void)s;return 1; }
static int gpu_poll(int64_t f) { (void)f;return 0; }
static struct pin_threads_api threads={.abi_major=PIN_THREADS_ABI,.abi_minor=5,.size=sizeof(threads),.context_index=current,.gpu_submit_cl=gpu_submit,.gpu_poll=gpu_poll};
static unsigned old_kernel,requests;
static const struct pin_abi *get_abi(uint32_t major,uint32_t size) {
    if(major==PIN_LOADING_ABI){assert(size==sizeof(struct pin_loading_api));return NULL;}
    assert(major==PIN_THREADS_ABI);requests++;
    if(old_kernel==9)return NULL;                      /* an OS with no threads table at all */
    if(old_kernel==3){threads.abi_minor=3;threads.size=offsetof(struct pin_threads_api,gpu_wait);return size>threads.size?NULL:(const void *)&threads;}
    threads.abi_minor=old_kernel?(old_kernel==5?5:4):6;
    threads.size=old_kernel?(old_kernel==5?offsetof(struct pin_threads_api,gpu_submit_csd):offsetof(struct pin_threads_api,gpu_wait)):sizeof(threads);
    if(size>threads.size)return NULL;
    assert(size==threads.size);return (const void *)&threads;
}
static const struct pin_boot boot={.get_abi=get_abi};
const struct pin_boot *pin_boot_info(void) { return &boot; }
static jmp_buf refused;static int expect_refusal;static char refusal[512];
void pin_panic(const char *fmt,...) {
    if(!expect_refusal)abort();
    va_list ap;va_start(ap,fmt);vsnprintf(refusal,sizeof refusal,fmt,ap);va_end(ap);longjmp(refused,1);
}
int pin_thread_libc_init(const struct pin_threads_api *t) { assert(t==&threads);initialized++;return 0; }
int pinstant_runtime_init(const struct pin_abi *a,const struct pin_threads_api *t) { assert(a==pin_abi() && t==&threads);initialized++;return 0; }
int pinstant_runtime_setup(const struct pin_loading_api *a,const struct pin_loading_desc *d,int (*work)(const struct pin_vk_setup *,void *),void *arg){(void)a;(void)d;(void)work;(void)arg;abort();}
int pinstant_v3d_init_threaded(const struct pin_abi *a,const struct pin_threads_api *t) { assert(a==pin_abi() && t==&threads);initialized++;return 0; }
PFN_vkVoidFunction vk_icdGetInstanceProcAddr(VkInstance i,const char *n) { (void)i;(void)n;return NULL; }
VkResult pinstant_vk_surface_create(VkInstance i,uint32_t w,uint32_t h,VkSurfaceKHR *s) {
    assert(i && w==640 && h==360 && s);surfaces++;*s=(VkSurfaceKHR)(uintptr_t)4;return VK_SUCCESS;
}
VkResult pinstant_vk_surface_resize(VkInstance i,VkSurfaceKHR s,uint32_t w,uint32_t h) {
    assert(i && s==(VkSurfaceKHR)(uintptr_t)4 && w==800 && h==600);resizes++;return VK_SUCCESS;
}
int pinstant_vk_scanout(VkDevice d,VkFence f,VkDeviceMemory m,uint32_t *handle) {
    assert(d && f && m);waited++;*handle=7;return fence_error;
}
static int info(uint32_t handle,struct pin_bo *bo) {
    assert(handle==7 && waited);infos++;*bo=(struct pin_bo){.handle=7,.size=4096};return 0;
}
static int present(const struct pin_plane *p,uint32_t n,uint32_t flags) {
    assert(waited && infos && n==1 && flags==PIN_COMMIT_WAIT);
    assert(p->bo_handle==7 && p->bo_offset==0 && p->src_w==32 && p->src_h==32 && p->pitch==128 && p->format==PIN_FMT_XRGB8888);
    commits++;return 0;
}
static const struct pin_abi api={.gpu_bo_info=info,.display_commit=present};
const struct pin_abi *__pin_abi=&api;
int main(void) {
    VkDevice d=(VkDevice)(uintptr_t)1;VkFence f=(VkFence)(uintptr_t)2;VkDeviceMemory m=(VkDeviceMemory)(uintptr_t)3;
    VkInstance instance=(VkInstance)(uintptr_t)1;VkSurfaceKHR surface=VK_NULL_HANDLE;
    assert(pin_vk_create_surface(instance,640,360,&surface)==VK_ERROR_INITIALIZATION_FAILED && !surfaces);
#define PRESENT(o,w,h,p) pin_pin_vk_present(d,f,m,o,w,h,p)
    assert(PRESENT(0,32,32,128)==PIN_E_ACCES);
    pin___pin_platform_init();assert(initialized==3);
    old_kernel=5;pin___pin_platform_init();assert(initialized==6 && requests==3);
    old_kernel=1;pin___pin_platform_init();assert(initialized==9 && requests==6);
    assert(pin_vk_create_surface(instance,640,360,&surface)==VK_SUCCESS && surfaces==1);
    assert(pin_vk_resize_surface(instance,surface,800,600)==VK_SUCCESS && resizes==1);
    assert(!PRESENT(0,32,32,128) && commits==1 && infos==1);
    fence_error=PIN_E_TIMEDOUT;assert(PRESENT(0,32,32,128)==PIN_E_TIMEDOUT && commits==1 && infos==1);
    fence_error=0;assert(PRESENT(4,32,32,128)==PIN_E_INVAL && commits==1);
    assert(PRESENT(UINT64_MAX,32,32,128)==PIN_E_INVAL);
    assert(PRESENT(0,UINT32_MAX,32,128)==PIN_E_INVAL);
    assert(PRESENT(0,32,32,4)==PIN_E_INVAL);
    context=1;assert(PRESENT(0,32,32,128)==PIN_E_ACCES && commits==1);
    assert(pin_vk_create_surface(instance,640,360,&surface)==VK_ERROR_INITIALIZATION_FAILED && surfaces==1);
    assert(pin_vk_resize_surface(instance,surface,800,600)==VK_ERROR_INITIALIZATION_FAILED && resizes==1);
    /* Preview: an OS without the Vulkan GPU interface is refused with a plain sentence, before any
     * driver or libc initialization; so is a background context. */
    unsigned before=initialized;expect_refusal=1;
    for(int i=0;i<3;i++){
        context=i==2;old_kernel=i==0?9:i==1?3:0;refusal[0]=0;
        if(!setjmp(refused)){pin___pin_platform_init();abort();}
        assert(strstr(refusal,"Vulkan (preview)") && initialized==before);
        assert(i==2?strstr(refusal,"foreground")!=NULL:strstr(refusal,"no Vulkan GPU interface")&&strstr(refusal,"Update the OS")!=NULL);
    }
    return 0;
}
