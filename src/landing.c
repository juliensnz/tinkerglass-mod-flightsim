// SPDX-License-Identifier: AGPL-3.0-or-later
#include <string.h>

#include "landing.h"
#include "sketch.h"

#define OPEN 36.0f              /* metres of free air above a pad: over everything on the courses */
#define STILL_S 0.7f            /* it has to stand this long */
#define PAD_S 45.0f             /* quicker than this gives points */
#define EXACT 0.25f

/* smaller, higher, and then on the move */
static const struct { float r, low, high, sway, lift, period; } LEVEL[LANDING_PADS] = {
    { 1.9f, 0.6f, 1.5f, 0, 0, 0 }, { 1.7f, 2, 4, 0, 0, 0 }, { 1.4f, 4, 8, 0, 0, 0 }, { 1.7f, 2, 5, 2, 0, 9 }, { 1.2f, 8, 14, 0, 0, 0 },
    { 1.6f, 3, 6, 0, 1.2f, 7 }, { 1.4f, 5, 10, 3, 0, 9 }, { 0.9f, 3, 8, 0, 0, 0 }, { 1.3f, 6, 12, 2.5f, 0.8f, 8 }, { 1.0f, 8, 16, 3, 0.8f, 9 },
};

static int clear_of(const world_t *w, v3 p, float r, float low) {
    v3 n;
    for (float a = 0; a < 6; a += 0.7f) if (world_ground(w, p.x + r * cosf(a), p.y + r * sinf(a)) > low - 0.1f) return 0;
    for (float z = fmaxf(low, world_ground(w, p.x, p.y) + 0.3f); z < p.z + OPEN; z += 1.2f) if (world_hit(w, v3_of(p.x, p.y, z), r, &n) > 0) return 0;
    return 1;
}

int landing_new(landing_t *l, const world_t *w) {
    memset(l, 0, sizeof *l);
    v3 lo = v3_of(0, 0, 0), hi = lo, from = lo;
    for (int i = 0; i < w->gates; i++) {
        const v3 c = w->gate[i].c;
        lo = v3_of(fminf(lo.x, c.x), fminf(lo.y, c.y), 0);
        hi = v3_of(fmaxf(hi.x, c.x), fmaxf(hi.y, c.y), 0);
    }
    uint32_t seed = 21;
    for (int n = 0; n < LANDING_PADS; n++) {
        int tries = 0;
        for (; tries < 4000; tries++) {
            float u[4];
            for (int k = 0; k < 4; k++) { seed = seed * 1664525u + 1013904223u; u[k] = (float)(seed >> 8) / 16777216.0f; }
            v3 p = v3_of(lo.x + u[0] * (hi.x - lo.x), lo.y + u[1] * (hi.y - lo.y), LEVEL[n].low + u[2] * (LEVEL[n].high - LEVEL[n].low));
            p.z += world_ground(w, p.x, p.y);
            const float far = hypotf(p.x - from.x, p.y - from.y), turn = 2 * FS_PI * u[3];
            /* some way from the last one, clear of the start, and nothing around or above it */
            if (far < 14 || far > 45 + (float)tries * 0.02f || hypotf(p.x, p.y) < 8) continue;
            if (!clear_of(w, p, LEVEL[n].r + LEVEL[n].sway + 0.8f, p.z - LEVEL[n].lift - 0.6f)) continue;
            l->pad[n] = (pad_t){ p, v3_of(LEVEL[n].sway * cosf(turn), LEVEL[n].sway * sinf(turn), LEVEL[n].lift), LEVEL[n].r, LEVEL[n].period };
            from = p;
            break;
        }
        if (tries == 4000) return -1;
    }
    landing_reset(l);
    return 0;
}

static deck_t deck_at(const pad_t *p, float t) {
    if (p->period <= 0) return (deck_t){ p->base, v3_of(0, 0, 0), p->r };
    const float k = 2 * FS_PI / p->period;
    return (deck_t){ mad(p->base, p->swing, sinf(k * t)), mul(p->swing, k * cosf(k * t)), p->r };
}

