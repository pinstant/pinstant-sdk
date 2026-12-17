// host_shell_abi.c - host stand-ins for the privileged pin_abi calls and the
// libpin symbols libpinshell needs on top of host_abi.c: a READY card whose
// installed apps are the folders in <card>/pinstant/games, a network that
// is always online, no suspended game, launches refused (PIN_E_NOSYS).
// Used by tests/host/run_pinshell_tests.py.
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The Pinstant SDK authors
#define _CRT_SECURE_NO_WARNINGS
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pinstant/pin.h>

void (*pin_input_event_hook)(const struct pin_event *ev);
static struct pin_boot boot;
const struct pin_boot *pin_boot_info(void) { return &boot; }
const char *pin_game_id(void) { return "com.pinstant.test.shell"; }
void pin_exit(int code) { exit(code); }

static uint64_t library_revision = 1;
int host_shell_stay, host_shell_scans;
static int s_card_info(struct pin_card_info *o)
{
    memset(o, 0, sizeof *o);
    o->size = sizeof *o;
    o->state = PIN_CARD_READY;
    o->fs = PIN_CARDFS_FAT32;
    o->size_bytes = 32ull << 30;
    o->free_bytes = 20ull << 30;
    o->generation = 1;
    o->apps_revision = library_revision;
    o->progress = -1;
    o->format = 1;
    strcpy(o->label, "PINSTANT");
    strcpy(o->volume_id, "host-test");
    return 0;
}

static int s_app_scan(struct pin_app_entry *out, uint32_t max, uint32_t first)
{
    host_shell_scans++;
    int fd = __pin_abi->fs_open(PIN_ROOT_CARD, "pinstant/games", PIN_O_READ | PIN_O_DIRECTORY);
    if (fd < 0) return 0;
    struct pin_dirent e;
    uint32_t i = 0, n = 0;
    while (n < max && __pin_abi->fs_readdir(fd, &e) == 1) {
        if (e.type != PIN_FT_DIR || e.name[0] == '.' || strlen(e.name) > 64 || strstr(e.name, ".new") || strstr(e.name, ".old"))
            continue;
        if (i++ < first) continue;
        memset(&out[n], 0, sizeof out[n]);
        strcpy(out[n].id, e.name);
        out[n].type = PIN_APP_GAME;
        out[n].playable = 1;
        out[n].sdk_api = 1;
        n++;
    }
    __pin_abi->fs_close(fd);
    return (int)n;
}

static int s_app_launch(const char *id, const char *args, uint32_t flags) {
    (void)id; (void)args; (void)flags;
    if (host_shell_stay == 2) library_revision++;
    return host_shell_stay ? 1 : PIN_E_NOSYS;
}
static int s_app_suspended(char id[65]) { (void)id; return 0; }
// room on the card (the automatic updater will not stage a package without knowing)
static int s_fs_info(uint32_t root, struct pin_fs_info *out) { (void)root; memset(out, 0, sizeof *out); out->free_bytes = 512u << 20; return 0; }
// nothing is suspended, in RAM or on disk (the automatic updater asks before it touches a game)
static int s_app_suspend_list(struct pin_suspend_entry *out, uint32_t max, uint32_t first) { (void)out; (void)max; (void)first; return 0; }
static int s_app_resume(void) { return PIN_E_NOENT; }
static int s_app_quit_suspended(uint32_t ms) { (void)ms; return PIN_E_NOENT; }
static int s_card_job(uint32_t flags) { (void)flags; return PIN_E_NOSYS; }
static int net_down;
void host_shell_set_online(int on) { net_down = !on; }      // tests: pull the cable
static int s_net_info(struct pin_net_info *o)
{
    memset(o, 0, sizeof *o);
    o->size = sizeof *o;
    if (net_down) return 0;
    o->flags = PIN_NET_LINK | PIN_NET_CONFIGURED;
    o->ipv4[0] = 127; o->ipv4[3] = 1;
    return 0;
}
static int s_setting_get(const char *key, char *v, uint32_t cap) { (void)key; if (cap) v[0] = 0; return PIN_E_NOENT; }
static uint64_t s_perms(void) { return PIN_PERM_STORAGE_ALL | PIN_PERM_APPS_MANAGE | PIN_PERM_NET | PIN_PERM_SYSTEM; }

// remote tools (rc5): off, two paired PCs
static int r_on;
static struct { int used; char id[24], name[64]; } r_pc[2] = { { 1, "t1", "Desk PC" }, { 1, "t2", "Laptop" } };
static int s_remote_status(struct pin_remote_status *o)
{
    memset(o, 0, sizeof *o);
    o->size = sizeof *o;
    o->flags = r_on ? PIN_REMOTE_ENABLED | PIN_REMOTE_LISTENING : 0;
    o->port = 7800;
    o->n_paired = (uint16_t)(r_pc[0].used + r_pc[1].used);
    if (r_on) { strcpy(o->pairing_code, "123456"); o->code_expires_s = 300; }
    o->ipv4[0] = 192; o->ipv4[1] = 168; o->ipv4[2] = 0; o->ipv4[3] = 10;
    return 0;
}
static int s_remote_set_enabled(uint32_t on) { r_on = on != 0; return 0; }
static int s_remote_client(uint32_t i, struct pin_remote_client *o)
{
    for (int k = 0, j = 0; k < 2; k++) {
        if (!r_pc[k].used || (uint32_t)j++ != i) continue;
        memset(o, 0, sizeof *o);
        strcpy(o->id, r_pc[k].id);
        strcpy(o->name, r_pc[k].name);
        o->paired_unix_s = 1764900000;
        return 0;
    }
    return PIN_E_NOENT;
}
static int s_remote_revoke(const char *id)
{
    for (int k = 0; k < 2; k++) if (r_pc[k].used && !strcmp(r_pc[k].id, id)) { r_pc[k].used = 0; return 0; }
    return PIN_E_NOENT;
}

void host_shell_abi_init(void)
{
    struct pin_abi *a = (struct pin_abi *)__pin_abi;   // host_abi.c's table
    a->card_info = s_card_info;
    a->card_format = s_card_job;
    a->card_adopt = s_card_job;
    a->app_scan = s_app_scan;
    a->app_launch = s_app_launch;
    a->app_suspended = s_app_suspended;
    a->app_suspend_list = s_app_suspend_list;
    if (!a->fs_info) a->fs_info = s_fs_info;
    a->app_resume = s_app_resume;
    a->app_quit_suspended = s_app_quit_suspended;
    a->net_info = s_net_info;
    a->sys_setting_get = s_setting_get;
    a->sys_permissions = s_perms;
    a->remote_status = s_remote_status;
    a->remote_set_enabled = s_remote_set_enabled;
    a->remote_client = s_remote_client;
    a->remote_revoke = s_remote_revoke;
    boot.magic = PIN_BOOT_MAGIC;
    boot.size = sizeof boot;
    boot.game_id = pin_game_id();
}
