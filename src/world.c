// SPDX-License-Identifier: AGPL-3.0-or-later
#include <stdlib.h>
#include <string.h>

#include "courses.h"
#include "world.h"

#define BAR 0.15f               /* half a gate bar: thinner ones shimmer in the distance at this resolution */

static v3 light_on(const theme_t *t, v3 n) {
    const float sun = fmaxf(0, dot(n, SUN)), sky = 0.8f + 0.2f * n.z;
    return add(mul(t->shade, sky), mul(t->sun, sun));     /* warm in the sun, cool out of it */
}

static int put_tri(world_t *w, v3 a, v3 b, v3 c, uint32_t rgb, int gate) {
    if (w->tris == w->cap_tri) {
        const int cap = w->cap_tri ? 2 * w->cap_tri : 1024;
        tri_t *t = realloc(w->tri, (size_t)cap * sizeof *t);
        if (!t) return -1;
        w->tri = t;
        w->cap_tri = cap;
    }
    const v3 n = unit(cross(sub(b, a), sub(c, a)));
    w->tri[w->tris++] = (tri_t){ { a, b, c }, n, light_on(&w->theme, n), rgb, gate };
    return 0;
}

static int put_quad(world_t *w, v3 a, v3 b, v3 c, v3 d, uint32_t rgb, int gate) {
    return put_tri(w, a, b, c, rgb, gate) || put_tri(w, a, c, d, rgb, gate) ? -1 : 0;
}

/* What was put since the last group */
static int put_group(world_t *w, float seen) {
    const int first = w->groups ? w->group[w->groups - 1].first + w->group[w->groups - 1].count : 0;
    if (first == w->tris) return 0;
    if (w->groups == w->cap_group) {
        const int cap = w->cap_group ? 2 * w->cap_group : 128;
        group_t *n = realloc(w->group, (size_t)cap * sizeof *n);
        if (!n) return -1;
        w->group = n;
        w->cap_group = cap;
    }
    v3 lo = w->tri[first].v[0], hi = lo;
    for (int i = first; i < w->tris; i++)
        for (int k = 0; k < 3; k++) {
            const v3 v = w->tri[i].v[k];
            lo = v3_of(fminf(lo.x, v.x), fminf(lo.y, v.y), fminf(lo.z, v.z));
            hi = v3_of(fmaxf(hi.x, v.x), fmaxf(hi.y, v.y), fmaxf(hi.z, v.z));
        }
    const v3 c = mul(add(lo, hi), 0.5f);
    w->group[w->groups++] = (group_t){ first, w->tris - first, c, len(sub(hi, c)) + 0.01f, seen };
    return 0;
}

/* Something to hit */
static int put_solid(world_t *w, box_t b) {
    if (w->boxes == w->cap_box) {
        const int cap = w->cap_box ? 2 * w->cap_box : 64;
        box_t *n = realloc(w->box, (size_t)cap * sizeof *n);
        if (!n) return -1;
        w->box = n;
        w->cap_box = cap;
    }
    w->box[w->boxes++] = b;
    return 0;
}

float world_ground(const world_t *w, float x, float y) { return land_at(w->land, x, y); }

static v3 along_sun(const world_t *w, v3 p) { return land_shade(w->land, p, SUN); }

/* What a triangle in the sun keeps off the ground */
static int cast(world_t *w, v3 a, v3 b, v3 c) {
    if (dot(cross(sub(b, a), sub(c, a)), SUN) <= 0) return 0;
    if (put_tri(w, along_sun(w, a), along_sun(w, b), along_sun(w, c), 0, SHADOW)) return -1;
    w->tri[w->tris - 1].n = v3_of(0, 0, 1);
    return 0;
}

/* Something to see; to cast a shadow instead with gate SHADOW */
static int put_box(world_t *w, box_t b, uint32_t rgb, int gate) {
    const m3 m = m3_yaw(b.yaw);
    v3 p[8];
    for (int i = 0; i < 8; i++)
        p[i] = mad(mad(mad(b.c, m.r, i & 1 ? b.half.x : -b.half.x), m.f, i & 2 ? b.half.y : -b.half.y), m.u, i & 4 ? b.half.z : -b.half.z);
    static const uint8_t face[6][4] = {                 /* counterclockwise from outside; the last is the underside */
        { 0, 1, 5, 4 }, { 1, 3, 7, 5 }, { 3, 2, 6, 7 }, { 2, 0, 4, 6 }, { 4, 5, 7, 6 }, { 2, 3, 1, 0 },
    };
    const int faces = b.c.z - b.half.z < world_ground(w, b.c.x, b.c.y) + 0.01f ? 5 : 6;
    for (int f = 0; f < faces; f++) {
        const uint8_t *q = face[f];
        if (gate == SHADOW ? cast(w, p[q[0]], p[q[1]], p[q[2]]) || cast(w, p[q[0]], p[q[2]], p[q[3]])
                           : put_quad(w, p[q[0]], p[q[1]], p[q[2]], p[q[3]], rgb, gate)) return -1;
    }
    return 0;
}

