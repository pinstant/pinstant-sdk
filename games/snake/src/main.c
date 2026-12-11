/*
 * Snake - a native Pinstant game in C, drawn on the GPU with pgl.
 *
 * A reference game for the SDK: 1080p at 60 fps, smooth (interpolated)
 * movement, the pinstant design system, keyboard + gamepad input, sound
 * effects through the ABI audio group, a save file for the best score, and
 * the system events (pause overlay, quit, suspend).
 *
 *   main.c     game: rules, states, drawing
 *   gfx.c/h    2D layer: rectangles, rounded rects, discs, glows, text
 *   gfx_pgl.c  gfx backend for the console (pgl)
 *   snd.c/h    synthesised sound effects
 *   font_atlas.h  Plus Jakarta Sans baked by tools/make_font.py
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 The Pinstant SDK authors
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pinstant/pin.h>
#include "gfx.h"
#include "snd.h"

/* Gamepad codes from the pads ABI (pin_abi.h v1.7). Defined here too so the
 * game builds against older headers; without pads these events never come. */
#ifndef PIN_PAD_A
#define PIN_PAD_A      0
#define PIN_PAD_B      1
#define PIN_PAD_BACK   6
#define PIN_PAD_START  7
#define PIN_PAD_UP     10
#define PIN_PAD_DOWN   11
#define PIN_PAD_LEFT   12
#define PIN_PAD_RIGHT  13
#define PIN_PAD_AXIS_LX 0
#define PIN_PAD_AXIS_LY 1
#endif

/* ---------------------------------------------------------------- look */
#define C_VOID     HEX(0x0d0b10)
#define C_CARBON   HEX(0x17141c)
#define C_GRAPHITE HEX(0x25212b)
#define C_SLATE    HEX(0x39333f)
#define C_MIST     HEX(0xb8b2c0)
#define C_WHITE    HEX(0xffffff)
#define C_RASP_L   HEX(0xc55a81)
#define C_RASP     HEX(0xa32258)
#define C_RASP_D   HEX(0x691536)
#define C_GOLD     HEX(0xf2b84b)
#define C_ERROR    HEX(0xf06464)
/* Snake's own accent: a mint green body */
#define C_HEAD     HEX(0x8ef5c2)
#define C_BODY     HEX(0x48c78e)
#define C_TAIL     HEX(0x1d6b55)

/* ---------------------------------------------------------------- board */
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

static int state = ST_TITLE, pause_sel;
static float state_t, anim_t, shake, flash;
static int new_best;
static int demo;               /* the snake on the title screen plays itself */

/* ---------------------------------------------------------------- save */
#define SAVE_FILE "snake.sav"
#define SAVE_MAGIC 0x314b4e53u /* "SNK1" */
static struct save { uint32_t magic; int32_t best; int32_t games; int32_t total_food; } save;

static void save_load(void)
{
    struct save s;
    if (pin_save_read(SAVE_FILE, &s, sizeof s) == (int64_t)sizeof s && s.magic == SAVE_MAGIC)
        save = s;
    else {
        memset(&save, 0, sizeof save);
        save.magic = SAVE_MAGIC;
    }
}

static void save_store(void)
{
    if (pin_save_write(SAVE_FILE, &save, sizeof save) < 0) pin_log("snake: save failed");
}

/* ---------------------------------------------------------------- rng */
static uint32_t rng = 0x9e3779b9u;
static uint32_t rnd(void) { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return rng; }
static float frnd(void) { return (rnd() & 0xFFFFFF) / (float)0x1000000; }

/* ---------------------------------------------------------------- effects */
#define NPART 96
static struct part { float x, y, vx, vy, life, max, r; rgba_t c; } parts[NPART];
#define NPOP 8
static struct popup { float x, y, life; char s[12]; rgba_t c; } pops[NPOP];

static void burst(float x, float y, rgba_t c, int n, float speed)
{
    for (int i = 0; i < NPART && n > 0; i++) {
        if (parts[i].life > 0) continue;
        float a = frnd() * 6.2831853f, v = speed * (0.4f + frnd() * 0.8f);
        parts[i] = (struct part){ x, y, cosf(a) * v, sinf(a) * v, 0, 0.45f + frnd() * 0.35f, 3 + frnd() * 5, c };
        parts[i].life = parts[i].max;
        n--;
    }
}

