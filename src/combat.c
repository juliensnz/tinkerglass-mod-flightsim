// SPDX-License-Identifier: AGPL-3.0-or-later
#include <stdlib.h>
#include <string.h>

#include "combat.h"
#include "sketch.h"

#define WAY_EVERY 0.04f         /* seconds between two poses of the way */
#define WAY_MAX (150 * 25)
#define SHOT_SPEED 110.0f
#define SHOT_FAR 90.0f          /* metres a bolt flies */
#define SHOT_EVERY 0.12f
#define SIGHT_FAR 75.0f         /* the sight takes a target from this near */
#define SIGHT_COS 0.9945f       /* and within 6 degrees of its middle */
#define SHOOT_FAR 48.0f         /* they shoot from this near */
#define PILOT_R 0.4f
#define SAFE_S 1.5f             /* after a hit */
#define COMBO_S 4.0f
#define COMBO_MAX 5
#define CALM_S 2.5f             /* between two waves */

/* scale: of the ghost's quad, larger than life to be seen; r: hit within it; pace: of the autopilot's flight */
static const struct { int hp, points; float r, scale, pace; } KIND[FOE_KINDS] = {
    [BALLOON] = { 1, 50, 1.0f, 1, 0 }, [SCOUT] = { 1, 100, 1.1f, 2.2f, 0.65f },
    [HUNTER] = { 2, 200, 1.2f, 2.6f, 0.8f }, [CARRIER] = { 14, 1000, 2.4f, 5, 0.5f },
};

static float chance(combat_t *c) {                      /* 0..1 */
    c->seed ^= c->seed << 13; c->seed ^= c->seed >> 17; c->seed ^= c->seed << 5;
    return (float)(c->seed >> 8) / 16777216.0f;
}
static float either(combat_t *c) { return 2 * chance(c) - 1; }

/* ---- the way: where the autopilot flies, nothing is in it ---- */

static int record(combat_t *c, const world_t *w) {
    const tune_t t = SIM_PILOT_TUNE;
    sim_t s = { 0 };
    sim_reset(&s);
    c->way = malloc(WAY_MAX * sizeof *c->way);
    if (!c->way) return -1;
    for (int ms = 0; ms < 200000 && !s.laps && c->ways < WAY_MAX; ms++) {
        const sticks_t in = sim_autopilot(&s, w);
        sim_step(&s, w, &t, &in);
        if (s.running && s.lap >= (float)c->ways * WAY_EVERY) c->way[c->ways++] = (pose_t){ s.p, s.m };
    }
    c->open = w->sprint;
    if (c->ways > 50) return 0;
    combat_free(c);
    return -1;
}

static float way_long(const combat_t *c) { return (float)(c->open ? c->ways - 1 : c->ways) * WAY_EVERY; }

static pose_t way_at(const combat_t *c, float at) {
    const float k = clampf(at / WAY_EVERY, 0, (float)c->ways);
    const int i = (int)k < c->ways ? (int)k : c->ways - 1, j = i + 1 < c->ways ? i + 1 : c->open ? i : 0;
    const pose_t *a = &c->way[i], *b = &c->way[j];
    const float t = k - (float)i;
    pose_t q = { mad(a->p, sub(b->p, a->p), t), { { 0 }, unit(mad(a->m.f, sub(b->m.f, a->m.f), t)), { 0 } } };
    const v3 right = mad(a->m.r, sub(b->m.r, a->m.r), t);
    q.m.r = unit(mad(right, q.m.f, -dot(right, q.m.f)));
    q.m.u = cross(q.m.r, q.m.f);
    return q;
}

/* ---- the waves ---- */