m3 gate_axes(const gate_t *g) {
    const m3 m = m3_yaw(g->yaw);
    return g->dive ? (m3){ m.r, v3_of(0, 0, -1), m.f } : m;
}

/* A bar or post in stripes along its length, both ends in rgb; those belong to the gate */
static int put_striped(world_t *w, box_t b, uint32_t rgb, int gate) {
    const m3 m = m3_yaw(b.yaw);
    const float x = b.half.x, y = b.half.y, z = b.half.z, most = fmaxf(x, fmaxf(y, z));
    const v3 way = most == z ? m.u : most == x ? m.r : m.f;
    int n = (int)(most / 0.4f) | 1;
    if (n > 9) n = 9;
    if (most == z) b.half.z /= (float)n; else if (most == x) b.half.x /= (float)n; else b.half.y /= (float)n;
    const v3 c = b.c;
    for (int i = 0; i < n; i++) {
        b.c = mad(c, way, (((float)i + 0.5f) / (float)n * 2 - 1) * most);
        if (put_box(w, b, i & 1 ? 0xf2f4f5 : rgb, i & 1 ? NO_GATE : gate)) return -1;
    }
    return 0;
}

#define DUG 0.5f                /* how far posts go into the ground, or a roof */

static int gate_parts(const gate_t *g, box_t part[8]) {
    const m3 m = m3_yaw(g->yaw);
    const v3 foot = v3_of(g->c.x, g->c.y, 0);
    int n = 0;
    if (g->dive) {
        const float x = g->w / 2 + BAR, y = g->h / 2 + BAR, z = g->c.z;
        for (int s = -1; s <= 1; s += 2) {
            part[n++] = (box_t){ add(mad(foot, m.f, (float)s * y), v3_of(0, 0, z)), v3_of(g->w / 2, BAR, BAR), g->yaw };
            part[n++] = (box_t){ add(mad(foot, m.r, (float)s * x), v3_of(0, 0, z)), v3_of(BAR, g->h / 2, BAR), g->yaw };
            for (int t = -1; t <= 1; t += 2)
                part[n++] = (box_t){ add(mad(mad(foot, m.r, (float)s * x), m.f, (float)t * y), v3_of(0, 0, (z + BAR + g->floor - DUG) / 2)),
                                     v3_of(BAR, BAR, (z + BAR - g->floor + DUG) / 2), g->yaw };
        }
        return n;
    }
    const float side = g->w / 2 + BAR, top = g->c.z + g->h / 2 + 2 * BAR, sill = g->c.z - g->h / 2, base = g->floor - DUG, tall = (top - base) / 2;
    for (int s = -1; s <= 1; s += 2)
        part[n++] = (box_t){ add(mad(foot, m.r, (float)s * side), v3_of(0, 0, base + tall)), v3_of(BAR, BAR, tall), g->yaw };
    part[n++] = (box_t){ v3_of(foot.x, foot.y, top - BAR), v3_of(g->w / 2, BAR, BAR), g->yaw };
    if (sill - g->floor > 0.7f) part[n++] = (box_t){ v3_of(foot.x, foot.y, sill - BAR), v3_of(g->w / 2, BAR, BAR), g->yaw };
    return n;
}

/* shadows: only those */
static int put_gate(world_t *w, int i, int shadows) {
    const gate_t *g = &w->gate[i];
    const uint32_t blue = 0x2f6fc4, white = 0xf2f4f5;
    box_t part[8];
    const int parts = gate_parts(g, part);
    /* one over another has its posts in the same place: a little wider, or the two would flicker */
    float more = 0;
    for (int k = 0; k < i; k++) if (hypotf(w->gate[k].c.x - g->c.x, w->gate[k].c.y - g->c.y) < 0.5f) more += 0.02f;
    for (int k = 0; k < parts; k++) {
        box_t seen = part[k];
        seen.half = add(seen.half, v3_of(more, more, 0));
        if (shadows ? put_box(w, part[k], 0, SHADOW) : put_solid(w, part[k]) || put_striped(w, seen, blue, i)) return -1;
    }
    if ((i && !(w->sprint && i == w->gates - 1)) || shadows) return 0;
    /* the start and finish: a chequered board on top, seen from both sides */
    enum { ACROSS = 12, UP = 3 };
    const m3 m = m3_yaw(g->yaw);
    const float cell = (g->w + 4 * BAR) / ACROSS, top = g->c.z + g->h / 2 + 2 * BAR;
    for (int f = -1; f <= 1; f += 2)
        for (int c = 0; c < ACROSS * UP; c++) {
            const v3 at = v3_of(g->c.x, g->c.y, top + (float)(c / ACROSS) * cell);
            const v3 a = mad(at, m.r, (float)f * ((float)(c % ACROSS) - ACROSS / 2) * cell);
            const v3 b = mad(a, m.r, (float)f * cell), up = v3_of(0, 0, cell);
            if (put_quad(w, a, b, add(b, up), add(a, up), (c / ACROSS + c % ACROSS) & 1 ? 0x1b1d20 : white, NO_GATE)) return -1;
        }
    return put_solid(w, (box_t){ v3_of(g->c.x, g->c.y, top + UP * cell / 2), v3_of(g->w / 2 + 2 * BAR, BAR, UP * cell / 2), g->yaw });
}