static void popup(float x, float y, rgba_t c, const char *s)
{
    for (int i = 0; i < NPOP; i++)
        if (pops[i].life <= 0) {
            pops[i].x = x; pops[i].y = y; pops[i].life = 1; pops[i].c = c;
            snprintf(pops[i].s, sizeof pops[i].s, "%s", s);
            return;
        }
}

/* ---------------------------------------------------------------- rules */
static int on_snake(int x, int y, int skip_tail)
{
    for (int i = 0; i < G.len - (skip_tail ? 1 : 0); i++)
        if (G.body[i].x == x && G.body[i].y == y) return 1;
    return 0;
}

static struct cell free_cell(void)
{
    struct cell c;
    for (int tries = 0; tries < 4096; tries++) {
        c.x = (int8_t)(rnd() % GW);
        c.y = (int8_t)(rnd() % GH);
        if (!on_snake(c.x, c.y, 0) && !(c.x == G.food.x && c.y == G.food.y) &&
            !(G.bonus_t > 0 && c.x == G.bonus.x && c.y == G.bonus.y))
            return c;
    }
    c.x = c.y = -1;
    return c;
}

static void new_game(int is_demo)
{
    memset(&G, 0, sizeof G);
    G.len = 4;
    G.dir = DIR_RIGHT;
    for (int i = 0; i < G.len; i++) G.body[i] = (struct cell){ (int8_t)(8 - i), GH / 2 };
    G.prev_tail = (struct cell){ (int8_t)(8 - G.len), GH / 2 };
    G.step = 0.125f;
    G.alive = 1;
    G.food.x = -1;
    G.food = free_cell();
    demo = is_demo;
    memset(parts, 0, sizeof parts);
    memset(pops, 0, sizeof pops);
}

static float cx(float gx) { return BX + (gx + 0.5f) * CELL; }
static float cy(float gy) { return BY + (gy + 0.5f) * CELL; }

static void turn(int d)
{
    int last = G.nqueue ? G.queue[G.nqueue - 1] : G.dir;
    if (d == last || d == (last + 2) % 4 || G.nqueue >= 3) return;
    G.queue[G.nqueue++] = d;
    if (!demo) snd_play(SND_TURN);
}

/* Demo / autopilot: breadth-first search to the food through free cells,
 * else the move that keeps the most room. Good enough to look alive. */
static int flood(int sx, int sy, uint8_t *seen)
{
    static struct cell q[MAXLEN];
    int h = 0, t = 0, n = 0;
    q[t++] = (struct cell){ (int8_t)sx, (int8_t)sy };
    seen[sy * GW + sx] = 1;
    while (h < t) {
        struct cell c = q[h++];
        n++;
        for (int d = 0; d < 4; d++) {
            int x = c.x + DX[d], y = c.y + DY[d];
            if (x < 0 || y < 0 || x >= GW || y >= GH || seen[y * GW + x]) continue;
            seen[y * GW + x] = 1;
            q[t++] = (struct cell){ (int8_t)x, (int8_t)y };
        }
    }
    return n;
}

static int autopilot(void)
{
    uint8_t blocked[GW * GH];
    memset(blocked, 0, sizeof blocked);
    for (int i = 0; i < G.len - 1; i++) blocked[G.body[i].y * GW + G.body[i].x] = 1;
    /* BFS from the food back towards the head */
    static int16_t dist[GW * GH];
    static struct cell q[MAXLEN];
    for (int i = 0; i < GW * GH; i++) dist[i] = -1;
    struct cell tgt = G.bonus_t > 1.5f ? G.bonus : G.food;
    int h = 0, t = 0;
    q[t++] = tgt;
    dist[tgt.y * GW + tgt.x] = 0;
    while (h < t) {
        struct cell c = q[h++];
        for (int d = 0; d < 4; d++) {
            int x = c.x + DX[d], y = c.y + DY[d];
            if (x < 0 || y < 0 || x >= GW || y >= GH || dist[y * GW + x] >= 0 || blocked[y * GW + x]) continue;
            dist[y * GW + x] = dist[c.y * GW + c.x] + 1;
            q[t++] = (struct cell){ (int8_t)x, (int8_t)y };
        }
    }
    int best = -1, best_score = -1000000;
    for (int d = 0; d < 4; d++) {
        if (d == (G.dir + 2) % 4) continue;
        int x = G.body[0].x + DX[d], y = G.body[0].y + DY[d];
        if (x < 0 || y < 0 || x >= GW || y >= GH || blocked[y * GW + x]) continue;
        uint8_t seen[GW * GH];
        memcpy(seen, blocked, sizeof seen);
        int room = flood(x, y, seen);
        int s = room * 4;
        if (room >= G.len + 2 && dist[y * GW + x] >= 0) s += 100000 - dist[y * GW + x] * 8;
        if (d == G.dir) s += 2;
        if (s > best_score) { best_score = s; best = d; }
    }
    return best < 0 ? G.dir : best;
}