static void put_foe(combat_t *c, const world_t *w, const gunner_t *g, int kind) {
    foe_t *f = c->foe;
    while (f < c->foe + COMBAT_FOES && f->hp) f++;
    if (f == c->foe + COMBAT_FOES) return;
    /* neither in the pilot's face nor out of reach, and apart from the others */
    float best = -1e9f, at = 0;
    for (int tries = 0; tries < 40; tries++) {
        const float a = chance(c) * way_long(c), far = len(sub(way_at(c, a).p, g->p));
        float good = far < 22 ? far - 60 : far > 65 ? 65 - far : 0;
        for (const foe_t *o = c->foe; o < c->foe + COMBAT_FOES; o++)
            if (o->hp) good -= 4 * fmaxf(0, 9 - len(sub(o->p, way_at(c, a).p)));
        if (good > best) { best = good; at = a; }
    }
    const pose_t q = way_at(c, at);
    const float faster = fminf(1.6f, 1 + 0.05f * (float)c->wave);
    *f = (foe_t){ .kind = kind, .hp = KIND[kind].hp, .at = at, .way = KIND[kind].pace * faster * (chance(c) < 0.5f ? -1 : 1),
                  .p = q.p, .m = q.m, .aim = 1.5f + 1.5f * chance(c) };
    if (kind == CARRIER) f->hp += 2 * c->wave;
    if (kind != BALLOON) return;
    f->m = m3_yaw(0);
    v3 n;
    for (float up = 2.5f; up > 0; up -= 0.5f) {
        const v3 p = add(q.p, v3_of(0, 0, up));
        if (world_hit(w, p, 1, &n) <= 0) { f->p = p; break; }
    }
}

static void next_wave(combat_t *c, const world_t *w, const gunner_t *g) {
    const int n = ++c->wave;
    const int balloons = n < 4 ? 4 - n : 0, scouts = n + 1 < 6 ? n + 1 : 6, hunters = n < 3 ? 0 : n - 2 < 6 ? n - 2 : 6;
    c->wave_t = 0;
    for (int i = 0; i < n / 5 && i < 2; i++) put_foe(c, w, g, CARRIER);
    for (int i = 0; i < hunters; i++) put_foe(c, w, g, HUNTER);
    for (int i = 0; i < scouts; i++) put_foe(c, w, g, SCOUT);
    for (int i = 0; i < balloons; i++) put_foe(c, w, g, BALLOON);
}

int combat_left(const combat_t *c) {
    int n = 0;
    for (int i = 0; i < COMBAT_FOES; i++) n += c->foe[i].hp > 0;
    return n;
}

/* ---- hits ---- */

static void burst(combat_t *c, v3 p, int n, float speed, uint32_t rgb) {
    for (int i = 0; i < n; i++) {
        const v3 way = unit(v3_of(either(c), either(c), either(c)));
        c->bit[c->bits++ % COMBAT_BITS] = (bit_t){ p, mul(way, speed * (0.4f + 0.6f * chance(c))), 0.5f + 0.6f * chance(c),
                                                   0.12f + 0.2f * chance(c), i % 3 ? rgb : 0xffe070 };
    }
}

static void foe_down(combat_t *c, foe_t *f) {
    static const uint32_t color[FOE_KINDS] = { 0xff5068, 0xff5a20, 0xc050ff, 0xff8020 };
    f->hp = 0;
    c->combo = c->combo_t > 0 ? c->combo + (c->combo < COMBO_MAX) : 1;
    c->combo_t = COMBO_S;
    c->gain = KIND[f->kind].points;
    c->times = c->combo;
    c->score += c->gain * c->times;
    c->won++;
    burst(c, f->p, f->kind == CARRIER ? 48 : 18, f->kind == CARRIER ? 16 : 10, color[f->kind]);
}

static int hurt(combat_t *c) {
    if (c->safe > 0 || c->state != COMBAT_ON) return 0;
    c->safe = SAFE_S;
    c->combo_t = 0;
    c->hurt++;
    if (--c->shield > 0) return 0;
    c->state = COMBAT_OVER;
    c->over_t = 0;
    for (int i = 0; i < COMBAT_BOLTS; i++) if (c->bolt[i].theirs) c->bolt[i].left = 0;
    return scores_join(&c->best, c->score);
}

/* How near a bolt that goes from a by d (metres) comes to p */
static float passes(v3 a, v3 d, v3 p) {
    const v3 to = sub(p, a);
    const float t = clampf(dot(to, d) / fmaxf(dot(d, d), 1e-9f), 0, 1);
    return len(sub(to, mul(d, t)));
}

/* What stands on the way is looked for once, as it leaves: it flies straight */
static void shoot(combat_t *c, const world_t *w, v3 p, v3 way, float speed, float far, int theirs) {
    bolt_t *b = c->bolt;
    while (b < c->bolt + COMBAT_BOLTS && b->left > 0) b++;
    if (b == c->bolt + COMBAT_BOLTS) return;
    *b = (bolt_t){ p, mul(way, speed), fmaxf(world_ray(w, p, way, far), 0.01f) / speed, 0, theirs };
}

