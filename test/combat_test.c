// SPDX-License-Identifier: AGPL-3.0-or-later
/* The shooter's rules, on every course. */
#include <assert.h>
#include <stdio.h>

#include "../src/combat.c"
#include "../src/scores.c"
#include "../src/sim.c"
#include "../src/sketch.c"
#include "../src/land.c"
#include "../src/world.c"

#define DT (1 / 60.0f)

static gunner_t pilot(v3 p, v3 look) {
    const v3 f = unit(look), r = unit(cross(f, v3_of(0, 0, 1)));
    return (gunner_t){ .p = p, .cam = { r, f, cross(r, f) }, .flying = 1 };
}

/* On, in the wave, with nothing in it but what the test puts there: far up, where nothing stands */
static foe_t *alone(combat_t *c, int kind, v3 p) {
    combat_reset(c);
    memset(c->best.top, 0, sizeof c->best.top);
    c->state = COMBAT_ON;
    c->wave = 1;
    foe_t *f = &c->foe[0];
    *f = (foe_t){ .kind = kind, .hp = KIND[kind].hp, .p = p, .m = m3_yaw(0), .aim = 1e9f };
    return f;
}

static void rays(void) {
    box_t b[] = { { v3_of(0, 20, 5), v3_of(3, 1, 5), 0 }, { v3_of(30, 0, 5), v3_of(1, 4, 5), FS_PI / 4 } };
    const world_t w = { .box = b, .boxes = 2 };
    assert(fabsf(world_ray(&w, v3_of(0, 0, 5), v3_of(0, 1, 0), 90) - 19) < 1e-3f);
    assert(world_ray(&w, v3_of(0, 0, 5), v3_of(0, 1, 0), 10) == 10);                    /* not that far */
    assert(world_ray(&w, v3_of(0, 0, 5), v3_of(0, -1, 0), 90) == 90);                   /* behind */
    assert(world_ray(&w, v3_of(3.1f, 0, 5), v3_of(0, 1, 0), 90) == 90 && world_ray(&w, v3_of(0, 0, 10.1f), v3_of(0, 1, 0), 90) == 90);
    assert(fabsf(world_ray(&w, v3_of(0, 0, 5), v3_of(1, 0, 0), 90) - (30 - sqrtf(2))) < 1e-3f);        /* a turned one */
    assert(fabsf(world_ray(&w, v3_of(0, 0, 5), unit(v3_of(0, -1, -1)), 90) - 5 * sqrtf(2)) < 1e-3f);   /* the ground */
    /* as world_hit sees it, whichever way */
    world_t v;
    v3 n;
    assert(!world_make(&v, 2));
    uint32_t seed = 5;
    for (int i = 0; i < 3000; i++) {
        float u[5];
        for (int k = 0; k < 5; k++) { seed = seed * 1664525u + 1013904223u; u[k] = (float)(seed >> 8) / 16777216.0f; }
        const v3 p = v3_of(-100 + 140 * u[0], 110 * u[1], 1 + 20 * u[2]), way = unit(v3_of(u[3] - 0.5f, u[4] - 0.5f, 0.3f * (u[2] - 0.5f)));
        if (world_hit(&v, p, 0.01f, &n) > 0) continue;
        const float far = world_ray(&v, p, way, 60);
        for (float d = 0; d < far - 0.02f; d += 0.2f) assert(world_hit(&v, mad(p, way, d), 0.001f, &n) <= 0);
        if (far < 60) { const v3 e = mad(p, way, far + 0.01f); assert(e.z < world_ground(&v, e.x, e.y) + 0.02f || world_hit(&v, e, 0.02f, &n) > 0); }
    }
    world_free(&v);
}

static void guns_test(combat_t *c, const world_t *w) {
    gunner_t g = pilot(v3_of(0, 0, 60), v3_of(0, 1, 0));
    foe_t *f = alone(c, BALLOON, v3_of(0, 40, 60));
    for (float t = 0; t < 1; t += DT) combat_step(c, w, &g, DT);
    assert(c->aimed == 0 && f->hp && !c->score);        /* in the sight, but nobody fires */
    g.trigger = 1;
    for (float t = 0; t < 1; t += DT) combat_step(c, w, &g, DT);
    assert(!f->hp && c->score >= 50 && c->won == 1);
    /* by itself, only at what is in the sight */
    g.trigger = 0;
    g.automatic = 1;
    f = alone(c, BALLOON, v3_of(12, 40, 60));
    for (float t = 0; t < 1; t += DT) combat_step(c, w, &g, DT);
    assert(f->hp && c->aimed < 0);
    for (int i = 0; i < COMBAT_BOLTS; i++) assert(c->bolt[i].left <= 0);
    f = alone(c, BALLOON, v3_of(1, 40, 60));
    for (float t = 0; t < 1; t += DT) combat_step(c, w, &g, DT);
    assert(!f->hp);
    /* one that crosses is met: the guns reckon with its speed */
    f = alone(c, SCOUT, v3_of(0, 0, 0));
    f->at = way_long(c) * 0.3f;
    f->way = 1;
    const pose_t q = way_at(c, f->at);
    g.p = add(q.p, v3_of(0, 0, 30));
    for (float t = 0; t < 1.5f && f->hp; t += DT) {
        const v3 d = sub(f->age > 0 ? f->p : q.p, g.p);
        const gunner_t now = pilot(g.p, d);
        g.cam = now.cam;
        combat_step(c, w, &g, DT);
    }
    assert(!f->hp && c->score >= 100);
    /* not through a wall */
    box_t wall = { v3_of(0, 20, 60), v3_of(5, 0.5f, 5), 0 };
    world_t walled = { .box = &wall, .boxes = 1 };
    g = pilot(v3_of(0, 0, 60), v3_of(0, 1, 0));
    g.trigger = 1;
    f = alone(c, BALLOON, v3_of(0, 40, 60));
    for (float t = 0; t < 1; t += DT) combat_step(c, &walled, &g, DT);
    assert(f->hp && c->aimed < 0);
}