static void step(void)
{
    if (demo
#ifdef SNAKE_AUTOPILOT
        || 1
#endif
        ) {
        G.nqueue = 0;
        G.queue[G.nqueue++] = autopilot();
    }
    if (G.nqueue) {
        G.dir = G.queue[0];
        memmove(G.queue, G.queue + 1, sizeof(int) * 2);
        G.nqueue--;
    }
    int nx = G.body[0].x + DX[G.dir], ny = G.body[0].y + DY[G.dir];
    int eat = nx == G.food.x && ny == G.food.y;
    int eat_bonus = G.bonus_t > 0 && nx == G.bonus.x && ny == G.bonus.y;
    if (nx < 0 || ny < 0 || nx >= GW || ny >= GH || on_snake(nx, ny, !(eat || eat_bonus))) {
        G.alive = 0;
        return;
    }
    G.prev_tail = G.body[G.len - 1];
    int grow = eat || eat_bonus;
    if (grow && G.len < MAXLEN) G.len++;
    memmove(G.body + 1, G.body, sizeof(struct cell) * (size_t)(G.len - 1));
    G.body[0] = (struct cell){ (int8_t)nx, (int8_t)ny };
    if (grow) G.prev_tail = G.body[G.len - 1];
    if (eat) {
        G.eaten++;
        G.score += 10;
        burst(cx(nx), cy(ny), C_RASP_L, 22, 420);
        if (!demo) popup(cx(nx), cy(ny) - 30, C_WHITE, "+10");
        if (!demo) snd_play(SND_EAT);
        G.food = free_cell();
        if (G.eaten % 5 == 0 && G.bonus_t <= 0) {
            G.bonus = free_cell();
            G.bonus_t = 7.0f;
        }
        G.step = 0.125f - 0.0018f * (float)G.eaten;
        if (G.step < 0.062f) G.step = 0.062f;
    }
    if (eat_bonus) {
        int pts = 20 + (int)(G.bonus_t * 10);
        char s[12];
        snprintf(s, sizeof s, "+%d", pts);
        G.score += pts;
        G.bonus_t = 0;
        burst(cx(nx), cy(ny), C_GOLD, 36, 560);
        if (!demo) popup(cx(nx), cy(ny) - 30, C_GOLD, s);
        if (!demo) snd_play(SND_BONUS);
    }
}

static void game_over(void)
{
    state = ST_DYING;
    state_t = 0;
    shake = 1;
    flash = 1;
    snd_play(SND_DIE);
    for (int i = 0; i < G.len; i += 2) burst(cx(G.body[i].x), cy(G.body[i].y), C_BODY, 3, 260);
    save.games++;
    save.total_food += G.eaten;
    new_best = G.score > save.best;
    if (new_best) save.best = G.score;
    save_store();
}

/* ---------------------------------------------------------------- input */
enum { IN_UP = 1, IN_DOWN = 2, IN_LEFT = 4, IN_RIGHT = 8, IN_OK = 16, IN_BACK = 32, IN_PAUSE = 64 };
static int in_pressed;        /* edges this frame */
static int axis_dir = -1;     /* left stick, as a direction */
static int sys_paused;        /* the system overlay sent PAUSED */
static int resumed;           /* RESUMED: don't count the paused time */

static void on_event(const struct pin_event *e)
{
    snd_event(e);
    switch (e->type) {
    case PIN_EV_PAD_BUTTON:
        if (!e->value) break;
        switch (e->code) {
        case PIN_PAD_UP: in_pressed |= IN_UP; break;
        case PIN_PAD_DOWN: in_pressed |= IN_DOWN; break;
        case PIN_PAD_LEFT: in_pressed |= IN_LEFT; break;
        case PIN_PAD_RIGHT: in_pressed |= IN_RIGHT; break;
        case PIN_PAD_A: in_pressed |= IN_OK; break;
        case PIN_PAD_B: case PIN_PAD_BACK: in_pressed |= IN_BACK; break;
        case PIN_PAD_START: in_pressed |= IN_PAUSE; break;
        }
        break;
    case PIN_EV_PAD_AXIS:
        if (e->code == PIN_PAD_AXIS_LX || e->code == PIN_PAD_AXIS_LY) {
            static int lx, ly;
            if (e->code == PIN_PAD_AXIS_LX) lx = e->value; else ly = e->value;
            int d = -1;
            if (lx * lx + ly * ly > 16000 * 16000)
                d = abs(lx) > abs(ly) ? (lx > 0 ? DIR_RIGHT : DIR_LEFT) : (ly > 0 ? DIR_DOWN : DIR_UP);
            if (d != axis_dir && d >= 0) in_pressed |= 1 << (d == DIR_UP ? 0 : d == DIR_DOWN ? 1 : d == DIR_LEFT ? 2 : 3);
            axis_dir = d;
        }
        break;
    case PIN_EV_PAUSED: sys_paused = 1; break;
    case PIN_EV_RESUMED: sys_paused = 0; resumed = 1; break;
    case PIN_EV_SUSPENDING: save_store(); break;
    }
}