static int sees(const world_t *w, v3 a, v3 b) {
    const v3 d = sub(b, a);
    const float far = len(d);
    return far < 0.1f || world_ray(w, a, mul(d, 1 / far), far) >= far;
}

/* Where to shoot at speed from p to meet something at q that moves by v */
static v3 lead(v3 p, v3 q, v3 v, float speed) {
    v3 at = q;
    for (int i = 0; i < 3; i++) at = mad(q, v, len(sub(at, p)) / speed);
    return unit(sub(at, p));
}

/* ---- a step ---- */

static void fly_foe(combat_t *c, const world_t *w, const gunner_t *g, foe_t *f, float dt) {
    const v3 from = f->p;
    f->age += dt;
    f->flash -= dt;
    if (f->kind == BALLOON) {
        f->v = v3_of(0, 0, 0.35f * cosf(2 * f->age));
        f->p = mad(f->p, f->v, dt);
        return;
    }
    const float all = way_long(c);
    f->at += f->way * (1 + 0.35f * sinf(1.3f * f->age)) * dt;       /* no steady target */
    if (c->open && (f->at < 0 || f->at > all)) f->way = f->at < 0 ? fabsf(f->way) : -fabsf(f->way);
    if (c->open) f->at = clampf(f->at, 0, all);
    else f->at -= all * floorf(f->at / all);
    const pose_t q = way_at(c, f->at);
    f->p = q.p;
    f->m = q.m;
    if (f->way < 0) { f->m.f = mul(f->m.f, -1); f->m.r = mul(f->m.r, -1); }
    f->v = mul(sub(f->p, from), 1 / dt);
    if (len(f->v) > 40) f->v = v3_of(0, 0, 0);          /* from the way's end to its start */

    if (f->kind == SCOUT || c->state != COMBAT_ON || !g->flying || g->crashed || (f->aim -= dt) > 0) return;
    const float far = len(sub(g->p, f->p));
    f->aim = 0.3f;                                      /* looks again then */
    if (far > SHOOT_FAR || far < 3 || !sees(w, f->p, g->p)) return;
    const float speed = fminf(38, 24 + (float)c->wave), miss = f->kind == CARRIER ? 0.05f : 0.035f;
    const int shots = f->kind == CARRIER ? 3 : 1;
    for (int i = 0; i < shots; i++) {
        /* it reckons with most of the pilot's speed: who changes course is missed */
        const v3 way = add(lead(f->p, g->p, mul(g->v, 0.8f), speed), mul(v3_of(either(c), either(c), either(c)), i ? 3 * miss : miss));
        shoot(c, w, mad(f->p, unit(way), 1), unit(way), speed, 70, 1);
    }
    f->aim = fmaxf(1.0f, 2.6f - 0.12f * (float)c->wave) * (0.8f + 0.4f * chance(c));
}

static void guns(combat_t *c, const world_t *w, const gunner_t *g, float dt) {
    c->aimed = -1;
    c->hot = fmaxf(0, c->hot - dt);
    if (g->crashed) return;
    float best = g->wide ? 0.8f : SIGHT_COS;
    for (int i = 0; i < COMBAT_FOES; i++) {
        const foe_t *f = &c->foe[i];
        const v3 d = sub(f->p, g->p);
        const float far = len(d);
        if (!f->hp || far > SIGHT_FAR || far < 0.5f) continue;
        /* near ones fill more of the sight than their middle */
        const float off = dot(d, g->cam.f) / far + (far < 12 ? (12 - far) * 0.003f : 0);
        if (off > best && sees(w, g->p, f->p)) { best = off; c->aimed = i; }
    }
    if (c->hot > 0 || !(g->trigger || (g->automatic && c->aimed >= 0))) return;
    c->hot = SHOT_EVERY;
    c->left_gun = !c->left_gun;
    const v3 p = mad(mad(mad(g->p, g->cam.f, 0.5f), g->cam.r, c->left_gun ? -0.3f : 0.3f), g->cam.u, -0.18f);
    v3 way = unit(sub(mad(g->p, g->cam.f, 45), p));
    if (c->aimed >= 0) way = lead(p, c->foe[c->aimed].p, c->foe[c->aimed].v, SHOT_SPEED);
    shoot(c, w, p, way, SHOT_SPEED, SHOT_FAR, 0);
}