typedef struct { v3 base; float h, turn; uint32_t rgb; } tree_t;

/* Three cones on a trunk. Its shadow is that of two */
static int see_tree(world_t *w, const tree_t *t, int shadow) {
    enum { SIDES = 7 };
    const float x = t->base.x, y = t->base.y, z = t->base.z, h = t->h;
    if (put_box(w, (box_t){ v3_of(x, y, z + h * 0.1f), v3_of(0.16f, 0.16f, h * 0.2f), t->turn }, 0x75543a, shadow ? SHADOW : NO_GATE)) return -1;
    static const struct { float r, z0, z1; int tint; } tier[3] = { { 0.28f, 0.18f, 0.62f, 82 }, { 0.22f, 0.40f, 0.82f, 100 }, { 0.15f, 0.62f, 1, 120 } };
    for (int k = 0; k < 3; k++) {
        if (shadow && k == 1) continue;
        uint32_t rgb = 0;
        for (int s = 0; s < 24; s += 8) rgb |= ((t->rgb >> s & 255) * (uint32_t)tier[k].tint / 128) << s;
        const v3 tip = v3_of(x, y, z + h * tier[k].z1), hub = v3_of(x, y, z + h * tier[k].z0);
        for (int i = 0; i < SIDES; i++) {
            const float a = t->turn + (float)k + 2 * FS_PI * (float)i / SIDES, b = a + 2 * FS_PI / SIDES, r = h * tier[k].r;
            const v3 p = add(hub, v3_of(r * cosf(a), r * sinf(a), 0)), q = add(hub, v3_of(r * cosf(b), r * sinf(b), 0));
            if (shadow ? cast(w, p, q, tip) : put_tri(w, p, q, tip, rgb, NO_GATE) || put_tri(w, q, p, hub, rgb, NO_GATE)) return -1;
        }
    }
    return 0;
}

static int hit_tree(world_t *w, const tree_t *t) {
    const float x = t->base.x, y = t->base.y, z = t->base.z, h = t->h, r = h * 0.28f;
    return put_solid(w, (box_t){ v3_of(x, y, z + h * 0.2f), v3_of(0.18f, 0.18f, h * 0.2f), 0 }) ||
           put_solid(w, (box_t){ v3_of(x, y, z + h * 0.5f), v3_of(r * 0.45f, r * 0.45f, h * 0.25f), 0 }) ? -1 : 0;
}

/* Walls with rows of windows from base up, and a flat roof with a rim */
static int see_house(world_t *w, const box_t *b, float base, uint32_t rgb) {
    const float rim = 0.25f, high = b->c.z + b->half.z - base;
    box_t roof = *b;
    roof.c.z = base + high + rim / 2;
    roof.half = v3_of(b->half.x + rim, b->half.y + rim, rim);
    if (put_box(w, *b, rgb, NO_GATE) || put_box(w, roof, 0x6d6a68, NO_GATE) || put_group(w, 1e9f)) return -1;
    for (int side = 0; side < 4; side++) {
        const m3 m = m3_yaw(b->yaw + FS_PI / 2 * (float)side);          /* looking out of this side */
        const float out = (side & 1 ? b->half.x : b->half.y) + 0.06f, wide = 2 * (side & 1 ? b->half.y : b->half.x);
        const int cols = (int)(wide / 3.4f), rows = (int)(high / 3.4f);
        for (int c = 0; c < cols * rows; c++) {
            const float x = ((float)(c % cols) + 0.5f) * wide / (float)cols - wide / 2, z = ((float)(c / cols) + 0.32f) * high / (float)rows;
            const v3 at = add(mad(mad(v3_of(b->c.x, b->c.y, base), m.f, out), m.r, x), v3_of(0, 0, z));
            const v3 half = mul(m.r, 0.8f), up = v3_of(0, 0, 1.6f);
            if (put_quad(w, add(at, half), sub(at, half), add(sub(at, half), up), add(add(at, half), up),
                         (c * 7 + side * 3) % 5 ? 0x35485c : 0xe9cf8d, NO_GATE)) return -1;
        }
        for (int i = w->group[w->groups - 1].first + w->group[w->groups - 1].count; i < w->tris && w->night; i++)
            if (w->tri[i].rgb == 0xe9cf8d) w->tri[i].light = v3_of(0.95f, 0.88f, 0.75f);
        if (put_group(w, 80)) return -1;                /* a side's windows: only from this near */
    }
    return 0;
}

static float path_distance(const world_t *w, float x, float y) {
    float best = 1e9f;
    for (int i = 0; i < world_ways(w); i++) {
        const v3 a = w->gate[i].c, b = w->gate[(i + 1) % w->gates].c;
        const float dx = b.x - a.x, dy = b.y - a.y;
        const float t = clampf(((x - a.x) * dx + (y - a.y) * dy) / (dx * dx + dy * dy), 0, 1);
        best = fminf(best, hypotf(a.x + t * dx - x, a.y + t * dy - y));
    }
    return best;
}

int world_ways(const world_t *w) { return w->sprint ? w->gates - 1 : w->gates; }