static void read_input(void)
{
    in_pressed = 0;
    pin_input_event_hook = on_event;
    pin_input_update();
    if (pin_key_pressed(PIN_KEY_UP) || pin_key_pressed(PIN_KEY_W)) in_pressed |= IN_UP;
    if (pin_key_pressed(PIN_KEY_DOWN) || pin_key_pressed(PIN_KEY_S)) in_pressed |= IN_DOWN;
    if (pin_key_pressed(PIN_KEY_LEFT) || pin_key_pressed(PIN_KEY_A)) in_pressed |= IN_LEFT;
    if (pin_key_pressed(PIN_KEY_RIGHT) || pin_key_pressed(PIN_KEY_D)) in_pressed |= IN_RIGHT;
    if (pin_key_pressed(PIN_KEY_ENTER) || pin_key_pressed(PIN_KEY_SPACE)) in_pressed |= IN_OK;
    if (pin_key_pressed(PIN_KEY_ESCAPE) || pin_key_pressed(PIN_KEY_P)) in_pressed |= IN_PAUSE;
    if (pin_key_pressed(PIN_KEY_BACKSPACE)) in_pressed |= IN_BACK;
}

/* ---------------------------------------------------------------- update */
static void start_play(void)
{
    new_game(0);
    state = ST_PLAY;
    state_t = 0;
    snd_play(SND_START);
}

static void update_snake(float dt)
{
    G.step_t += dt;
    while (G.step_t >= G.step && G.alive) {
        G.step_t -= G.step;
        step();
        if (!G.alive) {
            G.step_t = G.step;
            if (demo) { new_game(1); return; }
            game_over();
            return;
        }
    }
    if (G.bonus_t > 0) {
        G.bonus_t -= dt;
        if (G.bonus_t < 0) G.bonus_t = 0;
    }
}

static void update(float dt)
{
    anim_t += dt;
    state_t += dt;
    shake = shake > 0 ? shake - dt * 2.5f : 0;
    flash = flash > 0 ? flash - dt * 3.0f : 0;
    for (int i = 0; i < NPART; i++)
        if (parts[i].life > 0) {
            struct part *p = &parts[i];
            p->life -= dt;
            p->x += p->vx * dt; p->y += p->vy * dt;
            p->vx *= 1 - 3 * dt; p->vy *= 1 - 3 * dt;
        }
    for (int i = 0; i < NPOP; i++)
        if (pops[i].life > 0) { pops[i].life -= dt * 1.25f; pops[i].y -= 70 * dt; }

    int in = in_pressed;
    switch (state) {
    case ST_TITLE:
        update_snake(dt);
        if (in & IN_OK) start_play();
        break;
    case ST_PLAY:
        if (sys_paused || (in & IN_PAUSE)) {
            state = ST_PAUSE; pause_sel = 0; snd_play(SND_SELECT);
            break;
        }
        if (in & IN_UP) turn(DIR_UP);
        if (in & IN_DOWN) turn(DIR_DOWN);
        if (in & IN_LEFT) turn(DIR_LEFT);
        if (in & IN_RIGHT) turn(DIR_RIGHT);
        update_snake(dt);
        break;
    case ST_PAUSE:
        if (sys_paused) break;
        if (in & IN_UP) { pause_sel = (pause_sel + 2) % 3; snd_play(SND_SELECT); }
        if (in & IN_DOWN) { pause_sel = (pause_sel + 1) % 3; snd_play(SND_SELECT); }
        if (in & (IN_PAUSE | IN_BACK)) { state = ST_PLAY; break; }
        if (in & IN_OK) {
            snd_play(SND_SELECT);
            if (pause_sel == 0) state = ST_PLAY;
            else if (pause_sel == 1) start_play();
            else { new_game(1); state = ST_TITLE; state_t = 0; }
        }
        break;
    case ST_DYING:
        if (state_t > 0.9f) { state = ST_OVER; state_t = 0; }
        break;
    case ST_OVER:
        if (state_t > 0.4f && (in & IN_OK)) start_play();
        else if (state_t > 0.4f && (in & (IN_PAUSE | IN_BACK))) { new_game(1); state = ST_TITLE; state_t = 0; }
        break;
    }
}

