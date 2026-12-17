// fake_net.c - the store, faked, for the PC harness (run.py): canned social
// replies by path, each "arriving" two frames after the request; every
// request is logged to stderr as "net: METHOD PATH BODY". SPDX-License-Identifier: MIT
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../src/net.h"
#include "../src/app.h"

#define PULSE_HEAD \
    "{\"friends\":[" \
    "{\"id\":2,\"username\":\"ann\",\"display\":\"Ann\",\"unread\":2,\"presence\":{\"online\":true,\"idle\":false,\"place\":\"console\"," \
    "\"playing\":{\"id\":\"org.test.kart\",\"title\":\"Kart Racer\"},\"detail\":\"Lap 2 of 3\"}}," \
    "{\"id\":3,\"username\":\"bob\",\"display\":\"Bob the Builder\",\"unread\":0,\"presence\":{\"online\":true,\"idle\":false,\"place\":\"web\",\"playing\":null,\"detail\":null}}," \
    "{\"id\":5,\"username\":\"dee\",\"display\":\"Dee\",\"unread\":0,\"presence\":{\"online\":true,\"idle\":true,\"place\":\"console\",\"playing\":null,\"detail\":null}}," \
    "{\"id\":4,\"username\":\"cy\",\"display\":\"Cy\",\"unread\":0,\"presence\":{\"online\":false,\"idle\":false,\"place\":null,\"playing\":null,\"detail\":null}}]," \
    "\"incoming\":[{\"id\":6,\"username\":\"eve\",\"display\":\"Eve\",\"created\":\"2026-12-11T10:00:00Z\"}]," \
    "\"outgoing\":[{\"id\":7,\"username\":\"fay\",\"display\":\"Fay\",\"created\":\"2026-12-11T09:00:00Z\"}]," \
    "\"invites\":[{\"id\":\"inv1\",\"from\":{\"id\":2,\"username\":\"ann\",\"display\":\"Ann\"},\"game\":{\"id\":\"org.test.kart\",\"title\":\"Kart Racer\"}," \
    "\"data\":\"cm9vbT00Mg==\",\"sent\":\"2026-12-11T10:01:00Z\",\"expires\":\"2026-12-11T10:11:00Z\"}],"

static const char *PULSE = PULSE_HEAD "\"messages\":[],\"cursor\":10,\"settings\":{}}";
/* HOST_PULSE_MSGS: the pulse also brings messages (the tab's Recent chat) */
static const char *PULSE_MSGS = PULSE_HEAD "\"messages\":["
    "{\"seq\":9,\"id\":9,\"from\":\"ann\",\"to\":\"me\",\"sent\":\"2026-12-11T10:02:00Z\",\"body\":\"Want a race? I'm on lap 2\",\"read\":false},"
    "{\"seq\":7,\"id\":7,\"from\":\"me\",\"to\":\"bob\",\"sent\":\"2026-12-11T09:40:00Z\",\"body\":\"see you tonight\",\"read\":true}],"
    "\"cursor\":10,\"settings\":{}}";
static const char *MSGS =
    "{\"messages\":[{\"seq\":9,\"id\":9,\"from\":\"ann\",\"to\":\"me\",\"sent\":\"2026-12-11T10:02:00Z\",\"body\":\"Want a race? I'm on lap 2, joining you after this one if you're up for it\",\"read\":false},"
    "{\"seq\":8,\"id\":8,\"from\":\"me\",\"to\":\"ann\",\"sent\":\"2026-12-11T10:01:00Z\",\"body\":\"hello!\",\"read\":true}]}";
static const char *FOUND =
    "{\"results\":[{\"id\":8,\"username\":\"gus\",\"display\":\"Gus\",\"standing\":\"none\"},"
    "{\"id\":9,\"username\":\"gustav\",\"display\":\"Gustav\",\"standing\":\"sent\"}]}";

struct fake { int frames; const char *reply; int status; };
static struct fake F;

int net_account_load(struct net_account *a)
{
    memset(a, 0, sizeof *a);
    if (getenv("HOST_SIGNED_OUT")) return -1;
    snprintf(a->url, sizeof a->url, "https://store.test");
    snprintf(a->token, sizeof a->token, "t");
    snprintf(a->user, sizeof a->user, "me");
    a->ok = 1;
    return 0;
}

int net_start(struct net_req *r, const struct net_account *a, const char *method, const char *path, const char *json, int tag)
{
    (void)a;
    fprintf(stderr, "net: %s %s %s\n", method, path, json ? json : "");
    F.frames = 2; F.status = 200; F.reply = "{}";
    if (!strcmp(path, "/pulse")) F.reply = getenv("HOST_PULSE_MSGS") ? PULSE_MSGS : PULSE;
    else if (strstr(path, "/messages?")) F.reply = strstr(path, "after=") ? "{\"messages\":[]}" : MSGS;
    else if (strstr(path, "/messages")) {
        static char sent[700];
        const char *b = json ? strstr(json, "\"body\":") : 0;
        snprintf(sent, sizeof sent, "{\"seq\":11,\"id\":11,\"from\":\"me\",\"to\":\"bob\",\"sent\":\"2026-12-11T10:03:00Z\",%.*s,\"read\":false}",
                 b ? (int)strlen(b) - 1 : 0, b ? b : "");
        F.status = 201; F.reply = sent;
    }
    else if (!strncmp(path, "/search", 7)) F.reply = FOUND;
    else if (!strcmp(path, "/requests")) { F.status = 201; F.reply = "{\"standing\":\"sent\"}"; }
    r->busy = 1; r->tag = tag; r->status = 0; r->err = 0;
    return 0;
}

int net_poll(struct net_req *r)
{
    if (!r->busy) return 1;
    if (--F.frames > 0) return 0;
    size_t n = strlen(F.reply);
    if (r->cap < n + 1) { r->buf = realloc(r->buf, n + 1); r->cap = n + 1; }
    memcpy(r->buf, F.reply, n + 1);
    r->n = n; r->status = F.status; r->busy = 0;
    return 1;
}
void net_cancel(struct net_req *r) { r->busy = 0; }
void net_pump(void) {}
int social_background(void) { return 0; }