v3 world_way(const world_t *w, int i, float t, float *yaw) {
    const gate_t *a = &w->gate[i], *b = &w->gate[(i + 1) % w->gates];
    const float far = hypotf(b->c.x - a->c.x, b->c.y - a->c.y), t2 = t * t, t3 = t2 * t;
    const v3 da = mul(m3_yaw(a->yaw).f, far), db = mul(m3_yaw(b->yaw).f, far);
    const v3 on = add(add(mul(a->c, 6 * t2 - 6 * t), mul(da, 3 * t2 - 4 * t + 1)), add(mul(b->c, 6 * t - 6 * t2), mul(db, 3 * t2 - 2 * t)));
    *yaw = atan2f(-on.x, on.y);
    return add(add(mul(a->c, 2 * t3 - 3 * t2 + 1), mul(da, t3 - 2 * t2 + t)), add(mul(b->c, 3 * t2 - 2 * t3), mul(db, t3 - t2)));
}

static float way_distance(const world_t *w, float x, float y) {
    float best = hypotf(x, y), yaw;                     /* the start counts */
    for (int i = 0; i < world_ways(w); i++)
        for (float t = 0; t <= 1; t += 0.05f) {
            const v3 p = world_way(w, i, t, &yaw);
            best = fminf(best, hypotf(p.x - x, p.y - y));
        }
    return best;
}

/* How far what stands on a slope goes into the ground */
#define SUNK 6.0f

/* Cliffs on both sides of the way: blocks of rock, left out where they would stand in it */
enum { ROCKS = 240, THINGS = 48 };
static int cliffs(const world_t *w, thing_t *rock) {
    int n = 0;
    uint32_t seed = 11;
    for (int i = 0; i < world_ways(w); i++) {
        const v3 a = w->gate[i].c, b = w->gate[i + 1].c;
        const int steps = (int)(hypotf(b.x - a.x, b.y - a.y) / 6.5f) + 1;
        for (int k = 0; k < steps; k++)
            for (int side = -1; side <= 1; side += 2) {
                float yaw;
                const v3 p = world_way(w, i, (float)k / (float)steps, &yaw);
                seed = seed * 1664525u + 1013904223u;
                const float u = (float)(seed >> 8 & 255) / 255, v = (float)(seed >> 16 & 255) / 255, wide = 4 + 2 * u, high = (p.z - world_ground(w, p.x, p.y)) / 2 + 3.5f + 2.5f * v;
                const v3 at = mad(p, m3_yaw(yaw).r, (float)side * (5.5f + wide + 1.5f * v));
                if (n == ROCKS || way_distance(w, at.x, at.y) < 4.8f + wide) continue;
                const int tone = 200 + (int)(55 * u);
                rock[n++] = (thing_t){ { v3_of(at.x, at.y, world_ground(w, at.x, at.y) + high - SUNK / 2), v3_of(wide, 4.6f, high + SUNK / 2), yaw + 0.25f * (u - 0.5f) },
                                       (uint32_t)(186 * tone / 255) << 16 | (uint32_t)(122 * tone / 255) << 8 | (uint32_t)(84 * tone / 255), BLOCK };
            }
    }
    return n;
}

static int thing_drawn(world_t *w, const thing_t *t) {
    return t->kind == HOUSE ? see_house(w, &t->b, t->b.c.z - t->b.half.z + SUNK, t->rgb) : t->kind == POLE ? put_striped(w, t->b, t->rgb, NO_GATE) : put_box(w, t->b, t->rgb, NO_GATE);
}

int world_races(void) { return (int)(sizeof COURSES / sizeof COURSES[0]); }

/* The same colours by moonlight */
static theme_t by_night(const theme_t *t) {
    const v3 g = t->grass, d = t->dirt;
    return (theme_t){ { 30, 38, 66 }, { 7, 10, 30 }, { g.x * 0.36f, g.y * 0.44f, g.z * 0.62f }, { d.x * 0.45f, d.y * 0.51f, d.z * 0.70f },
                      { 0.28f, 0.32f, 0.42f }, { 0.28f, 0.32f, 0.47f } };
}

/* What is there from a triangle on shines by itself */
static void shine(world_t *w, int first, float light, int gates) {
    for (int i = first; i < w->tris && w->night; i++)
        if (!gates || w->tri[i].gate >= 0) w->tri[i].light = v3_of(light, light, light);
}

static int see_stars(world_t *w) {
    enum { STARS = 170 };
    uint32_t seed = 3;
    for (int i = 0; i < STARS; i++) {
        float u[4];
        for (int k = 0; k < 4; k++) { seed = seed * 1664525u + 1013904223u; u[k] = (float)(seed >> 8) / 16777216.0f; }
        const float up = 0.12f + 0.86f * u[0], turn = 2 * FS_PI * u[1], flat = sqrtf(1 - up * up), r = 2.2f + 3.2f * u[2] * u[2] * u[2];
        const v3 way = v3_of(flat * cosf(turn), flat * sinf(turn), up), c = mul(way, 2000);
        const v3 x = unit(cross(v3_of(0, 0, 1), way)), y = cross(way, x);
        const uint32_t tone = 130 + (uint32_t)(125 * u[2]);
        if (put_tri(w, mad(c, y, r), mad(mad(c, x, r), y, -r * 0.7f), mad(mad(c, x, -r), y, -r * 0.7f), tone << 16 | tone << 8 | (tone + 255) / 2, STAR)) return -1;
        w->tri[w->tris - 1].light = v3_of(1, 1, 1);
        w->tri[w->tris - 1].n = mul(way, -1);
    }
    return 0;
}