/* ---------------------------------------------------------------- draw */
static float ox, oy;          /* screen shake offset */

static float ease_out(float t) { t = t < 0 ? 0 : t > 1 ? 1 : t; return 1 - (1 - t) * (1 - t) * (1 - t); }

static void draw_board(void)
{
    float x = BX + ox, y = BY + oy;
    gfx_glow(SCREEN_W / 2 + ox * 0.5f, y + GH * CELL / 2, 980, col_alpha(C_RASP_D, 0.35f));
    gfx_rrect(x - 14, y - 14, GW * CELL + 28, GH * CELL + 28, 28, C_SLATE);
    gfx_rrect(x - 12, y - 12, GW * CELL + 24, GH * CELL + 24, 26, C_CARBON);
    for (int j = 0; j < GH; j++)
        for (int i = (j & 1); i < GW; i += 2)
            gfx_rect(x + i * CELL, y + j * CELL, CELL, CELL, col_alpha(C_GRAPHITE, 0.55f));
}

static void draw_food(void)
{
    float pulse = 0.5f + 0.5f * sinf(anim_t * 5.0f);
    if (G.food.x >= 0) {
        float x = cx(G.food.x) + ox, y = cy(G.food.y) + oy;
        gfx_glow(x, y, 70 + pulse * 12, col_alpha(C_RASP_L, 0.55f));
        gfx_disc(x, y, 15 + pulse * 2, C_RASP);
        gfx_disc(x - 4, y - 4, 7, col_alpha(C_RASP_L, 0.9f));
        gfx_disc(x - 6, y - 6, 3, col_alpha(C_WHITE, 0.7f));
    }
    if (G.bonus_t > 0) {
        float x = cx(G.bonus.x) + ox, y = cy(G.bonus.y) + oy;
        float blink = G.bonus_t < 2 && (G.bonus_t - 0.25f * floorf(G.bonus_t * 4)) < 0.12f ? 0.35f : 1.0f;
        float s = ease_out((7.0f - G.bonus_t) * 4);
        gfx_glow(x, y, (90 + pulse * 16) * s, col_alpha(C_GOLD, 0.6f * blink));
        /* a four-point star: two rotated rounded bars */
        gfx_rrect(x - 19 * s, y - 7 * s, 38 * s, 14 * s, 7 * s, col_alpha(C_GOLD, blink));
        gfx_rrect(x - 7 * s, y - 19 * s, 14 * s, 38 * s, 7 * s, col_alpha(C_GOLD, blink));
        gfx_disc(x, y, 11 * s, col_alpha(HEX(0xffe3a3), blink));
        /* the timer, as a bar under it */
        gfx_rrect(x - 20, y + 28, 40, 5, 2.5f, col_alpha(C_SLATE, blink));
        gfx_rrect(x - 20, y + 28, 40 * G.bonus_t / 7.0f, 5, 2.5f, col_alpha(C_GOLD, blink));
    }
}