static void hurts(combat_t *c, const world_t *w) {
    /* a bolt at the pilot costs one, and then nothing for a moment */
    gunner_t g = pilot(v3_of(0, 0, 60), v3_of(0, 1, 0));
    alone(c, BALLOON, v3_of(0, 200, 60));
    for (int i = 0; i < 2; i++) shoot(c, w, v3_of(0, 20 + (float)i * 3, 60), v3_of(0, -1, 0), 25, 70, 1);
    for (float t = 0; t < 1.2f; t += DT) combat_step(c, w, &g, DT);
    assert(c->shield == COMBAT_SHIELD - 1 && c->hurt == 1);
    /* past one who is out of the way */
    alone(c, BALLOON, v3_of(0, 200, 60));
    shoot(c, w, v3_of(1.5f, 20, 60), v3_of(0, -1, 0), 25, 70, 1);
    for (float t = 0; t < 2; t += DT) combat_step(c, w, &g, DT);
    assert(c->shield == COMBAT_SHIELD);
    /* a hunter hits who stands still in the air, and one hidden behind a wall never */
    for (int hidden = 0; hidden < 2; hidden++) {
        foe_t *f = alone(c, HUNTER, v3_of(0, 0, 0));
        f->at = way_long(c) / 2;
        f->way = 0.01f;
        f->aim = 0;
        const v3 p = way_at(c, f->at).p;
        box_t lid = { add(p, v3_of(0, 0, 8)), v3_of(30, 30, 0.5f), 0 };
        const world_t under = { .box = &lid, .boxes = hidden };
        g.p = add(p, v3_of(2, 0, 20));
        for (float t = 0; t < 10; t += DT) combat_step(c, &under, &g, DT);
        assert(hidden ? c->shield == COMBAT_SHIELD : c->shield < COMBAT_SHIELD - 1);
    }
    /* a crash costs one, however long it lies there; the last one ends the game, and the score joins the best */
    alone(c, BALLOON, v3_of(0, 200, 60));
    c->score = 700;
    int joined = 0;
    for (int i = 0; i < COMBAT_SHIELD; i++) {
        assert(c->state == COMBAT_ON && c->shield == COMBAT_SHIELD - i);
        g.crashed = 1;
        for (float t = 0; t < 1.5f; t += DT) joined += combat_step(c, w, &g, DT);
        g.crashed = 0;
        for (float t = 0; t < 2; t += DT) joined += combat_step(c, w, &g, DT);
    }
    assert(c->state == COMBAT_OVER && joined == 1 && c->best.place == 0 && c->best.top[0] == 700 && c->best.top[1] == 0);
    combat_reset(c);
    assert(c->state == COMBAT_READY && c->shield == COMBAT_SHIELD && !c->score && c->best.top[0] == 700 && c->ways > 50);
}

static void scores(combat_t *c, const world_t *w) {
    /* one after the other counts more, up to five times; later not */
    const gunner_t g = pilot(v3_of(0, 0, 60), v3_of(0, 1, 0));
    alone(c, BALLOON, v3_of(0, 200, 60));
    c->foe[1] = c->foe[0];
    for (int i = 1; i <= 7; i++) { c->foe[1].hp = 1; foe_down(c, &c->foe[1]); assert(c->times == (i < 5 ? i : 5)); }
    assert(c->score == 50 * (1 + 2 + 3 + 4 + 5 + 5 + 5));
    for (float t = 0; t < COMBO_S + 0.1f; t += DT) combat_step(c, w, &g, DT);
    c->foe[1].hp = 1;
    foe_down(c, &c->foe[1]);
    assert(c->times == 1);

    char text[96];
    memcpy(c->best.top, (int[]){ 900, 700, 700, 20, 0 }, sizeof c->best.top);
    c->score = 700;
    assert(scores_join(&c->best, c->score) && c->best.place == 3 && c->best.top[3] == 700 && c->best.top[4] == 20);
    c->score = 20;
    assert(!scores_join(&c->best, c->score) && c->best.place < 0);
    assert(scores_pack(&c->best, text, sizeof text) < (int)sizeof text);
    memset(c->best.top, 0, sizeof c->best.top);
    assert(!scores_unpack(&c->best, text) && c->best.top[0] == 900 && c->best.top[4] == 20);
    static const char *const bad[] = { "", "scores", "scores 1 2 3 4 5", "scores 5 4 3 2", "scores 5 4 3 2 -1", "laps 5 4 3 2 1" };
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) assert(scores_unpack(&c->best, bad[i]) && c->best.top[0] == 900);
}