static void set_decks(landing_t *l) {
    int k = 0;
    if (l->n < LANDING_PADS) l->deck[k++] = deck_at(&l->pad[l->n], l->clock);
    if (l->n > 0) l->deck[k++] = deck_at(&l->pad[l->n - 1], l->clock);
    l->decks = k;
}

void landing_reset(landing_t *l) {
    landing_t new = { .quads = LANDING_QUADS, .best = l->best };
    memcpy(new.pad, l->pad, sizeof new.pad);
    new.best.place = -1;
    *l = new;
    set_decks(l);
}

void landing_tick(landing_t *l) {
    l->clock += SIM_DT;
    set_decks(l);
}

static int end(landing_t *l) {
    l->state = LANDING_OVER;
    l->over_t = 0;
    return scores_join(&l->best, l->score);
}

int landing_step(landing_t *l, const sim_t *s, float dt) {
    if (l->state == LANDING_READY) {
        if (!s->armed || s->landed || s->crashed) return 0;
        l->state = LANDING_ON;
        l->clock = 0;
        set_decks(l);
    }
    if (l->state == LANDING_OVER) { l->over_t += dt; return 0; }
    const int crashed = s->crashed && !l->crashed;
    l->crashed = s->crashed;
    l->pad_t += dt;
    if (crashed) {
        l->still = 0;
        return --l->quads ? 0 : end(l);
    }
    const deck_t *d = &l->deck[0];
    const v3 off = sub(s->p, d->c), v = sub(s->v, d->v);
    const float side = hypotf(off.x, off.y);
    const int on = !s->crashed && side < d->r + 0.1f && fabsf(off.z - QUAD_R) < 0.06f;
    /* the first touch counts, not the bounces after it; gone for good, the next one does */
    if (!on) { l->still = 0; if (off.z > QUAD_R + 0.6f || side > d->r + 0.5f) l->touched = 0; if (!l->touched) l->fell = fmaxf(0, -v.z); return 0; }
    l->touched = 1;
    l->still = len(v) < 0.5f && s->m.u.z > 0.9f ? l->still + dt : 0;
    if (l->still < STILL_S) return 0;
    l->off = side;
    l->hard = l->fell;
    l->exact = side < EXACT;
    l->gain = 100 + 20 * l->n + (int)(200 * clampf(1 - side / d->r, 0, 1)) + (l->exact ? 100 : 0) +
              (int)(100 * clampf(1 - l->fell / 4.5f, 0, 1)) + (int)(5 * fmaxf(0, PAD_S - l->pad_t));
    l->score += l->gain;
    l->done++;
    l->n++;
    l->pad_t = l->still = 0;
    l->touched = 0;
    set_decks(l);
    if (l->n < LANDING_PADS) return 0;
    l->score += 250 * l->quads;
    return end(l);
}

/* Up over everything, across, and down */
sticks_t landing_autopilot(const landing_t *l, const sim_t *s) {
    const deck_t *d = &l->deck[0];
    if (l->state == LANDING_OVER) return (sticks_t){ .arm = 1 };
    const v3 to = sub(d->c, s->p);
    const float side = hypotf(to.x, to.y), above = -to.z - QUAD_R;
    const float cruise = d->c.z + OPEN - 4 - s->p.z;
    v3 v = d->v;
    if (side > 2.5f && cruise > 3) v.z = 9;             /* first up */
    else if (side > 1) { const float fast = fminf(11, 0.9f * side); v.x += to.x / side * fast; v.y += to.y / side * fast; v.z = clampf(cruise, -3, 3); }
    else {
        v.x += 1.5f * to.x;
        v.y += 1.5f * to.y;
        v.z += side < 0.45f ? -clampf(0.7f * above, 0.35f, 7) : 0;
    }
    const int down = above < 0.04f && side < d->r;
    sticks_t c = sim_steer(s, v3_of(2.5f * (v.x - s->v.x), 2.5f * (v.y - s->v.y), 5 * (v.z - s->v.z)), 0);
    if (down) c = (sticks_t){ .arm = 1 };
    return c;
}