static void draw_snake(void)
{
    float t = G.step_t / G.step;
    if (t > 1) t = 1;
    float dead = state == ST_DYING || state == ST_OVER ? (state == ST_OVER ? 1 : ease_out(state_t / 0.9f)) : 0;
    /* polyline: interpolated head, cell centres, interpolated tail */
    static float px[MAXLEN + 2], py[MAXLEN + 2];
    int n = 0;
    px[n] = cx(G.body[1].x + (G.body[0].x - G.body[1].x) * t);
    py[n] = cy(G.body[1].y + (G.body[0].y - G.body[1].y) * t);
    n++;
    for (int i = 1; i < G.len; i++) { px[n] = cx(G.body[i].x); py[n] = cy(G.body[i].y); n++; }
    struct cell a = G.body[G.len - 1], b = G.prev_tail;
    px[n] = cx(a.x + (b.x - a.x) * (1 - t));
    py[n] = cy(a.y + (b.y - a.y) * (1 - t));
    n++;
    /* Draw the tube tail-first in short pieces, so colour and width change
     * smoothly along its length: overlapping anti-aliased discs every few
     * pixels (cheap on the GPU: a long snake is ~10k quads). */
    const float W = 34;
    float total = 0;
    for (int i = 0; i + 1 < n; i++) total += fabsf(px[i + 1] - px[i]) + fabsf(py[i + 1] - py[i]);
    if (total < 1) total = 1;
    float along = total;                     /* distance from the head */
    for (int i = n - 2; i >= 0; i--) {
        float x0 = px[i + 1], y0 = py[i + 1], x1 = px[i], y1 = py[i];  /* towards the head */
        float len = fabsf(x1 - x0) + fabsf(y1 - y0);
        int pieces = len < 1 ? 0 : (int)(len / 6) + 1;
        for (int k = 0; k <= pieces; k++) {
            float f = pieces ? (float)k / pieces : 1;
            float x = x0 + (x1 - x0) * f, y = y0 + (y1 - y0) * f;
            float d = (along - len * f) / total;          /* 0 head .. 1 tail */
            rgba_t c = d < 0.12f ? col_mix(C_HEAD, C_BODY, d / 0.12f) : col_mix(C_BODY, C_TAIL, (d - 0.12f) / 0.88f);
            c = col_mix(c, C_SLATE, dead * 0.8f);
            float w = W * (1 - 0.4f * d * d);
            gfx_disc(x + ox, y + oy, w / 2, c);
        }
        along -= len;
    }
    /* head: glow + eyes looking where it goes */
    float hx = px[0] + ox, hy = py[0] + oy;
    int d = G.dir;
    if (G.nqueue && state == ST_PLAY) d = G.dir;
    float fx = (float)DX[d], fy = (float)DY[d];
    if (!dead) gfx_glow(hx, hy, 90, col_alpha(C_HEAD, 0.22f));
    for (int s = -1; s <= 1; s += 2) {
        float ex = hx + fx * 2 + -fy * s * 9, ey = hy + fy * 2 + fx * s * 9;
        gfx_disc(ex, ey, 7, C_WHITE);
        if (dead) {
            gfx_rect(ex - 5, ey - 1.5f, 10, 3, C_VOID);
        } else
            gfx_disc(ex + fx * 2.5f, ey + fy * 2.5f, 3.5f, C_VOID);
    }
}

static void draw_effects(void)
{
    for (int i = 0; i < NPART; i++)
        if (parts[i].life > 0) {
            float k = parts[i].life / parts[i].max;
            gfx_disc(parts[i].x + ox, parts[i].y + oy, parts[i].r * k + 1, col_alpha(parts[i].c, k));
        }
    for (int i = 0; i < NPOP; i++)
        if (pops[i].life > 0) {
            float k = pops[i].life;
            gfx_text(FONT_BIG, pops[i].x + ox, pops[i].y + oy, 40, col_alpha(pops[i].c, k > 0.5f ? 1 : k * 2), ALIGN_CENTER, pops[i].s);
        }
}

/* Footer hints: "key|action|key|action", keys drawn as key caps. */
static void hints(float cxp, float y, const char *spec)
{
    char part[6][32];
    int n = 0;
    const char *p = spec;
    while (*p && n < 6) {
        int l = 0;
        while (*p && *p != '|' && l < 31) part[n][l++] = *p++;
        part[n++][l] = 0;
        if (*p == '|') p++;
    }
    const float ks = 22, ls = 24, pad = 14, gap1 = 12, gap2 = 44;
    float w = 0;
    for (int i = 0; i < n; i++)
        w += (i & 1) ? gfx_text_width(FONT_UI, ls, part[i]) + (i + 1 < n ? gap2 : 0)
                     : gfx_text_width(FONT_UI, ks, part[i]) + pad * 2 + gap1;
    float x = cxp - w / 2;
    for (int i = 0; i < n; i++) {
        if (i & 1) {
            x = gfx_text(FONT_UI, x, y, ls, C_MIST, ALIGN_LEFT, part[i]) + gap2;
        } else {
            float kw = gfx_text_width(FONT_UI, ks, part[i]) + pad * 2;
            gfx_rrect(x, y - 30, kw, 42, 10, C_SLATE);
            gfx_rrect(x, y - 30, kw, 38, 10, C_GRAPHITE);
            gfx_text(FONT_UI, x + pad, y - 1, ks, C_WHITE, ALIGN_LEFT, part[i]);
            x += kw + gap1;
        }
    }
}