/* A game by the autopilot, on its lap, that shoots what comes into the sight */
static void game(const world_t *w, const models_t *m) {
    combat_t c;
    v3 n;
    assert(!combat_new(&c, w, 77));
    for (int i = 0; i < c.ways; i++) assert(world_hit(w, c.way[i].p, 0.1f, &n) <= 0);
    if (!c.open) assert(len(sub(c.way[0].p, c.way[c.ways - 1].p)) < 2);
    static tri_t out[COMBAT_TRIS];
    const tune_t t = SIM_PILOT_TUNE;
    sim_t s = { 0 };
    sim_reset(&s);
    int most = 0, wave = 0, tris = 0;
    float at = 0;
    for (; at < 400 && c.state != COMBAT_OVER; at += 0.016f) {
        for (int ms = 0; ms < 16; ms++) { const sticks_t in = sim_autopilot(&s, w); sim_step(&s, w, &t, &in); }
        const gunner_t g = { s.p, s.v, s.m, 0, 1, s.armed && !s.landed, s.crashed, 1 };
        combat_step(&c, w, &g, 0.016f);
        const int left = combat_left(&c), k = combat_tris(&c, m, w->land, s.p, &g.cam, out);
        assert(k >= 0 && k <= COMBAT_TRIS && left <= COMBAT_FOES && c.shield >= 0 && c.shield <= COMBAT_SHIELD);
        for (int i = 0; i < k; i++) for (int j = 0; j < 3; j++) assert(isfinite(out[i].v[j].x + out[i].v[j].y + out[i].v[j].z + out[i].n.x));
        for (int i = 0; i < COMBAT_FOES; i++) if (c.foe[i].hp) assert(world_hit(w, c.foe[i].p, 0.1f, &n) <= 0 && c.foe[i].p.z > world_ground(w, c.foe[i].p.x, c.foe[i].p.y));
        if (c.wave > wave) { wave = c.wave; assert(left > 0); }
        if (left > most) most = left;
        if (k > tris) tris = k;
    }
    printf("%s: the autopilot got to wave %d with %d points in %.0f s; at most %d targets, %d triangles\n", w->name, c.wave, c.score, (double)at, most, tris);
    assert(c.won > 2 && c.score > 0 && most > 3);
    combat_free(&c);
}

int main(void) {
    models_t m;
    world_t w;
    combat_t c;
    assert(!combat_models(&m) && !world_make(&w, 0) && !combat_new(&c, &w, 3));
    rays();
    guns_test(&c, &w);
    hurts(&c, &w);
    scores(&c, &w);
    /* every wave fits, also far on */
    const gunner_t g = pilot(v3_of(0, 0, 2), v3_of(0, 1, 0));
    for (int i = 0; i < 30; i++) {
        combat_reset(&c);
        c.wave = i;
        next_wave(&c, &w, &g);
        const int k = combat_left(&c);
        assert(k >= 4 && k <= COMBAT_FOES);
        int big = 0;
        for (int j = 0; j < COMBAT_FOES; j++) big += c.foe[j].hp && c.foe[j].kind == CARRIER;
        assert(big == (i + 1 < 5 ? 0 : i + 1 < 10 ? 1 : 2));
    }
    combat_free(&c);
    world_free(&w);
    for (int i = 0; i < world_races(); i++) {
        assert(!world_make(&w, i));
        game(&w, &m);
        world_free(&w);
    }
    /* without a lap: gates count for nothing, what moves goes on, and a crash ends before the gate nearest to it */
    assert(!world_make(&w, 0));
    sim_t s = { .free = 1 };
    sim_reset(&s);
    assert(s.free);
    s.p = v3_of(w.gate[3].c.x, w.gate[3].c.y, 30);
    s.armed = s.arm_was = 1;
    const tune_t t = { .rate_max = 5 };
    for (int i = 0; i < 6000; i++) { sim_step(&s, &w, &t, &(sticks_t){ .arm = 1 }); assert(!s.running && !s.next && !s.laps); }
    assert(s.lap > 5.9f && len(sub(s.p, world_spawn(&w, 3))) < 0.1f && !s.crashed && s.armed);
    world_free(&w);
    combat_models_free(&m);
    return 0;
}