/* ---- the pads to see ---- */

static void disc(sketch_t *s, v3 c, float in, float out, uint32_t a, uint32_t b) {
    enum { SIDES = 16 };
    for (int i = 0; i < SIDES; i++) {
        const float t = 2 * FS_PI * (float)i / SIDES, u = 2 * FS_PI * (float)(i + 1) / SIDES;
        const v3 p = v3_of(cosf(t), sinf(t), 0), q = v3_of(cosf(u), sinf(u), 0);
        const uint32_t rgb = i & 2 ? a : b;
        sketch_facet(s, mad(c, p, out), mad(c, q, out), mad(c, q, in), rgb, 1);
        if (in > 0) sketch_facet(s, mad(c, p, out), mad(c, q, in), mad(c, p, in), rgb, 1);
    }
}

static void see_deck(sketch_t *s, const deck_t *d, const float *land, int next) {
    enum { SIDES = 16 };
    const uint32_t mark = next ? 0xff7a08 : 0x8a949c;
    disc(s, d->c, 0, EXACT, 0xff3020, 0xff3020);
    disc(s, d->c, EXACT, d->r * 0.55f, 0xf4f6f8, 0xf4f6f8);
    disc(s, d->c, d->r * 0.55f, d->r * 0.8f, mark, mark);
    disc(s, d->c, d->r * 0.8f, d->r, 0xf4f6f8, 0x30363c);
    const v3 low = v3_of(0, 0, -DECK_TALL);
    for (int i = 0; i < SIDES; i++) {
        const float t = 2 * FS_PI * (float)i / SIDES, u = 2 * FS_PI * (float)(i + 1) / SIDES;
        const v3 p = mad(d->c, v3_of(cosf(t), sinf(t), 0), d->r), q = mad(d->c, v3_of(cosf(u), sinf(u), 0), d->r);
        const uint32_t rgb = i & 1 ? mark : 0x4a5258;
        sketch_facet(s, p, q, add(q, low), rgb, 0.8f);
        sketch_facet(s, p, add(q, low), add(p, low), rgb, 0.8f);
        sketch_facet(s, add(p, low), add(q, low), add(d->c, low), 0x3c444a, 0.8f);
        /* its shadow: how high it floats */
        if (s->n < s->cap) s->out[s->n++] = (tri_t){ { land_shade(land, d->c, SUN), land_shade(land, p, SUN), land_shade(land, q, SUN) }, v3_of(0, 0, 1), v3_of(0, 0, 0), 0, SHADOW };
    }
}

int landing_tris(const landing_t *l, const float *land, v3 quad, v3 cam, const m3 *look, tri_t *out) {
    sketch_t s = { out, 0, LANDING_TRIS, cam, *look };
    for (int i = 0; i < l->decks; i++) {
        const deck_t *d = &l->deck[i];
        see_deck(&s, d, land, i == 0 && l->n < LANDING_PADS);
        /* where the quad would come down on it */
        const float x = quad.x - d->c.x, y = quad.y - d->c.y, r = 0.2f;
        if (hypotf(x, y) > d->r - r || quad.z < d->c.z + 0.35f) continue;
        const v3 at = v3_of(quad.x, quad.y, d->c.z + 0.012f);
        for (int k = 0; k < 2; k++)
            sketch_facet(&s, add(at, v3_of(-r, -r, 0)), add(at, v3_of(r, k ? r : -r, 0)), add(at, v3_of(k ? -r : r, r, 0)), 0x101418, 1);
    }
    if (l->n < LANDING_PADS && l->state != LANDING_OVER) {
        const v3 to = l->deck[0].c;
        if (len(sub(to, cam)) > 6) sketch_mark(&s, to, 0.8f, 0xffb020);
        if (hypotf(to.x - quad.x, to.y - quad.y) > 3) sketch_arrow(&s, to);
    }
    return s.n;
}
