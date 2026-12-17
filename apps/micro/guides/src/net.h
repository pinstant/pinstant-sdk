// net.h - one pollable GET at a time over pin_http (never blocks the window).
// SPDX-License-Identifier: MIT
#ifndef GD_NET_H
#define GD_NET_H
#include <stddef.h>

#define NET_BODY_MAX (2 * 1024 * 1024)

struct net_req {
    void  *h;                 /* pin_http * (opaque: the host test fakes it) */
    char  *buf;               /* the body, NUL-terminated (malloc'd, reused) */
    size_t n, cap;
    int    status, err, busy, tag;
};

int  net_get(struct net_req *r, const char *url, int tag);   /* 0 started */
int  net_poll(struct net_req *r);                              /* 1 = finished */
void net_cancel(struct net_req *r);
void net_pump(void);
#endif
