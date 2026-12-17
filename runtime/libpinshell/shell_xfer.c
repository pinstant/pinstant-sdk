/* SPDX-License-Identifier: MIT
 * The console's transfer card (pin_transfer.h): the shell's store downloads
 * (shell_store.c) and automatic updates (shell_auto.c) report through here.
 * Consoles without the PXF1 side table get nothing (and lose nothing).
 */
#include <stdio.h>
#include <string.h>
#include <pinstant/pin.h>
#include <pinstant/pin_transfer.h>
#include "pinshell_int.h"

static const struct pin_transfer_api *xf_api(void)
{
    static int tried;
    static const struct pin_transfer_api *a;
    if (!tried) {
        tried = 1;
        const struct pin_boot *b = pin_boot_info();
        if (b && b->get_abi) a = (const struct pin_transfer_api *)(const void *)b->get_abi(PIN_TRANSFER_ABI, sizeof *a);
    }
    return a;
}

void ps_xfer(uint32_t id, uint32_t kind, uint32_t state, uint32_t flags, uint64_t done, uint64_t total,
             const char *title, const char *detail)
{
    const struct pin_transfer_api *a = xf_api();
    if (!a || !a->report) return;
    struct pin_xfer x;
    memset(&x, 0, sizeof x);
    x.size = sizeof x;
    x.kind = kind; x.state = state; x.flags = flags;
    x.done = done; x.total = total;
    snprintf(x.title, sizeof x.title, "%s", title ? title : "");
    snprintf(x.detail, sizeof x.detail, "%s", detail ? detail : "");
    a->report(id, &x);
}
