/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 The Pinstant SDK authors */
#define GW 30
#define GH 16
#define CELL 48
#define BX ((SCREEN_W - GW * CELL) / 2)     /* 240 */
#define BY 178
#define MAXLEN (GW * GH)

enum { DIR_UP, DIR_RIGHT, DIR_DOWN, DIR_LEFT };
static const int DX[4] = { 0, 1, 0, -1 }, DY[4] = { -1, 0, 1, 0 };

enum { ST_TITLE, ST_PLAY, ST_PAUSE, ST_DYING, ST_OVER };

struct cell { int8_t x, y; };

static struct {
    struct cell body[MAXLEN];
    int len;
    struct cell prev_tail;     /* where the tail was before the last step */
    int dir;
    int queue[3], nqueue;      /* buffered turns */
    float step, step_t;        /* seconds per step, time into this step */
    struct cell food;
    struct cell bonus;
    float bonus_t;             /* > 0 while the bonus is on the board */
    int eaten;
    int score;
    int alive;
} G;
static int demo;               /* the snake on the title screen plays itself */
static uint32_t rng = 0x9e3779b9u;
static uint32_t rnd(void) { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return rng; }
