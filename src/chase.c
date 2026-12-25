// SPDX-License-Identifier: AGPL-3.0-or-later
#include <stdlib.h>
#include <string.h>

#include "chase.h"
#include "sketch.h"

#define ROOM 1.6f               /* metres left free on both sides of its middle */
#define TALL 2.3f               /* what hangs higher is driven under */
#define GRIP 8.0f               /* m/s^2, in corners and when it brakes */
#define PULL 5.0f
#define SLOWEST 3.5f
#define FIRST 8.0f              /* its top speed at the start, what each second adds, and where that ends */
#define FASTER 0.10f
#define FASTEST 17.0f           /* with the lean that angle mode allows one gets to 19 */
#define FAR 20.0f               /* from here on it is being lost */
#define CAR_R 1.15f

/* ---- the road: the shortest way round the gates, on squares of a metre, and then smooth ---- */

enum { X0 = -122, Y0 = -67, WIDE = 194, HIGH = 194, CELLS = WIDE * HIGH };
typedef struct { uint8_t shut[CELLS], beside[CELLS], used[CELLS], queued[CELLS]; int32_t cost[CELLS], from[CELLS], queue[CELLS]; } map_t;

static int cell(float x, float y) {
    const int i = (int)floorf(x) - X0, j = (int)floorf(y) - Y0;
    return i < 1 || j < 1 || i >= WIDE - 1 || j >= HIGH - 1 ? 0 : j * WIDE + i;        /* 0: outside, shut */
}
static v3 middle(int c) { return v3_of((float)(c % WIDE + X0) + 0.5f, (float)(c / WIDE + Y0) + 0.5f, 0); }

static void shut(map_t *m, const float *land, const box_t *b) {
    if (b->c.z - b->half.z > land_at(land, b->c.x, b->c.y) + TALL) return;
    const m3 a = m3_yaw(b->yaw);
    const int r = (int)(hypotf(b->half.x, b->half.y) + ROOM) + 2;
    for (int j = -r; j <= r; j++)
        for (int i = -r; i <= r; i++) {
            const int c = cell(b->c.x + (float)i, b->c.y + (float)j);
            const v3 d = sub(middle(c), v3_of(b->c.x, b->c.y, 0));
            if (c && hypotf(fmaxf(0, fabsf(dot(d, a.r)) - b->half.x), fmaxf(0, fabsf(dot(d, a.f)) - b->half.y)) < ROOM) m->shut[c] = 1;
        }
}

/* Every cell's way to the one at to, by what it costs */
static void flood(map_t *m, int to) {
    static const int step[8] = { 1, -1, WIDE, -WIDE, WIDE + 1, WIDE - 1, -WIDE + 1, -WIDE - 1 };
    for (int i = 0; i < CELLS; i++) m->cost[i] = INT32_MAX;
    int head = 0, n = 1;
    m->cost[to] = 0;
    m->from[to] = to;
    m->queue[0] = to;
    while (n) {
        const int c = m->queue[head];
        head = (head + 1) % CELLS;
        n--;
        m->queued[c] = 0;
        for (int k = 0; k < 8; k++) {
            const int o = c + step[k];
            if (m->shut[o]) continue;
            const int32_t cost = m->cost[c] + (k < 4 ? 10 : 14) + 8 * m->beside[o] + 25 * m->used[o];
            if (cost >= m->cost[o]) continue;
            m->cost[o] = cost;
            m->from[o] = c;
            if (!m->queued[o]) { m->queued[o] = 1; m->queue[(head + n++) % CELLS] = o; }
        }
    }
}

static int free_near(const map_t *m, float x, float y) {
    for (int r = 0; r < 8; r++)
        for (int j = -r; j <= r; j++)
            for (int i = -r; i <= r; i++) {
                const int c = cell(x + (float)i, y + (float)j);
                if (c && !m->shut[c]) return c;
            }
    return 0;
}