static int fly_bolts(combat_t *c, const gunner_t *g, float dt) {
    int joined = 0;
    for (bolt_t *b = c->bolt; b < c->bolt + COMBAT_BOLTS; b++) {
        if (b->left <= 0) continue;
        const float t = fminf(dt, b->left);
        const v3 from = b->p;
        b->p = mad(b->p, b->v, t);
        b->gone += len(b->v) * t;
        b->left -= dt;
        if (b->theirs) {
            /* as the pilot sees it, who moves too */
            if (!g->crashed && passes(from, mul(sub(b->v, g->v), t), g->p) < PILOT_R) { b->left = 0; joined |= hurt(c); }
        } else for (int i = 0; i < COMBAT_FOES; i++) {
            foe_t *f = &c->foe[i];
            if (!f->hp || passes(from, mul(sub(b->v, f->v), t), sub(f->p, mul(f->v, t))) > KIND[f->kind].r) continue;
            b->left = 0;
            f->flash = 0.12f;
            if (--f->hp) burst(c, b->p, 4, 6, 0xffc040);
            else foe_down(c, f);
            break;
        }
        if (b->left < 0 && len(sub(b->p, g->p)) < SHOT_FAR - 5) burst(c, b->p, 2, 3, b->theirs ? 0xff50c0 : 0x80ffd0);     /* into a wall */
    }
    return joined;
}

int combat_step(combat_t *c, const world_t *w, const gunner_t *g, float dt) {
    int joined = 0;
    if (dt <= 0) return 0;
    if (c->state == COMBAT_READY) {
        if (!g->flying || g->crashed) return 0;
        c->state = COMBAT_ON;
        c->calm = 1;
    }
    c->wave_t += dt;
    c->safe -= dt;
    if ((c->combo_t -= dt) <= 0) c->combo = 0;
    for (int i = 0; i < COMBAT_FOES; i++) if (c->foe[i].hp) fly_foe(c, w, g, &c->foe[i], dt);
    for (bit_t *b = c->bit; b < c->bit + COMBAT_BITS; b++) {
        if (b->left <= 0) continue;
        b->left -= dt;
        b->v.z -= 9.81f * dt;
        b->p = mad(b->p, b->v, dt);
        if (b->p.z < world_ground(w, b->p.x, b->p.y)) b->left = 0;
    }
    if (c->state == COMBAT_OVER) {
        c->over_t += dt;
        fly_bolts(c, g, dt);
        c->aimed = -1;
        return 0;
    }
    guns(c, w, g, dt);
    joined |= fly_bolts(c, g, dt);
    /* a crash costs as much as a hit; so does flying into one of them, which goes with it */
    if (g->crashed && !c->crashed) { c->safe = 0; joined |= hurt(c); }
    c->crashed = g->crashed;
    for (int i = 0; i < COMBAT_FOES && !g->crashed; i++) {
        foe_t *f = &c->foe[i];
        if (!f->hp || len(sub(f->p, g->p)) > KIND[f->kind].r * 0.6f + QUAD_R) continue;
        if (f->kind == BALLOON) { foe_down(c, f); continue; }        /* those pop */
        if (c->safe > 0) continue;
        if (f->kind != CARRIER) foe_down(c, f);
        joined |= hurt(c);
    }
    if (c->state != COMBAT_ON || combat_left(c)) return joined;
    if (c->calm <= 0) {                                 /* just won */
        c->calm = CALM_S;
        c->bonus = 100 * c->wave + 10 * (int)fmaxf(0, 40 - c->wave_t);
        c->score += c->bonus;
        c->shield += c->shield < COMBAT_SHIELD;
    }
    if ((c->calm -= dt) <= 0) next_wave(c, w, g);
    return joined;
}

void combat_reset(combat_t *c) {
    combat_t new = { .way = c->way, .ways = c->ways, .open = c->open, .seed = c->seed, .shield = COMBAT_SHIELD, .aimed = -1, .best = c->best };
    new.best.place = -1;
    *c = new;
}

int combat_new(combat_t *c, const world_t *w, uint32_t seed) {
    memset(c, 0, sizeof *c);
    c->seed = seed ? seed : 1;
    if (record(c, w)) return -1;
    combat_reset(c);
    return 0;
}