/* Do two plots touch? Along each of their four sides' directions: is there a gap between them */
static int touching(const plot_t *a, const plot_t *b) {
    const v3 d = v3_of(b->x - a->x, b->y - a->y, 0);
    const m3 m[2] = { m3_yaw(a->yaw), m3_yaw(b->yaw) };
    for (int k = 0; k < 4; k++) {
        const v3 way = k & 1 ? m[k / 2].f : m[k / 2].r;
        const float reach = a->hx * fabsf(dot(m[0].r, way)) + a->hy * fabsf(dot(m[0].f, way)) + b->hx * fabsf(dot(m[1].r, way)) + b->hy * fabsf(dot(m[1].f, way));
        if (fabsf(dot(d, way)) > reach) return 0;
    }
    return 1;
}

/* The courses are written for level ground. This lays the land under one, and lifts all that is on it: what touches each
 * other as one, on a level spot, so that it still fits together */
static int settle(world_t *w, const course_t *c, int race, thing_t *thing) {
    enum { PLOTS = 1 + THINGS + 32 + 16 };
    plot_t plot[PLOTS];
    int flat[PLOTS], n = 0;
    float at[PLOTS];
    if (c->things > THINGS || c->gates > 32 || c->movers > 16) return -1;
    if (c->movers && !(w->mover = malloc((size_t)c->movers * sizeof *w->mover))) return -1;
    if (c->movers) memcpy(w->mover, c->mover, (size_t)c->movers * sizeof *w->mover);
    w->movers = c->movers;
    if (c->things) memcpy(thing, c->thing, (size_t)c->things * sizeof *thing);
    plot[n++] = (plot_t){ 0, 0, 1, 1, 0, 0 };           /* the start */
    for (int i = 0; i < c->gates; i++) {
        const gate_t *g = &c->gate[i];
        plot[n++] = (plot_t){ g->c.x, g->c.y, g->w / 2 + 2 * BAR, g->dive ? g->h / 2 + 2 * BAR : BAR, g->yaw, 0 };
    }
    for (int i = 0; i < c->things; i++) {
        const box_t *b = &c->thing[i].b;
        plot[n++] = (plot_t){ b->c.x, b->c.y, b->half.x, b->half.y, b->yaw, 0 };
    }
    for (int i = 0; i < c->movers; i++) {               /* all of where it goes */
        const mover_t *m = &c->mover[i];
        const float r = hypotf(m->b.half.x, m->b.half.y);
        plot[n++] = (plot_t){ m->b.c.x, m->b.c.y, r + fabsf(m->swing.x), r + fabsf(m->swing.y), 0, 0 };
    }
    for (int i = 0; i < n; i++) plot[i].level = i;
    for (int i = 0; i < n; i++)
        for (int j = 0; j < i; j++) {
            const int from = plot[i].level, to = plot[j].level;
            if (from != to && touching(&plot[i], &plot[j])) for (int k = 0; k < n; k++) if (plot[k].level == from) plot[k].level = to;
        }
    /* a house, also with a gate on its roof, stands on the slope as it is */
    for (int l = 0; l < n; l++) {
        flat[l] = 0;
        for (int i = 0; i < n; i++) {
            const int gate = i - 1, stands = gate - c->gates;
            if (plot[i].level == l && !(gate >= 0 && stands < 0 ? c->gate[gate].floor > 0 : stands >= 0 && stands < c->things && c->thing[stands].kind == HOUSE)) flat[l] = 1;
        }
    }
    if (!(w->land = land_make(c->hills, 100 + 10 * race, plot, n, flat, at, n))) return -1;
    for (int i = 0; i < c->gates; i++) {
        const float up = at[plot[1 + i].level];
        w->gate[i].c.z += up;
        w->gate[i].floor += up;
    }
    for (int i = 0; i < c->things; i++) {
        box_t *b = &thing[i].b;
        const int stands = b->c.z - b->half.z < 0.01f;
        b->c.z += at[plot[1 + c->gates + i].level];
        if (stands) { b->c.z -= SUNK / 2; b->half.z += SUNK / 2; }
    }
    for (int i = 0; i < c->movers; i++) w->mover[i].b.c.z += at[plot[1 + c->gates + c->things + i].level];
    return 0;
}

