// SPDX-License-Identifier: AGPL-3.0-or-later
/* The landing challenge: every pad of every course can be landed on, and what counts there. */
#include <assert.h>
#include <stdio.h>

#include "../src/landing.c"
#include "../src/scores.c"
#include "../src/sim.c"
#include "../src/sketch.c"
#include "../src/land.c"
#include "../src/world.c"

static const tune_t PILOT = { .angle = 1, .rate_max = FS_RAD(600) };

static int frame(landing_t *l, const world_t *w, sim_t *s, const sticks_t *fixed) {
    for (int ms = 0; ms < 16; ms++) {
        const sticks_t in = fixed ? *fixed : landing_autopilot(l, s);
        landing_tick(l);
        s->deck = l->deck;
        s->decks = l->decks;
        sim_step(s, w, &PILOT, &in);
    }
    return landing_step(l, s, 0.016f);
}

static sim_t start(void) { sim_t s = { .free = 1 }; sim_reset(&s); return s; }

/* Above the first pad, by side metres off its middle, falling at down */
static sim_t over(landing_t *l, float side, float down) {
    landing_reset(l);
    l->state = LANDING_ON;
    sim_t s = start();
    s.armed = s.arm_was = 1;
    s.p = add(l->deck[0].c, v3_of(side, 0, 0.3f));
    s.v = v3_of(0, 0, -down);
    return s;
}

static void rules(landing_t *l, const world_t *w) {
    const sticks_t idle = { .arm = 1 };
    /* in the middle counts more than beside it, soft more than hard; and only once */
    int gain[3];
    for (int k = 0; k < 3; k++) {
        sim_t s = over(l, k == 1 ? 1.2f : 0, k == 2 ? 2.5f : 0);
        for (int i = 0; i < 120; i++) frame(l, w, &s, &idle);
        assert(l->done == 1 && l->n == 1 && l->quads == LANDING_QUADS && s.landed && l->exact == (k != 1));
        gain[k] = l->gain;
        for (int i = 0; i < 200; i++) frame(l, w, &s, &idle);
        assert(l->done == 1 && fabsf(s.p.z - l->deck[1].c.z - QUAD_R) < 0.02f);         /* the old pad still carries it */
    }
    assert(gain[0] > gain[1] + 100 && gain[0] > gain[2] + 20);
    /* too hard is a crash; beside the pad is none, and no landing; from below it is one */
    sim_t s = over(l, 0, 6);
    for (int i = 0; i < 20; i++) frame(l, w, &s, &idle);
    assert(s.crashed && l->quads == LANDING_QUADS - 1 && !l->done);
    s = over(l, 0, 0);
    s.p.z = l->deck[0].c.z - 0.5f;
    s.v.z = 7;
    for (int i = 0; i < 10; i++) frame(l, w, &s, &(sticks_t){ .arm = 1, .throttle = 0.5f });
    assert(s.crashed);
    /* slowly against its rim: it is held off, neither lifted onto it nor broken */
    s = over(l, 0, 0);
    const deck_t rim = l->deck[0];
    s.p = v3_of(rim.c.x + rim.r + 0.3f, rim.c.y, rim.c.z);
    s.v = v3_of(-2, 0, 0);
    for (int i = 0; i < 12; i++) { frame(l, w, &s, &idle); assert(!s.crashed && !s.landed && s.p.z <= rim.c.z && hypotf(s.p.x - rim.c.x, s.p.y - rim.c.y) > rim.r); }
    /* the last quad ends it, and what it won joins the best scores */
    s = over(l, 0, 0);
    memset(l->best.top, 0, sizeof l->best.top);
    l->score = 500;
    int joined = 0;
    for (int k = LANDING_QUADS; k; k--) {
        assert(l->state == LANDING_ON && l->quads == k);
        s.crashed = 1;
        s.crash_t = 0;
        for (int i = 0; i < 150; i++) joined += frame(l, w, &s, &idle);
        assert(!s.crashed);
    }
    assert(l->state == LANDING_OVER && joined == 1 && l->best.top[0] == 500 && l->best.place == 0);
}

int main(void) {
    for (int race = 0; race < world_races(); race++) {
        world_t w;
        landing_t l, again;
        v3 n;
        assert(!world_make(&w, race) && !landing_new(&l, &w) && !landing_new(&again, &w));
        assert(!memcmp(l.pad, again.pad, sizeof l.pad));                        /* the same in every game */
        for (int i = 0; i < LANDING_PADS; i++)
            for (float t = 0; t < 10; t += 0.25f) {
                const deck_t d = deck_at(&l.pad[i], t);
                for (float a = 0; a < 6; a += 0.7f) assert(world_hit(&w, add(d.c, v3_of(d.r * cosf(a), d.r * sinf(a), 0.3f)), 0.3f, &n) <= 0);
                assert(d.c.z > world_ground(&w, d.c.x, d.c.y) + 0.4f);
            }
        rules(&l, &w);
        landing_reset(&l);
        sim_t s = start();
        static tri_t out[LANDING_TRIS];
        float t = 0;
        int joined = 0, most = 0;
        for (; t < 400 && l.state != LANDING_OVER; t += 0.016f) {
            joined += frame(&l, &w, &s, NULL);
            assert(!s.crashed);
            const int k = landing_tris(&l, w.land, s.p, s.p, &s.m, out);
            if (k > most) most = k;
        }
        assert(l.state == LANDING_OVER && l.done == LANDING_PADS && l.quads == LANDING_QUADS && joined && most < LANDING_TRIS);
        printf("%s: the autopilot landed on all ten in %.0f s for %d points, %d triangles\n", w.name, (double)t, l.score, most);
        world_free(&w);
    }
    return 0;
}
