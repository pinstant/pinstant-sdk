// SPDX-License-Identifier: MIT
// Gallium's V3D transport for the Pinstant foreground GPU queue.
#include <pinstant/pin.h>
#include <errno.h>
#include <string.h>
#include <xf86drm.h>
#include "drm-uapi/v3d_drm.h"
#include "transport.h"

bool pgl_scanout_allocating;
static int fault;
static int64_t last;
static uint64_t us(uint64_t ns) { return ns == UINT64_MAX ? ns : ns/1000 + (ns%1000 != 0); }

static int drm_result(int r)
{
   if (r >= 0) return 0;
   switch (r) {
   case PIN_E_TIMEDOUT: errno = ETIME; break;
   case PIN_E_NOMEM: case PIN_E_NOSPC: errno = ENOMEM; break;
   case PIN_E_INVAL: errno = EINVAL; break;
   case PIN_E_NOSYS: errno = ENOTSUP; break;
   default: errno = EIO; break;
   }
   return -1;
}

/* The context has one in-order queue. A GL fence or an exported sync
 * snapshot captures a sequence number, not a mutable reference to the queue.
 * No Linux file descriptors, inter-process fences or external handles. */
struct sync_slot { bool live; int64_t seq; };
static struct sync_slot slots[1024];
static bool valid(unsigned id) { return id < sizeof slots / sizeof *slots && slots[id].live; }

int pgl_transport_init(void)
{
   uint64_t ready = 0;
   if (pin_abi()->gpu_get_param(PIN_V3D_PARAM_UP, &ready) < 0 || !ready)
      return PIN_E_NOSYS;
   last = fault = 0;
   memset(slots, 0, sizeof slots);
   return 0;
}

int pgl_transport_finish(void)
{
   if (fault) return fault;
   return last ? pin_abi()->gpu_wait(last, UINT64_MAX) : 0;
}

int drmSyncobjCreate(int fd, uint32_t flags, uint32_t *handle)
{
   for (unsigned i = 1; i < sizeof slots / sizeof *slots; ++i) {
      if (!slots[i].live) {
         slots[i] = (struct sync_slot){true, (flags & DRM_SYNCOBJ_CREATE_SIGNALED) ? 0 : -1};
         *handle = i;
         return 0;
      }
   }
   return drm_result(PIN_E_NOSPC);
}

int drmSyncobjDestroy(int fd, uint32_t id)
{
   if (!valid(id)) return drm_result(PIN_E_INVAL);
   slots[id].live = false;
   return 0;
}

void pgl_sync_release(int id) { drmSyncobjDestroy(PGL_DEVICE_FD, id); }

int drmSyncobjExportSyncFile(int fd, uint32_t src, int *dst)
{
   uint32_t tmp;
   if (!valid(src) || drmSyncobjCreate(fd, 0, &tmp)) return -1;
   slots[tmp].seq = slots[src].seq;
   *dst = (int)tmp;
   return 0;
}

int drmSyncobjImportSyncFile(int fd, uint32_t dst, int src)
{
   if (!valid(src) || !valid(dst)) return drm_result(PIN_E_INVAL);
   slots[dst].seq = slots[src].seq;
   return 0;
}

int drmSyncobjWait(int fd, uint32_t *ids, unsigned n, int64_t deadline,
                   unsigned flags, uint32_t *first)
{
   if (!ids || !n) return drm_result(PIN_E_INVAL);
   const bool all = flags & DRM_SYNCOBJ_WAIT_FLAGS_WAIT_ALL;
   unsigned k = 0;
   for (unsigned i = 0; i < n; ++i) {
      if (!valid(ids[i])) return drm_result(PIN_E_INVAL);
      int64_t seq = slots[ids[i]].seq;
      if (seq < 0 && all) return drm_result(PIN_E_TIMEDOUT);
      if (seq >= 0 && (slots[ids[k]].seq < 0 ||
                       (all ? seq > slots[ids[k]].seq : seq < slots[ids[k]].seq))) k = i;
   }
   int64_t seq = slots[ids[k]].seq;
   if (seq < 0) return drm_result(PIN_E_TIMEDOUT);
   if (first) *first = k;
   if (!seq) return 0;
   uint64_t now = pin_time_us() * 1000;
   uint64_t timeout = deadline == INT64_MAX ? UINT64_MAX :
         (deadline > 0 && (uint64_t)deadline > now ? us(deadline - now) : 0);
   return drm_result(pin_abi()->gpu_wait(seq, timeout));
}