static int make(world_t *w, int race, int night) {
    const course_t *c = &COURSES[race];
    memset(w, 0, sizeof *w);
    w->gate = malloc((size_t)c->gates * sizeof *w->gate);
    if (!w->gate) return -1;
    memcpy(w->gate, c->gate, (size_t)c->gates * sizeof *w->gate);
    w->gates = c->gates;
    w->sprint = c->sprint;
    w->name = c->name;
    w->level = c->level;
    w->file = c->file;
    w->night = night;
    w->theme = night ? by_night(&c->theme) : c->theme;
    memcpy(w->medal, c->medal, sizeof w->medal);
    thing_t thing[THINGS];
    if (settle(w, c, race, thing)) { world_free(w); return -1; }
    int bad = 0;
    enum { TREES = 80 };
    tree_t tree[TREES];
    int trees = 0;
    thing_t rock[ROCKS];
    const int rocks = c->cliffs ? cliffs(w, rock) : 0;
    /* the shadows first: they are part of the ground */
    for (int i = 0; i < w->gates; i++) bad |= put_gate(w, i, 1) || put_group(w, 90);
    for (int i = 0; i < c->things; i++) bad |= put_box(w, thing[i].b, 0, SHADOW) || put_solid(w, thing[i].b) || put_group(w, 90);
    for (int i = 0; i < rocks; i++) bad |= put_box(w, rock[i].b, 0, SHADOW) || put_solid(w, rock[i].b) || put_group(w, 45);
    uint32_t seed = 7;
    for (int tries = 0; trees < c->trees && trees < TREES && tries < 2000; tries++) {
        float u[4];
        for (int k = 0; k < 4; k++) { seed = seed * 1664525u + 1013904223u; u[k] = (float)(seed >> 8) / 16777216.0f; }
        const float x = -110 + 170 * u[0], y = -60 + 180 * u[1], z = world_ground(w, x, y);
        v3 n;
        /* also clear of the start and of where a crash puts the quad back */
        if (path_distance(w, x, y) < 9 || hypotf(x, y) < 10 || world_hit(w, v3_of(x, y, z + 1), 4, &n) > 0) continue;
        tree[trees] = (tree_t){ v3_of(x, y, z), 4 + 5 * u[2], 6 * u[3], u[3] < 0.5f ? 0x4b9145 : 0x6fa648 };
        bad |= hit_tree(w, &tree[trees]) | see_tree(w, &tree[trees], 1) | put_group(w, 70);
        trees++;
    }
    w->shadows = w->tris;
    if (night) bad |= see_stars(w) || put_group(w, 1e9f);
    for (int i = 0; i < w->gates; i++) {
        const int first = w->tris;
        bad |= put_gate(w, i, 0) || put_group(w, 1e9f);
        shine(w, first, 1.1f, 1);
    }
    for (int i = 0; i < c->things; i++) bad |= thing_drawn(w, &thing[i]) || put_group(w, 1e9f);
    for (int i = 0; i < rocks; i++) bad |= thing_drawn(w, &rock[i]) || put_group(w, 1e9f);
    for (int i = 0; i < trees; i++) bad |= see_tree(w, &tree[i], 0) || put_group(w, 1e9f);
    if (bad) world_free(w);
    return bad ? -1 : 0;
}

int world_make(world_t *w, int race) { return make(w, race, 0); }
int world_make_night(world_t *w, int race) { return make(w, race, 1); }

v3 world_spawn(const world_t *w, int gate) {
    static const float back[] = { 8, 7, 9, 6, 10, 11, 12, 14 };
    const gate_t *g = &w->gate[gate];
    v3 p = g->c, n;
    for (size_t i = 0; i < sizeof back / sizeof back[0]; i++) {
        p = mad(g->c, m3_yaw(g->yaw).f, -back[i]);
        p.z = world_ground(w, p.x, p.y) + 1;
        if (world_hit(w, p, 1, &n) <= 0 && !world_struck(w, 0, p, 2)) break;
    }
    p.z = world_ground(w, p.x, p.y) + QUAD_R;
    return p;
}

static box_t mover_at(const mover_t *m, float t) {
    box_t b = m->b;
    const float turn = 2 * FS_PI * t / m->period;
    if (m->spin) b.yaw += turn;
    else b.c = mad(b.c, m->swing, sinf(turn));
    return b;
}

int world_movers(const world_t *w, float t, tri_t *out) {
    world_t into = { .theme = w->theme, .night = w->night, .land = w->land, .tri = out, .cap_tri = w->movers * WORLD_MOVER_TRIS };
    for (int i = 0; i < w->movers; i++) {
        const box_t b = mover_at(&w->mover[i], t);
        put_box(&into, b, 0, SHADOW);
        const int first = into.tris;
        put_striped(&into, b, 0xe02818, NO_GATE);
        shine(&into, first, 0.7f, 0);
        const float base = world_ground(w, b.c.x, b.c.y);
        if (w->mover[i].spin) put_box(&into, (box_t){ v3_of(b.c.x, b.c.y, (b.c.z + base) / 2), v3_of(0.25f, 0.25f, (b.c.z - base) / 2), 0 }, 0x55585c, NO_GATE);
    }
    return into.tris;
}

int world_struck(const world_t *w, float t, v3 p, float r) {
    for (int i = 0; i < w->movers; i++) {
        box_t b = mover_at(&w->mover[i], t);
        v3 n;
        if (world_hit(&(world_t){ .box = &b, .boxes = 1 }, p, r, &n) > 0) return 1;
    }
    return 0;
}

