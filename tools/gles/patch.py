"""Small platform changes for the pinned Gallium V3D driver."""
from pathlib import Path
import re
d=Path("mesa/src/gallium/drivers/v3d")
def edit(name,changes):
    path=d/name
    src=path.read_text()
    if 'PGL_GLES_PORT' in src: return
    for before,after,count in changes:
        src,n=re.subn(before,lambda m:after,src,flags=re.S)
        if n!=count: raise ValueError((name,before,n))
    path.write_text('/* PGL_GLES_PORT */\n'+src)
edit("v3d_screen.c",[
    (r'        driParseConfigFiles\(config->options,.*?screen->heap_memory_percent = 1\.0f;',
     '        /* No desktop configuration files. Use the full GPU heap. */\n        screen->heap_memory_percent = 1.0f;',1),
    (r'        close\((screen->)?fd\);','',2)])
edit("v3d_bufmgr.c",[
    (r'        uint64_t offset;\n        int ret;\n\n        if \(bo->map\).*?        VG\(VALGRIND_MALLOCLIKE_BLOCK',
     '''        extern void *pgl_bo_map(uint32_t, uint32_t);
        if (bo->map) return bo->map;
        bo->map = pgl_bo_map(bo->handle, bo->size);
        if (!bo->map) abort();
        VG(VALGRIND_MALLOCLIKE_BLOCK''',1),
    (r'munmap\(bo->map, bo->size\);','/* Mapping lives until GEM_CLOSE. */',1)])
# Pinstant currently lacks TFU. Mesa falls back to the Gallium blitter.
edit("v3dx_tfu.c",[(r'\n\{\n','\n{\n        return false;\n',3)])
# Sync-file handles are local snapshots, never OS file descriptors.
edit("v3d_fence.c",[
    (r'close\(old->fd\);','extern void pgl_sync_release(int);\n                pgl_sync_release(old->fd);',1),
    (r'        v3d->base.create_fence_fd = v3d_fence_create_fd;','',1),
    (r'        v3d->base.fence_server_sync = v3d_fence_server_sync;','',1),
    (r'        screen->base.fence_get_fd = v3d_fence_get_fd;','',1),
    (r'static void\nv3d_fence_create_fd\(.*?(?=int\nv3d_fence_context_init)','',1)])
edit("v3d_context.c",[(r'        /\* Make sure all jobs are done before destroying the context \*/.*?DRM_SYNCOBJ_WAIT_FLAGS_WAIT_ALL, NULL\);',
    '''        drmSyncobjWait(v3d->fd, &v3d->out_sync, 1, INT64_MAX,
                       DRM_SYNCOBJ_WAIT_FLAGS_WAIT_ALL, NULL);
        drmSyncobjDestroy(v3d->fd, v3d->out_sync);''',1)])
