/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 The Pinstant SDK authors */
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
#ifndef SNAKE_CART
    memset(parts, 0, sizeof parts);
    memset(pops, 0, sizeof pops);
#endif
}

#ifndef SNAKE_CART
static float cx(float gx) { return BX + (gx + 0.5f) * CELL; }
static float cy(float gy) { return BY + (gy + 0.5f) * CELL; }
#endif

static void turn(int d)
{
    int last = G.nqueue ? G.queue[G.nqueue - 1] : G.dir;
    if (d == last || d == (last + 2) % 4 || G.nqueue >= 3) return;
    G.queue[G.nqueue++] = d;
#ifndef SNAKE_CART
    if (!demo) snd_play(SND_TURN);
#endif
}

#ifndef SNAKE_CART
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
#endif

static void step(void)
{
#ifndef SNAKE_CART
    if (demo
#ifdef SNAKE_AUTOPILOT
        || 1
#endif
        ) {
        G.nqueue = 0;
        G.queue[G.nqueue++] = autopilot();
    }
#endif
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
#ifndef SNAKE_CART
        burst(cx(nx), cy(ny), C_RASP_L, 22, 420);
        if (!demo) popup(cx(nx), cy(ny) - 30, C_WHITE, "+10");
        if (!demo) snd_play(SND_EAT);
#endif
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
#ifndef SNAKE_CART
        char s[12];
        snprintf(s, sizeof s, "+%d", pts);
#endif
        G.score += pts;
        G.bonus_t = 0;
#ifndef SNAKE_CART
        burst(cx(nx), cy(ny), C_GOLD, 36, 560);
        if (!demo) popup(cx(nx), cy(ny) - 30, C_GOLD, s);
        if (!demo) snd_play(SND_BONUS);
#endif
    }
}
