// SPDX-License-Identifier: MIT
#include <assert.h>
#include <pinstant/pin_v3d_platform.h>
#include <stdio.h>
#include <string.h>
static struct pin_abi api;
static unsigned char bytes[4096];
static struct pin_bo bo;
static unsigned submit_calls, clean_calls, invalidate_calls, present_calls;
static const void *cache_ptr;
static size_t cache_len;
static int tfu_available, csd_available = 1, overlap_available, wait_result, up_error;
static int64_t submitted = 0x100000001LL, waited;
static uint64_t timeout;
static int get_param(uint32_t id, uint64_t *v) {
  if (id == PIN_V3D_PARAM_UP && up_error)
    return up_error;
  *v = id == PIN_V3D_PARAM_UP || id == PIN_V3D_PARAM_SUPPORTS_CACHE_FLUSH ||
       (id == PIN_V3D_PARAM_SUPPORTS_TFU && tfu_available) ||
       (id == PIN_V3D_PARAM_SUPPORTS_CSD && csd_available) ||
       (id == PIN_V3D_PARAM_SUPPORTS_BIN_OVERLAP && overlap_available);
  return 0;
}
static int create(uint64_t size, uint32_t flags, struct pin_bo *out) {
  if (size > sizeof(bytes))
    return PIN_E_NOMEM;
  bo = (struct pin_bo){.handle = 7,
                       .offset = 0x12340000,
                       .size = sizeof(bytes),
                       .map = bytes,
                       .flags = flags};
  *out = bo;
  return 0;
}
static int info(uint32_t id, struct pin_bo *out) {
  if (id != 7 || !bo.handle)
    return PIN_E_NOENT;
  *out = bo;
  return 0;
}
static int release(uint32_t id) {
  if (id != 7 || !bo.handle)
    return PIN_E_NOENT;
  bo.handle = 0;
  return 0;
}
static int64_t submit_cl(const struct pin_v3d_submit_cl *s) {
  assert(s);
  ++submit_calls;
  return submitted;
}
static int64_t submit_tfu(const struct pin_v3d_submit_tfu *s) {
  assert(s);
  ++submit_calls;
  return submitted;
}
static int64_t submit_csd(const struct pin_v3d_submit_csd *s) {
  assert(s);
  ++submit_calls;
  return submitted;
}
static int wait_fence(int64_t value, uint64_t us) {
  waited = value;
  timeout = us;
  return wait_result;
}
static int wait_bo(uint32_t handle, uint64_t us) {
  timeout = us;
  return handle == 7 && bo.handle ? wait_result : PIN_E_NOENT;
}
static void clean(const void *ptr, size_t n) {
  cache_ptr = ptr;
  cache_len = n;
  ++clean_calls;
}
static void invalidate(void *ptr, size_t n) {
  cache_ptr = ptr;
  cache_len = n;
  ++invalidate_calls;
}
static int present(const struct pin_plane *p, uint32_t n, uint32_t flags) {
  assert(n == 1 && p->bo_handle == 7 && p->src_w == 16 && p->src_h == 16 &&
         p->pitch == 64 && p->alpha == 255 && flags == PIN_COMMIT_WAIT);
  ++present_calls;
  return 0;
}
int main(void) {
  api.abi_major = PIN_ABI_MAJOR;
  api.size = sizeof(api);
  api.gpu_get_param = get_param;
  api.gpu_bo_create = create;
  api.gpu_bo_info = info;
  api.gpu_bo_free = release;
  api.gpu_submit_cl = submit_cl;
  api.gpu_submit_tfu = submit_tfu;
  api.gpu_submit_csd = submit_csd;
  api.gpu_wait = wait_fence;
  api.mem_cache_clean = clean;
  api.mem_cache_invalidate = invalidate;
  api.display_commit = present;
  struct pinv3d_context ctx;
  assert(pinv3d_open(&ctx, NULL) == PIN_E_NOSYS);
  api.size = offsetof(struct pin_abi, gpu_wait_bo);
  assert(pinv3d_open(&ctx, &api) == PIN_E_NOSYS);
  api.size = sizeof(api);
  up_error = PIN_E_GPU_HUNG;
  assert(pinv3d_open(&ctx, &api) == PIN_E_GPU_HUNG && ctx.api == NULL);
  up_error = 0;
  assert(pinv3d_open(&ctx, &api) == 0);
  assert(!ctx.tfu && ctx.csd);
  struct pin_bo allocation;
  assert(pinv3d_bo_create(&ctx, 0, 0, &allocation) == PIN_E_INVAL);
  assert(pinv3d_bo_create(&ctx, 8192, 0, &allocation) == PIN_E_NOMEM);
  assert(pinv3d_bo_create(&ctx, 4096, PIN_BO_CACHED | PIN_BO_SCANOUT,
                          &allocation) == 0);
  void *map = (void *)1;
  assert(pinv3d_bo_map(&ctx, 7, 16, 32, &map) == 0 && map == bytes + 16);
  assert(pinv3d_bo_map(&ctx, 7, 4090, 10, &map) == PIN_E_INVAL && map == NULL);
  assert(pinv3d_bo_map(&ctx, 7, UINT64_MAX, 2, &map) == PIN_E_INVAL);
  assert(pinv3d_bo_map(&ctx, 8, 0, 1, &map) == PIN_E_NOENT);
  assert(pinv3d_wait_bo(&ctx, 7, 99) == PIN_E_NOSYS);
  api.gpu_wait_bo = wait_bo;
  assert(pinv3d_wait_bo(&ctx, 7, 99) == 0 && timeout == 99);
  assert(pinv3d_wait_bo(&ctx, 8, 99) == PIN_E_NOENT);
  assert(pinv3d_flush(&ctx, 7, 32, 64) == 0 && clean_calls == 1 &&
         cache_ptr == bytes + 32 && cache_len == 64);
  assert(pinv3d_invalidate(&ctx, 7, 64, 32) == 0 && invalidate_calls == 1 &&
         cache_ptr == bytes + 64 && cache_len == 32);
  api.mem_cache_clean = NULL;
  assert(pinv3d_flush(&ctx, 7, 0, 1) == PIN_E_NOSYS);
  api.mem_cache_clean = clean;
  struct pin_v3d_submit_cl cl = {0};
  assert(pinv3d_submit_cl(&ctx, &cl) == submitted && submit_calls == 1);
  cl.in_sync_bcl = 1;
  assert(pinv3d_submit_cl(&ctx, &cl) == PIN_E_NOSYS && submit_calls == 1);
  cl.in_sync_bcl = 0;
  cl.extensions = 1;
  assert(pinv3d_submit_cl(&ctx, &cl) == PIN_E_NOSYS);
  cl.extensions = 0;
  cl.flags = 1;
  assert(pinv3d_submit_cl(&ctx, &cl) == submitted);
  ctx.cache_flush = 0;
  assert(pinv3d_submit_cl(&ctx, &cl) == PIN_E_NOSYS);
  cl.flags = PIN_V3D_SUBMIT_CL_BIN_INDEPENDENT;
  assert(!ctx.bin_overlap && pinv3d_submit_cl(&ctx, &cl) == PIN_E_NOSYS);
  overlap_available = 1;
  assert(pinv3d_open(&ctx, &api) == 0 && ctx.bin_overlap);
  ctx.cache_flush = 0;
  assert(pinv3d_submit_cl(&ctx, &cl) == submitted);
  cl.flags |= PIN_V3D_SUBMIT_CL_FLUSH_CACHE;
  assert(pinv3d_submit_cl(&ctx, &cl) == PIN_E_NOSYS);
  ctx.cache_flush = 1;
  assert(pinv3d_submit_cl(&ctx, &cl) == submitted);
  cl.flags = 4;
  assert(pinv3d_submit_cl(&ctx, &cl) == PIN_E_NOSYS);
  cl.flags = 0;
  submitted = 0;
  assert(pinv3d_submit_cl(&ctx, &cl) == PIN_E_IO);
  submitted = PIN_E_GPU_HUNG;
  assert(pinv3d_submit_cl(&ctx, &cl) == PIN_E_GPU_HUNG);
  submitted = 0x100000001LL;
  struct pin_v3d_submit_tfu tfu = {0};
  assert(pinv3d_submit_tfu(&ctx, &tfu) == PIN_E_NOSYS);
  tfu_available = 1;
  assert(pinv3d_open(&ctx, &api) == 0);
  assert(pinv3d_submit_tfu(&ctx, &tfu) == submitted);
  tfu.in_sync = 1;
  assert(pinv3d_submit_tfu(&ctx, &tfu) == PIN_E_NOSYS);
  struct pin_v3d_submit_csd csd = {0};
  assert(pinv3d_submit_csd(&ctx, &csd) == submitted);
  csd.extensions = 1;
  assert(pinv3d_submit_csd(&ctx, &csd) == PIN_E_NOSYS);
  wait_result = PIN_E_TIMEDOUT;
  assert(pinv3d_wait(&ctx, submitted, 123) == PIN_E_TIMEDOUT &&
         waited == submitted && timeout == 123);
  wait_result = PIN_E_GPU_HUNG;
  assert(pinv3d_wait(&ctx, submitted, UINT64_MAX) == PIN_E_GPU_HUNG &&
         timeout == UINT64_MAX);
  assert(pinv3d_present(&ctx, 7, 16, 16, 64) == 0 && present_calls == 1);
  assert(pinv3d_present(&ctx, 7, 16, 1000, 64) == PIN_E_INVAL &&
         present_calls == 1);
  assert(pinv3d_bo_free(&ctx, 7) == 0);
  assert(pinv3d_bo_map(&ctx, 7, 0, 4, &map) == PIN_E_NOENT);
  puts("Pinstant V3D platform: BO ranges/cache, capability rejection, 64-bit "
       "fences, timeout/device-loss and present forwarding PASS");
  return 0;
}