static void draw_hud(void)
{
    char s[32];
    /* footer hints */
    float fy = SCREEN_H - SAFE_Y - 14;
    const char *hint = state == ST_PLAY ? "Arrows / WASD|move|Esc|pause"
                     : state == ST_PAUSE ? "Up / Down|choose|Enter|select|Esc|resume"
                     : state == ST_OVER ? "Enter|play again|Esc|title"
                     : "Enter|play|Arrows / WASD|move|Esc|pause";
    hints(SCREEN_W / 2, fy, hint);
    if (state == ST_TITLE) return;     /* the title card shows the name and best */
    /* left: wordmark */
    gfx_text(FONT_BIG, SAFE_X, SAFE_Y + 72, 76, C_WHITE, ALIGN_LEFT, "SNAKE");
    gfx_rrect(SAFE_X + 4, SAFE_Y + 92, 64, 6, 3, C_RASP_L);
    /* right: score and best */
    float rx = SCREEN_W - SAFE_X;
    snprintf(s, sizeof s, "%d", save.best > G.score || demo ? save.best : G.score);
    float bw = gfx_text_width(FONT_BIG, 56, s);
    gfx_text(FONT_BIG, rx, SAFE_Y + 72, 56, C_MIST, ALIGN_RIGHT, s);
    gfx_text(FONT_UI, rx - bw - 16, SAFE_Y + 72, 22, C_MIST, ALIGN_RIGHT, "BEST");
    float sx = rx - bw - 16 - gfx_text_width(FONT_UI, 22, "BEST") - 56;
    snprintf(s, sizeof s, "%d", demo ? 0 : G.score);
    float sw = gfx_text_width(FONT_BIG, 56, s);
    gfx_text(FONT_BIG, sx, SAFE_Y + 72, 56, C_WHITE, ALIGN_RIGHT, s);
    gfx_text(FONT_UI, sx - sw - 16, SAFE_Y + 72, 22, C_RASP_L, ALIGN_RIGHT, "SCORE");
    snprintf(s, sizeof s, "Length %d", G.len);
    if (!demo) gfx_text(FONT_UI, SAFE_X, fy, 24, col_alpha(C_MIST, 0.8f), ALIGN_LEFT, s);
}

static void panel(float w, float h, float appear)
{
    float a = ease_out(appear);
    gfx_rect(0, 0, SCREEN_W, SCREEN_H, col_alpha(C_VOID, 0.55f * a));
    float x = (SCREEN_W - w) / 2, y = (SCREEN_H - h) / 2 + (1 - a) * 40;
    gfx_glow(SCREEN_W / 2, y + h / 2, w * 0.9f, col_alpha(C_RASP, 0.25f * a));
    gfx_rrect(x - 2, y - 2, w + 4, h + 4, 30, col_alpha(C_SLATE, a));
    gfx_rrect(x, y, w, h, 28, col_alpha(HEX(0x17141c), 0.94f * a));
    gfx_vgrad(x + 40, y, w - 80, 4, col_alpha(C_RASP_L, a), col_alpha(C_RASP, a));
}

static void button(float x, float y, float w, const char *label, int sel, float a)
{
    if (sel) {
        gfx_rrect(x - 3, y - 3, w + 6, 70, 20, col_alpha(C_RASP_L, a));
        gfx_vgrad(x, y, w, 64, col_alpha(C_RASP, a), col_alpha(C_RASP_D, a));
        gfx_rrect(x, y, 18, 64, 9, 0);
    } else
        gfx_rrect(x, y, w, 64, 18, col_alpha(C_GRAPHITE, a));
    gfx_text(FONT_UI, x + w / 2, y + 44, 28, col_alpha(sel ? C_WHITE : C_MIST, a), ALIGN_CENTER, label);
}