static int survey(map_t *m, const world_t *w, v3 *way) {
    for (int c = 0; c < CELLS; c++) m->shut[c] = c % WIDE == 0 || c % WIDE == WIDE - 1 || c < WIDE || c >= CELLS - WIDE;
    for (int i = 0; i < w->boxes; i++) shut(m, w->land, &w->box[i]);
    for (int i = 0; i < w->movers; i++) {               /* all of where they go */
        box_t b = w->mover[i].b;
        const v3 s = w->mover[i].swing;
        const float r = hypotf(b.half.x, b.half.y);
        b.half = w->mover[i].spin ? v3_of(r, r, b.half.z) : v3_of(r + fabsf(s.x), r + fabsf(s.y), b.half.z + fabsf(s.z));
        b.yaw = 0;
        shut(m, w->land, &b);
    }
    for (int c = WIDE; c < CELLS - WIDE; c++) m->beside[c] = m->shut[c - 1] || m->shut[c + 1] || m->shut[c - WIDE] || m->shut[c + WIDE];
    const int first = free_near(m, 0, 9);
    int at = first, n = 0;
    for (int i = 0; i <= w->gates && at; i++) {
        const v3 g = w->gate[i % w->gates].c;
        const int to = i == w->gates ? first : free_near(m, g.x, g.y);
        if (!to || (i < w->gates && len(sub(middle(to), middle(at))) < 12)) continue;
        flood(m, to);
        /* no way there, or only one that is much longer: past it. The last leg has to be */
        const float far = len(sub(middle(to), middle(at)));
        if (m->cost[at] == INT32_MAX || (i < w->gates && (float)m->cost[at] > 10 * (2.5f * far + 25))) continue;
        for (; at != to && n < 4 * CHASE_ROAD; at = m->from[at]) {
            way[n++] = middle(at);
            /* not the same way again, if there is another */
            for (int j = -2; j <= 2; j++) for (int k = -2; k <= 2; k++) m->used[cell(way[n - 1].x + (float)j, way[n - 1].y + (float)k)] = 1;
        }
    }
    return at == first ? n : 0;
}

static int lay(chase_t *c, const world_t *w) {
    map_t *m = calloc(1, sizeof *m);
    v3 *way = malloc(4 * CHASE_ROAD * sizeof *way);
    c->road = malloc(CHASE_ROAD * sizeof *c->road);
    c->most = malloc(CHASE_ROAD * sizeof *c->most);
    int n = 0;
    if (m && way && c->road && c->most && (n = survey(m, w, way)) > 60) {
        for (int k = 0; k < 40; k++)
            for (int i = 0; i < n; i++) {
                const v3 p = mul(add(add(way[(i + n - 1) % n], way[(i + 1) % n]), mul(way[i], 0.5f)), 0.4f);
                if (!m->shut[cell(p.x, p.y)]) way[i] = p;
            }
        /* a point every metre, or a little less, so that the last is as far from the first */
        float all = 0, gone = 0;
        for (int i = 0; i < n; i++) all += len(sub(way[(i + 1) % n], way[i]));
        c->roads = (int)ceilf(all) < CHASE_ROAD ? (int)ceilf(all) : CHASE_ROAD;
        const float each = all / (float)c->roads;
        for (int i = 0, k = 0; k < c->roads; i++) {
            const v3 a = way[i % n], d = sub(way[(i + 1) % n], a);
            const float l = len(d);
            for (; k < c->roads && (float)k * each <= gone + l; k++) c->road[k] = mad(a, d, l > 0 ? ((float)k * each - gone) / l : 0);
            gone += l;
        }
    }
    free(m);
    free(way);
    return c->roads > 60 ? 0 : -1;
}

static v3 road_at(const chase_t *c, float at) {
    at -= (float)c->roads * floorf(at / (float)c->roads);
    const int i = (int)at % c->roads;
    return mad(c->road[i], sub(c->road[(i + 1) % c->roads], c->road[i]), at - (float)(int)at);
}

/* No faster into a corner than the tyres hold, nor than it can brake for one */
static void pace(chase_t *c) {
    for (int i = 0; i < c->roads; i++) {
        const v3 a = unit(sub(road_at(c, (float)i), road_at(c, (float)i - 2.5f))), b = unit(sub(road_at(c, (float)i + 2.5f), road_at(c, (float)i)));
        const float turn = acosf(clampf(dot(a, b), -1, 1)) / 2.5f;
        c->most[i] = clampf(sqrtf(GRIP / fmaxf(turn, 1e-3f)), SLOWEST, FASTEST);
    }
    for (int i = 2 * c->roads - 1; i >= 0; i--) {
        const float next = c->most[(i + 1) % c->roads];
        c->most[i % c->roads] = fminf(c->most[i % c->roads], sqrtf(next * next + 2 * GRIP * 0.8f));
    }
}