static int submitted(uint32_t id, int64_t seq)
{
   if (seq <= 0) {
      fault = seq < 0 ? (int)seq : PIN_E_IO;
      pin_log("pgl-gles: GPU submission failed (%d)", fault);
      return drm_result(fault);
   }
   if (valid(id)) slots[id].seq = seq;
   last = seq;
   return 0;
}

void *pgl_bo_map(uint32_t handle, uint32_t size)
{
   struct pin_bo bo;
   if (pin_abi()->gpu_bo_info(handle, &bo) < 0 || bo.size < size) return NULL;
   return bo.map;
}

int drmIoctl(int fd, unsigned long op, void *arg)
{
   if (fd != PGL_DEVICE_FD || !arg) return drm_result(PIN_E_INVAL);
   const struct pin_abi *api = pin_abi();
   switch (op) {
   case DRM_IOCTL_V3D_GET_PARAM: {
      struct drm_v3d_get_param *p = arg;
      if (p->param > PIN_V3D_PARAM_MAX_PERF_COUNTERS) return drm_result(PIN_E_INVAL);
      uint64_t value = 0;
      int rc = api->gpu_get_param(p->param, &value);
      p->value = value;
      return drm_result(rc);
   }
   case DRM_IOCTL_V3D_CREATE_BO: {
      struct drm_v3d_create_bo *p = arg;
      struct pin_bo bo;
      int rc = api->gpu_bo_create(p->size, pgl_scanout_allocating ? PIN_BO_SCANOUT : 0, &bo);
      if (rc < 0) return drm_result(rc);
      if ((bo.flags & PIN_BO_CACHED) || !bo.map || bo.size < p->size) {
         api->gpu_bo_free(bo.handle);
         return drm_result(PIN_E_IO);
      }
      p->handle = bo.handle;
      p->offset = bo.offset;
      return 0;
   }
   case DRM_IOCTL_GEM_CLOSE:
      return drm_result(api->gpu_bo_free(((struct drm_gem_close*)arg)->handle));
   case DRM_IOCTL_V3D_GET_BO_OFFSET: {
      struct drm_v3d_get_bo_offset *p = arg;
      struct pin_bo bo;
      int rc = api->gpu_bo_info(p->handle, &bo);
      if (rc >= 0) p->offset = bo.offset;
      return drm_result(rc);
   }
   case DRM_IOCTL_V3D_WAIT_BO: {
      struct drm_v3d_wait_bo *p = arg;
      return drm_result(api->gpu_wait_bo(p->handle, us(p->timeout_ns)));
   }
   case DRM_IOCTL_V3D_SUBMIT_CL: {
      struct pin_v3d_submit_cl cl;
      _Static_assert(sizeof cl == sizeof(struct drm_v3d_submit_cl), "V3D CL layout");
      memcpy(&cl, arg, sizeof cl);
      uint32_t out = cl.out_sync;
      /* In-order kernel submission covers prior jobs on this context. */
      cl.in_sync_bcl = cl.in_sync_rcl = cl.out_sync = 0;
      return submitted(out, api->gpu_submit_cl(&cl));
   }
   case DRM_IOCTL_V3D_SUBMIT_CSD: {
      struct pin_v3d_submit_csd csd;
      _Static_assert(sizeof csd == sizeof(struct drm_v3d_submit_csd), "V3D CSD layout");
      memcpy(&csd, arg, sizeof csd);
      uint32_t out = csd.out_sync;
      csd.in_sync = csd.out_sync = 0;
      return submitted(out, api->gpu_submit_csd(&csd));
   }
   default: return drm_result(PIN_E_NOSYS);
   }
}

int drmGetCap(int fd, uint64_t cap, uint64_t *value)
{
   *value = 0;
   return 0;
}
int drmPrimeFDToHandle(int fd, int primefd, uint32_t *handle) { return drm_result(PIN_E_NOSYS); }
int drmPrimeHandleToFD(int fd, uint32_t h, uint32_t flags, int *p) { return drm_result(PIN_E_NOSYS); }
