// files.c - see files.h. SPDX-License-Identifier: MIT
#include "files.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pinstant/pin.h>
#include <pinstant/pin_save.h>
#include "gd.h"

#define FILE_MAX (4u * 1024u * 1024u)

static const struct { uint32_t root; const char *tag; } ROOTS[] = { { PIN_ROOT_SAVE, "save:" }, { PIN_ROOT_LOCAL, "local:" } };

static uint32_t split(const char *path, const char **rel)
{
    for (unsigned i = 0; i < 2; i++) {
        size_t l = strlen(ROOTS[i].tag);
        if (!strncmp(path, ROOTS[i].tag, l)) { *rel = path + l; return ROOTS[i].root; }
    }
    *rel = path;
    return PIN_ROOT_SAVE;
}

static void add(struct gd_entry *out, int *n, int max, const char *tag, const char *dir, const char *name)
{
    if (*n >= max) return;
    int k = gd_kind(name);
    if (!k || name[0] == '.') return;
    struct gd_entry *e = &out[*n];
    snprintf(e->name, sizeof e->name, "%s", name);
    char *dot = strrchr(e->name, '.');
    if (dot) *dot = 0;
    snprintf(e->path, sizeof e->path, "%s%s/%s", tag, dir, name);
    e->kind = k;
    for (int i = 0; i < *n; i++) if (!strcmp(out[i].path, e->path)) return;
    (*n)++;
}

static int list(uint32_t root, const char *dir, struct pin_dirent *d, int max)
{
    int fd = pin_abi()->fs_open(root, dir, PIN_O_READ | PIN_O_DIRECTORY);
    if (fd < 0) return fd;
    int k = 0;
    while (k < max && pin_abi()->fs_readdir(fd, &d[k]) == 1) k++;
    pin_abi()->fs_close(fd);
    return k;
}

int files_scan(const char *id, const char *title, struct gd_entry *out, int max)
{
    static struct pin_dirent top[64], in[64];
    int n = 0, any = !(id && id[0]) && !(title && title[0]);
    for (unsigned r = 0; r < 2; r++) {
        int k = list(ROOTS[r].root, GD_DIR, top, 64);
        if (k < 0) { if (r == 0) pin_abi()->fs_mkdir(PIN_ROOT_SAVE, GD_DIR); continue; }   // made for the player to fill
        for (int i = 0; i < k; i++) {
            if (!any && !gd_match(top[i].name, id, title)) continue;
            if (top[i].type != PIN_FT_DIR) { add(out, &n, max, ROOTS[r].tag, GD_DIR, top[i].name); continue; }
            char sub[224];
            snprintf(sub, sizeof sub, GD_DIR "/%s", top[i].name);
            int m = list(ROOTS[r].root, sub, in, 64);
            for (int j = 0; j < m; j++) if (in[j].type == PIN_FT_FILE) add(out, &n, max, ROOTS[r].tag, sub, in[j].name);
        }
    }
    return n;
}

char *files_load(const char *path, size_t *len)
{
    const char *rel;
    uint32_t root = split(path, &rel);
    int fd = pin_abi()->fs_open(root, rel, PIN_O_READ);
    if (fd < 0) return 0;
    int64_t size = pin_abi()->fs_seek(fd, 0, PIN_SEEK_END);
    pin_abi()->fs_seek(fd, 0, PIN_SEEK_SET);
    if (size < 0) size = 0;
    if ((uint64_t)size > FILE_MAX) size = FILE_MAX;
    char *p = malloc((size_t)size + 1);
    int64_t got = p ? pin_abi()->fs_read(fd, p, (uint64_t)size) : -1;
    pin_abi()->fs_close(fd);
    if (got < 0) { free(p); return 0; }
    p[got] = 0;
    if (len) *len = (size_t)got;
    return p;
}

static int save_in(uint32_t root, const char *dir, const char *name, const char *data, size_t n)
{
    char path[300], tmp[320];
    pin_abi()->fs_mkdir(root, GD_DIR);
    pin_abi()->fs_mkdir(root, dir);
    snprintf(path, sizeof path, "%s/%s", dir, name);
    snprintf(tmp, sizeof tmp, "%s.pin-tmp", path);
    int fd = pin_abi()->fs_open(root, tmp, PIN_O_WRITE | PIN_O_CREATE | PIN_O_TRUNC);
    if (fd < 0) return fd;
    int64_t w = pin_abi()->fs_write(fd, data, n);
    pin_abi()->fs_sync(fd);
    pin_abi()->fs_close(fd);
    if (w != (int64_t)n) { pin_abi()->fs_remove(root, tmp); return -1; }
    int r = pin_abi()->fs_rename(root, tmp, path);
    if (r) pin_abi()->fs_remove(root, tmp);
    return r;
}

int files_save(const char *dir, const char *name, const char *data, size_t n, char *out, size_t cap)
{
    for (int r = 1; r >= 0; r--)                    // local first: downloads aren't synced to the cloud
        if (save_in(ROOTS[r].root, dir, name, data, n) == 0) { snprintf(out, cap, "%s%s/%s", ROOTS[r].tag, dir, name); return 0; }
    return -1;
}

char *save_load(const char *name) { size_t n; return pin_save_load(name, &n); }
int save_store(const char *name, const char *data, size_t n) { return pin_save_write(name, data, n); }