static void put_car(chase_t *c) {
    const v3 way = sub(road_at(c, c->at + 1.4f), road_at(c, c->at - 1.4f));
    c->p = mul(add(road_at(c, c->at + 1.4f), road_at(c, c->at - 1.4f)), 0.5f);
    c->p.z = land_at(c->land, c->p.x, c->p.y);
    c->m.u = land_up(c->land, c->p.x, c->p.y);          /* as the hill leans */
    c->m.r = unit(cross(way, c->m.u));
    c->m.f = cross(c->m.u, c->m.r);
}

/* ---- the game ---- */

void chase_reset(chase_t *c) {
    chase_t new = { .road = c->road, .land = c->land, .most = c->most, .roads = c->roads, .link = 1, .times = 1, .at = 2, .best = c->best };
    new.best.place = -1;
    *c = new;
    put_car(c);
}

int chase_new(chase_t *c, const world_t *w) {
    memset(c, 0, sizeof *c);
    c->land = w->land;
    if (lay(c, w)) { chase_free(c); return -1; }
    pace(c);
    chase_reset(c);
    return 0;
}

void chase_free(chase_t *c) {
    free(c->road);
    free(c->most);
    memset(c, 0, sizeof *c);
}

static void drive(chase_t *c, float dt) {
    const float top = c->waits ? 0 : fminf(FASTEST, FIRST + FASTER * c->t), want = fminf(top, c->most[(int)c->at % c->roads]);
    c->brakes -= dt;
    if (want < c->speed - 0.2f) c->brakes = 0.25f;
    c->speed = want > c->speed ? fminf(want, c->speed + PULL * dt) : fmaxf(want, c->speed - GRIP * dt);
    c->at = fmodf(c->at + c->speed * dt, (float)c->roads);
    put_car(c);
}

int chase_step(chase_t *c, sim_t *s, v3 look, float dt) {
    if (dt <= 0) return 0;
    const v3 to = sub(add(c->p, v3_of(0, 0, 0.7f)), s->p);
    c->far = len(to);
    c->near = 0;
    if (c->state == CHASE_READY) {
        if (!s->armed || s->landed || s->crashed) return 0;
        c->state = CHASE_ON;
    }
    if (c->state == CHASE_OVER) {
        c->over_t += dt;
        c->t += dt;
        drive(c, dt);
        return 0;
    }
    if (c->far < CAR_R + QUAD_R && !s->crashed) { sim_crash(s); c->hits++; }
    if (s->crashed && !c->crashed) {
        c->link -= 0.25f;
        c->waits = 1;
        c->wait_t = c->close_t = 0;
    }
    c->crashed = s->crashed;
    c->wait_t += dt;
    if (c->waits && !s->crashed && (c->far < CHASE_NEAR || c->wait_t > 20)) c->waits = 0;
    if (!c->waits) c->t += dt;
    drive(c, dt);
    /* near, and in the picture */
    c->near = !s->crashed && !s->landed && !c->waits && c->far < CHASE_NEAR && dot(look, to) > 0.5f * c->far;
    if (c->near) {
        c->close_t += dt;
        c->times = 1 + (int)(c->close_t / 8) < 5 ? 1 + (int)(c->close_t / 8) : 5;
        c->points += dt * (float)c->times * (20 + 5 * clampf(CHASE_NEAR - c->far, 0, 8));
        c->link = fminf(1, c->link + 0.12f * dt);
    } else if (c->far > FAR && !c->waits) {
        c->link -= dt * (0.06f + 0.08f * clampf((c->far - FAR) / 20, 0, 2));
        c->close_t = 0;
    }
    if (c->close_t <= 0) c->times = 1;
    if (c->link > 0) return 0;
    c->link = 0;
    c->state = CHASE_OVER;
    c->over_t = 0;
    return scores_join(&c->best, (int)c->points);
}