void combat_free(combat_t *c) {
    free(c->way);
    memset(c, 0, sizeof *c);
}

/* ---- their looks ---- */

int combat_models(models_t *m) {
    static const uint32_t color[FOE_KINDS][4] = {       /* body, arms, propellers in front and behind */
        [SCOUT] = { 0xffe0d0, 0xd02818, 0xff5030, 0xc82010 },
        [HUNTER] = { 0xf0d0ff, 0x5a1c90, 0xc060ff, 0x7828c0 },
        [CARRIER] = { 0xffc020, 0x303038, 0xff8818, 0x484850 },
    };
    memset(m, 0, sizeof *m);
    int bad = world_balloon(&m->mesh[BALLOON]);
    for (int k = SCOUT; k < FOE_KINDS && !bad; k++) bad = world_quad(&m->mesh[k], color[k]);
    if (bad) combat_models_free(m);
    return bad ? -1 : 0;
}

void combat_models_free(models_t *m) {
    for (int k = 0; k < FOE_KINDS; k++) world_free(&m->mesh[k]);
}

/* A streak, some pixels wide however far */
static void streak(sketch_t *s, v3 tail, v3 tip, float wide, uint32_t rgb) {
    const v3 side = mul(unit(cross(sub(tip, tail), sub(tip, s->cam))), wide + 0.0022f * len(sub(tail, s->cam)));
    sketch_facet(s, sub(tail, side), add(tail, side), tip, rgb, 1.15f);
    sketch_facet(s, sub(tail, side), add(tail, side), mad(tail, sub(tail, tip), 0.25f), rgb, 1.15f);
}

int combat_tris(const combat_t *c, const models_t *m, const float *land, v3 cam, const m3 *look, tri_t *out) {
    sketch_t s = { out, 0, COMBAT_TRIS, cam, *look };
    int nearest = -1;
    float near = 1e9f;
    for (int i = 0; i < COMBAT_FOES; i++) {
        const foe_t *f = &c->foe[i];
        if (!f->hp) continue;
        const v3 d = sub(f->p, cam);
        const float far = len(d), size = KIND[f->kind].scale * fminf(1, 0.2f + 2 * f->age);
        if (far < near) { near = far; nearest = i; }
        if (dot(d, look->f) < -4) continue;             /* behind */
        const world_t *q = &m->mesh[f->kind];
        if (s.n + 2 * q->tris + 2 > COMBAT_TRIS) break;
        const m3 big = { mul(f->m.r, size), mul(f->m.f, size), mul(f->m.u, size) };
        if (far < 45) s.n += world_shadow(q, land, f->p, &big, out + s.n);
        const int seen = s.n;
        world_place(q, f->p, &big, out + s.n);
        s.n += q->tris;
        if (f->flash > 0) for (int k = seen; k < s.n; k++) { out[k].rgb = 0xffffff; out[k].light = v3_of(1, 1, 1); }
        sketch_mark(&s, f->p, KIND[f->kind].r, i == c->aimed ? 0x60ff70 : f->kind == HUNTER || f->kind == CARRIER ? 0xe070ff : 0xffb020);
    }
    for (const bolt_t *b = c->bolt; b < c->bolt + COMBAT_BOLTS; b++)
        if (b->left > 0) streak(&s, mad(b->p, unit(b->v), -fminf(b->gone + 0.05f, b->theirs ? 1.2f : 2.2f)), b->p, b->theirs ? 0.07f : 0.012f, b->theirs ? 0xff30b0 : 0x70ffc0);
    for (const bit_t *b = c->bit; b < c->bit + COMBAT_BITS; b++) {
        if (b->left <= 0) continue;
        const float a = 9 * b->left, r = (b->size + 0.004f * len(sub(b->p, cam))) * fminf(1, 3 * b->left);
        const v3 x = add(mul(look->r, r * cosf(a)), mul(look->u, r * sinf(a))), y = add(mul(look->r, -r * sinf(a)), mul(look->u, r * cosf(a)));
        sketch_facet(&s, add(b->p, x), add(b->p, y), sub(b->p, x), b->rgb, 1.2f);
    }
    if (nearest >= 0) sketch_arrow(&s, c->foe[nearest].p);
    return s.n;
}