const uint32_t WORLD_GHOST[4] = { 0xf0ffff, 0x28c8e8, 0x70f0ff, 0x30b0f0 };

/* It glows: it is mostly seen from behind, in its own shade */
static void glow(world_t *w, float down) {
    for (int i = 0; i < w->tris; i++) {
        tri_t *t = &w->tri[i];
        for (int k = 0; k < 3; k++) t->v[k].z -= down;
        t->light = add(mul(t->light, 0.5f), v3_of(0.5f, 0.5f, 0.5f));
    }
}

int world_quad(world_t *w, const uint32_t color[4]) {
    enum { UP = 1 };                                    /* off the ground, where put_box leaves the underside out */
    memset(w, 0, sizeof *w);
    w->theme = (theme_t)THEME_DAY;
    int bad = put_box(w, (box_t){ v3_of(0, 0, UP), v3_of(0.07f, 0.16f, 0.06f), 0 }, color[0], NO_GATE);
    for (int i = 0; i < 4; i++) {
        const float yaw = FS_PI / 4 + FS_PI / 2 * (float)i;
        const v3 out = m3_yaw(yaw).f;
        bad |= put_box(w, (box_t){ v3_of(out.x * 0.2f, out.y * 0.2f, UP), v3_of(0.035f, 0.2f, 0.025f), yaw }, color[1], NO_GATE);
        bad |= put_box(w, (box_t){ v3_of(out.x * 0.4f, out.y * 0.4f, UP + 0.07f), v3_of(0.17f, 0.17f, 0.015f), yaw },
                       i == 0 || i == 3 ? color[2] : color[3], NO_GATE);
    }
    if (bad) { world_free(w); return -1; }
    glow(w, UP);
    return 0;
}

int world_car(world_t *w) {
    static const struct { box_t b; uint32_t rgb; } part[] = {
        { { { 0, 0, 0.62f }, { 0.88f, 1.9f, 0.27f }, 0 }, 0xe03020 }, { { { 0, -0.25f, 1.08f }, { 0.72f, 0.95f, 0.22f }, 0 }, 0x28323c },
        { { { 0, -0.25f, 1.33f }, { 0.66f, 0.8f, 0.04f }, 0 }, 0xf0f2f4 }, { { { 0, 0.1f, 0.91f }, { 0.16f, 1.78f, 0.03f }, 0 }, 0xf0f2f4 },
        { { { 0, -1.8f, 1.16f }, { 0.85f, 0.14f, 0.04f }, 0 }, 0x20262c }, { { { 0, 1.88f, 0.72f }, { 0.7f, 0.06f, 0.08f }, 0 }, 0xfff4c0 },
        { { { -0.82f, 1.2f, 0.34f }, { 0.14f, 0.36f, 0.32f }, 0 }, 0x16181a }, { { { 0.82f, 1.2f, 0.34f }, { 0.14f, 0.36f, 0.32f }, 0 }, 0x16181a },
        { { { -0.82f, -1.2f, 0.34f }, { 0.14f, 0.36f, 0.32f }, 0 }, 0x16181a }, { { { 0.82f, -1.2f, 0.34f }, { 0.14f, 0.36f, 0.32f }, 0 }, 0x16181a },
    };
    memset(w, 0, sizeof *w);
    w->theme = (theme_t)THEME_DAY;
    int bad = 0;
    for (size_t i = 0; i < sizeof part / sizeof part[0]; i++) bad |= put_box(w, part[i].b, part[i].rgb, NO_GATE);
    if (bad) { world_free(w); return -1; }
    glow(w, 0);
    return 0;
}

int world_balloon(world_t *w) {
    enum { SIDES = 8, RINGS = 5 };
    static const float r[RINGS + 1] = { 0.05f, 0.45f, 0.72f, 0.75f, 0.48f, 0 }, z[RINGS + 1] = { -0.95f, -0.55f, -0.1f, 0.3f, 0.7f, 0.85f };
    memset(w, 0, sizeof *w);
    w->theme = (theme_t)THEME_DAY;
    int bad = 0;
    for (int i = 0; i < SIDES; i++) {
        const float a = 2 * FS_PI * (float)i / SIDES, b = 2 * FS_PI * (float)(i + 1) / SIDES;
        for (int k = 0; k < RINGS; k++) {
            const v3 p = v3_of(r[k] * cosf(a), r[k] * sinf(a), z[k]), q = v3_of(r[k] * cosf(b), r[k] * sinf(b), z[k]);
            const v3 s = v3_of(r[k + 1] * cosf(b), r[k + 1] * sinf(b), z[k + 1]), t = v3_of(r[k + 1] * cosf(a), r[k + 1] * sinf(a), z[k + 1]);
            const uint32_t rgb = i & 1 ? 0xfff0e0 : 0xf03050;
            bad |= put_tri(w, p, q, s, rgb, NO_GATE) || (k < RINGS - 1 && put_tri(w, p, s, t, rgb, NO_GATE));
        }
    }
    if (bad) { world_free(w); return -1; }
    glow(w, 0);
    return 0;
}

