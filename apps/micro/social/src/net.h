// net.h - one pollable store request at a time (pin_http; never blocks).
// SPDX-License-Identifier: MIT
#ifndef SOC_NET_H
#define SOC_NET_H
#include <stddef.h>

#define NET_BODY_MAX (256 * 1024)

struct net_req {
    void  *h;                 /* pin_http * (opaque here so the host test can fake it) */
    char  *buf;               /* the response body, NUL-terminated (malloc'd, kept for reuse) */
    size_t n, cap;
    int    status;            /* HTTP status when done, 0 before */
    int    err;               /* < 0 transport error */
    int    busy;
    int    tag;               /* the caller's: what this request was */
};

struct net_account { char url[128], token[128], user[64]; int ok; };

int  net_account_load(struct net_account *a);   /* the active store's sign-in (file reads: setup/UI only) */
int  net_start(struct net_req *r, const struct net_account *a, const char *method, const char *path, const char *json, int tag);
/* Advance; 1 = finished (status / err set), 0 = still going. */
int  net_poll(struct net_req *r);
void net_cancel(struct net_req *r);
void net_pump(void);                             /* pin_http_poll once */
#endif