/* Along the road some metres behind the car, low enough to go under what the car goes under */
sticks_t chase_autopilot(const chase_t *c, const sim_t *s) {
    int at = 0;
    float near = 1e9f;
    /* where it is on the road, not farther back than the car has come */
    for (int i = -45; i < 10; i++) {
        const float d = len(sub(road_at(c, c->at + (float)i), v3_of(s->p.x, s->p.y, 0)));
        if (d < near) { near = d; at = i; }
    }
    const v3 aim = sub(road_at(c, c->at + (float)at + 1.2f + 0.3f * len(s->v)), v3_of(s->p.x, s->p.y, 0));
    const float behind = (float)-at, here = c->most[((int)c->at + at + 3 + c->roads) % c->roads];
    /* slower beside the road, or it would come back over it and into what stands on the other side */
    const float fast = fminf(fminf(fminf(16, 1.1f * here), fmaxf(5, 22 - 3 * fmaxf(0, near - 1))), fmaxf(0, c->speed + 0.9f * (behind - 6)));
    const v3 v = mul(unit(add(aim, v3_of(0, 1e-3f, 0))), fast), to = sub(c->p, s->p);
    /* over the ground here and a little ahead */
    float low = -1e9f;
    for (int i = 0; i < 9; i += 2) { const v3 r = road_at(c, c->at + (float)(at + i)); low = fmaxf(low, land_at(c->land, r.x, r.y)); }
    low = fmaxf(low, land_at(c->land, s->p.x, s->p.y));
    const v3 up = land_up(c->land, s->p.x, s->p.y);
    const float climb = -(up.x * s->v.x + up.y * s->v.y) / up.z;        /* with the slope */
    const float air = 0.15f + 0.03f * fast;             /* what the air takes */
    return sim_steer(s, v3_of(3 * (v.x - s->v.x) + air * v.x, 3 * (v.y - s->v.y) + air * v.y, 5 * (climb + clampf(3 * (low + 1.5f - s->p.z), -5, 5) - s->v.z)),
                     atan2f(-to.x, to.y) - atan2f(-s->m.f.x, s->m.f.y));
}

int chase_tris(const chase_t *c, const world_t *car, v3 cam, const m3 *look, tri_t *out) {
    sketch_t s = { out, 0, CHASE_TRIS, cam, *look };
    s.n = world_shadow(car, c->land, c->p, &c->m, out);
    world_place(car, c->p, &c->m, out + s.n);
    s.n += car->tris;
    for (int k = -1; k <= 1; k += 2) {                  /* the lights behind */
        const v3 at = add(mad(mad(c->p, c->m.f, -1.93f), c->m.r, 0.62f * (float)k), mul(c->m.u, 0.72f)), x = mul(c->m.r, 0.2f), z = mul(c->m.u, 0.09f);
        const uint32_t rgb = c->brakes > 0 || c->waits ? 0xff2010 : 0x8c1410;
        sketch_facet(&s, sub(sub(at, x), z), sub(add(at, x), z), add(add(at, x), z), rgb, 1.1f);
        sketch_facet(&s, sub(sub(at, x), z), add(add(at, x), z), add(sub(at, x), z), rgb, 1.1f);
    }
    /* dust: where it has just been, more of it the faster */
    const int puffs = (int)clampf((c->speed - 4) * 1.6f, 0, 18);
    for (int k = 0; k < puffs; k++) {
        const int spot = (int)c->at - 1 - k / 2;
        const float back = c->at - (float)spot, u = (float)((unsigned)(spot * 7919 + k % 2 * 104729) % 97) / 97, r = 0.06f + 0.018f * back;
        if (back < 1.6f || back > 5) continue;
        v3 p = add(mad(road_at(c, (float)spot), c->m.r, (k & 1 ? 0.8f : -0.8f) + 0.5f * (u - 0.5f)), v3_of(0, 0, 0.12f + 0.07f * back * (0.5f + u)));
        p.z += land_at(c->land, p.x, p.y) - dot(c->m.r, v3_of(0, 0, (k & 1 ? 0.8f : -0.8f) + 0.5f * (u - 0.5f)));
        for (int i = 0; i < 4; i++) {                   /* six corners */
            const float a = FS_PI / 3, b = a * (float)(i + 1), d = a * (float)(i + 2);
            sketch_facet(&s, mad(p, look->r, r), add(p, add(mul(look->r, r * cosf(b)), mul(look->u, r * sinf(b)))),
                         add(p, add(mul(look->r, r * cosf(d)), mul(look->u, r * sinf(d)))), 0xc8b094, 0.9f);
        }
    }
    if (c->state != CHASE_OVER) {
        const v3 to = add(c->p, v3_of(0, 0, 0.8f));
        if (c->far > 9) sketch_mark(&s, to, 1.0f, c->far > FAR ? 0xff4030 : c->far > CHASE_NEAR ? 0xffb020 : 0x60ff70);
        sketch_arrow(&s, to);
    }
    return s.n;
}