static void draw_overlay(void)
{
    char s[48];
    if (state == ST_TITLE) {
        float a = ease_out(state_t * 2);
        gfx_rect(0, 0, SCREEN_W, SCREEN_H, col_alpha(C_VOID, 0.35f * a));
        float y = 470;
        gfx_glow(SCREEN_W / 2, y - 40, 520, col_alpha(C_RASP, 0.35f * a));
        gfx_text(FONT_BIG, SCREEN_W / 2 + 4, y + 6, 150, col_alpha(C_VOID, 0.6f * a), ALIGN_CENTER, "SNAKE");
        gfx_text(FONT_BIG, SCREEN_W / 2, y, 150, col_alpha(C_WHITE, a), ALIGN_CENTER, "SNAKE");
        gfx_rrect(SCREEN_W / 2 - 60, y + 30, 120, 8, 4, col_alpha(C_RASP_L, a));
        float p = 0.55f + 0.45f * sinf(anim_t * 3.2f);
        float bw = 360;
        gfx_rrect(SCREEN_W / 2 - bw / 2 - 3, y + 87, bw + 6, 78, 24, col_alpha(C_RASP_L, a * p));
        gfx_vgrad(SCREEN_W / 2 - bw / 2, y + 90, bw, 72, col_alpha(C_RASP, a), col_alpha(C_RASP_D, a));
        gfx_text(FONT_UI, SCREEN_W / 2, y + 138, 30, col_alpha(C_WHITE, a), ALIGN_CENTER, "Press Enter to play");
        if (save.best > 0) {
            snprintf(s, sizeof s, "Best  %d", save.best);
            gfx_text(FONT_UI, SCREEN_W / 2, y + 222, 26, col_alpha(C_MIST, a), ALIGN_CENTER, s);
        }
    } else if (state == ST_PAUSE) {
        panel(560, 420, 1);
        float x = (SCREEN_W - 560) / 2, y = (SCREEN_H - 420) / 2;
        gfx_text(FONT_BIG, SCREEN_W / 2, y + 100, 60, C_WHITE, ALIGN_CENTER, "PAUSED");
        static const char *items[3] = { "Resume", "Restart", "Quit to title" };
        for (int i = 0; i < 3; i++) button(x + 80, y + 150 + i * 82, 400, items[i], i == pause_sel, 1);
    } else if (state == ST_OVER) {
        float a = state_t * 3;
        panel(720, 430, a);
        float y = (SCREEN_H - 430) / 2 + (1 - ease_out(a)) * 40;
        a = ease_out(a);
        gfx_text(FONT_BIG, SCREEN_W / 2, y + 100, 64, col_alpha(C_WHITE, a), ALIGN_CENTER, "GAME OVER");
        snprintf(s, sizeof s, "%d", G.score);
        float pop = new_best ? 1 + 0.06f * sinf(anim_t * 6) : 1;
        gfx_text(FONT_BIG, SCREEN_W / 2, y + 250, 120 * pop, col_alpha(new_best ? C_GOLD : C_WHITE, a), ALIGN_CENTER, s);
        if (new_best)
            gfx_text(FONT_UI, SCREEN_W / 2, y + 310, 28, col_alpha(C_GOLD, a), ALIGN_CENTER, "New best score!");
        else {
            snprintf(s, sizeof s, "Best  %d", save.best);
            gfx_text(FONT_UI, SCREEN_W / 2, y + 310, 28, col_alpha(C_MIST, a), ALIGN_CENTER, s);
        }
        snprintf(s, sizeof s, "Length %d   -   %d fruit", G.len, G.eaten);
        gfx_text(FONT_UI, SCREEN_W / 2, y + 380, 24, col_alpha(C_MIST, a * 0.8f), ALIGN_CENTER, s);
    }
}

static void draw(void)
{
    float s = shake * shake * 14;
    ox = s * sinf(anim_t * 73);
    oy = s * cosf(anim_t * 61);
    gfx_begin(C_VOID);
    gfx_vgrad(0, 0, SCREEN_W, SCREEN_H, C_VOID, HEX(0x141119));
    draw_board();
    draw_food();
    draw_snake();
    draw_effects();
    draw_hud();
    if (flash > 0) gfx_rect(0, 0, SCREEN_W, SCREEN_H, col_alpha(C_ERROR, flash * 0.25f));
    draw_overlay();
    gfx_end();
}

/* ---------------------------------------------------------------- main */
int pin_main(int argc, char **argv)
{
    (void)argc; (void)argv;
    rng ^= (uint32_t)pin_time_us();
    if (!rng) rng = 1;
    save_load();
    gfx_init();
    snd_init();
    new_game(1);
    uint64_t last = pin_time_us();
    while (!pin_quit_requested()) {
        read_input();
        uint64_t now = pin_time_us();
        float dt = (float)(now - last) / 1e6f;
        last = now;
        if (resumed) { dt = 0; resumed = 0; }
        if (dt > 0.1f) dt = 0.1f;        /* a hitch never warps the snake */
        update(dt);
        draw();
        snd_update();
    }
    save_store();                        /* quit from the overlay */
    snd_shutdown();
    gfx_shutdown();
    return 0;
}