static v3 turned(v3 a, const m3 *m) { return add(add(mul(m->r, a.x), mul(m->f, a.y)), mul(m->u, a.z)); }

void world_place(const world_t *quad, v3 p, const m3 *m, tri_t *out) {
    for (int i = 0; i < quad->tris; i++) {
        out[i] = quad->tri[i];
        out[i].n = turned(out[i].n, m);
        for (int k = 0; k < 3; k++) out[i].v[k] = add(p, turned(out[i].v[k], m));
    }
}

int world_shadow(const world_t *quad, const float *land, v3 p, const m3 *m, tri_t *out) {
    int n = 0;
    for (int i = 0; i < quad->tris; i++) {
        const tri_t *t = &quad->tri[i];
        if (dot(turned(t->n, m), SUN) <= 0) continue;
        out[n] = (tri_t){ .n = v3_of(0, 0, 1), .gate = SHADOW };
        for (int k = 0; k < 3; k++) out[n].v[k] = land_shade(land, add(p, turned(t->v[k], m)), SUN);
        n++;
    }
    return n;
}

void world_free(world_t *w) {
    free(w->gate); free(w->mover); free(w->land); free(w->box); free(w->tri); free(w->group);
    memset(w, 0, sizeof *w);
}

int gate_passed(const gate_t *g, v3 a, v3 b) {
    const m3 m = gate_axes(g);
    const v3 da = sub(a, g->c), db = sub(b, g->c);
    const float fa = dot(da, m.f), fb = dot(db, m.f);
    if (fa >= 0 || fb < 0) return 0;
    const v3 at = mad(da, sub(db, da), fa / (fa - fb));
    return fabsf(dot(at, m.r)) < g->w / 2 && fabsf(dot(at, m.u)) < g->h / 2;
}

float world_hit(const world_t *w, v3 p, float r, v3 *n) {
    float deepest = 0;
    for (int i = 0; i < w->boxes; i++) {
        const box_t *b = &w->box[i];
        const v3 d = sub(p, b->c);
        const float reach = b->half.x + b->half.y + r;
        if (fabsf(d.x) > reach || fabsf(d.y) > reach || fabsf(d.z) > b->half.z + r) continue;
        const m3 m = m3_yaw(b->yaw);
        const v3 l = v3_of(dot(d, m.r), dot(d, m.f), d.z);
        const v3 c = v3_of(clampf(l.x, -b->half.x, b->half.x), clampf(l.y, -b->half.y, b->half.y), clampf(l.z, -b->half.z, b->half.z));
        v3 out = sub(l, c);
        float gap = len(out), depth;
        if (gap > 1e-6f) {
            depth = r - gap;
            out = mul(out, 1 / gap);
        } else {                                        /* the centre is inside: out by the nearest face */
            const float fx = b->half.x - fabsf(l.x), fy = b->half.y - fabsf(l.y), fz = b->half.z - fabsf(l.z);
            const float least = fminf(fx, fminf(fy, fz));
            out = least == fx ? v3_of(l.x < 0 ? -1 : 1, 0, 0) : least == fy ? v3_of(0, l.y < 0 ? -1 : 1, 0) : v3_of(0, 0, l.z < 0 ? -1 : 1);
            depth = r + least;
        }
        if (depth <= deepest) continue;
        deepest = depth;
        *n = add(add(mul(m.r, out.x), mul(m.f, out.y)), mul(m.u, out.z));
    }
    return deepest;
}

float world_ray(const world_t *w, v3 p, v3 way, float far) {
    if (!w->land) { if (way.z < 0) far = fminf(far, fmaxf(0, p.z / -way.z)); }
    else {                                              /* no slope is steeper than 1: so far it cannot be yet */
        const float least = 1 / (hypotf(way.x, way.y) + fabsf(way.z));
        for (float t = 0; t < far;) {
            const float up = p.z + t * way.z - world_ground(w, p.x + t * way.x, p.y + t * way.y);
            if (up < 0.01f) { far = t; break; }
            t += fmaxf(0.01f, up * least);
        }
    }
    for (int i = 0; i < w->boxes; i++) {
        const box_t *b = &w->box[i];
        const v3 d = sub(b->c, p);
        const float along = dot(d, way), reach = dot(b->half, b->half);
        if (dot(d, d) - along * along > reach || along < -sqrtf(reach) || along > far + sqrtf(reach)) continue;
        /* in the box's own axes: the stretch that is between each two of its sides */
        const m3 m = m3_yaw(b->yaw);
        const float at[3] = { -dot(d, m.r), -dot(d, m.f), -d.z }, by[3] = { dot(way, m.r), dot(way, m.f), way.z };
        const float half[3] = { b->half.x, b->half.y, b->half.z };
        float in = 0, out = far;
        for (int k = 0; k < 3; k++) {
            if (fabsf(by[k]) < 1e-6f) { if (fabsf(at[k]) > half[k]) out = -1; continue; }
            const float t = -at[k] / by[k], u = half[k] / fabsf(by[k]);
            in = fmaxf(in, t - u);
            out = fminf(out, t + u);
        }
        if (in <= out) far = in;
    }
    return far;
}
