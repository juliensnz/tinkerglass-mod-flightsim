// SPDX-License-Identifier: AGPL-3.0-or-later
/* The chase: on every course there is a road that can be driven, and followed. With an argument: how each road runs */
#include <assert.h>
#include <stdio.h>

#include "../src/chase.c"
#include "../src/scores.c"
#include "../src/sim.c"
#include "../src/sketch.c"
#include "../src/land.c"
#include "../src/world.c"

static const tune_t PILOT = { .angle = 1, .rate_max = FS_RAD(600) };

static void road(const chase_t *c, const world_t *w) {
    v3 n;
    float least = 1e9f;
    for (int i = 0; i < c->roads; i++) {
        const v3 p = c->road[i], q = c->road[(i + 1) % c->roads];
        const float d = len(sub(q, p));
        assert(d > 0.2f && d < 1.5f && c->most[i] >= SLOWEST && c->most[i] <= FASTEST);
        for (float z = 0.4f; z < 1.8f; z += 0.4f) assert(world_hit(w, v3_of(p.x, p.y, world_ground(w, p.x, p.y) + z), 0.95f, &n) <= 0);
        for (float t = 0; t < 12; t += 0.5f) assert(!world_struck(w, t, v3_of(p.x, p.y, world_ground(w, p.x, p.y) + 1), 0.9f));
        least = fminf(least, c->most[i]);
    }
    printf("%s: a road of %d m, its slowest corner at %.1f m/s", w->name, c->roads, (double)least);
    assert(c->roads > 150 && c->roads < CHASE_ROAD);
}

/* From a place that the test chooses, the quad held there */
static int held(chase_t *c, sim_t *s, float away, float seconds) {
    int joined = 0;
    for (float t = 0; t < seconds; t += 0.02f) {
        s->p = add(mad(c->p, c->m.f, -away), v3_of(0, 0, 1.5f));
        s->landed = 0;
        joined += chase_step(c, s, c->m.f, 0.02f);
    }
    return joined;
}

static void rules(chase_t *c) {
    sim_t s = { .armed = 1 };
    float got[3];
    for (int k = 0; k < 3; k++) {
        chase_reset(c);
        assert(!held(c, &s, k == 0 ? 5 : k == 1 ? 11 : 16, 10));
        got[k] = c->points;
        assert(c->link == 1);
    }
    assert(got[0] > 1.5f * got[1] && got[1] > 200 && got[2] == 0);              /* nearer is more, too far is nothing */
    /* lost for long: the end, and the score joins */
    memset(c->best.top, 0, sizeof c->best.top);
    chase_reset(c);
    held(c, &s, 6, 20);
    assert(c->times == 3);
    const int points = (int)c->points;
    assert(held(c, &s, 40, 20) == 1 && c->state == CHASE_OVER && c->times == 1 && c->best.top[0] == points && c->best.place == 0);
    /* into the car is a crash, for which it waits */
    chase_reset(c);
    held(c, &s, 6, 5);
    held(c, &s, 0, 0.03f);
    assert(s.crashed && c->waits && c->hits == 1 && c->link < 0.8f && c->state == CHASE_ON);
    held(c, &s, 25, 3);
    assert(c->speed == 0 && c->hits == 1);
    s.crashed = 0;
    held(c, &s, 6, 3);
    assert(!c->waits && c->speed > 3);
}

int main(int argc, char **argv) {
    world_t car;
    (void)argv;
    assert(!world_car(&car));
    for (int race = 0; race < world_races(); race++) {
        world_t w;
        chase_t c;
        assert(!world_make(&w, race) && !chase_new(&c, &w));
        road(&c, &w);
        if (argc > 2) for (int i = 0; i < c.roads; i += 12) printf(" %.0f,%.0f", (double)c.road[i].x, (double)c.road[i].y);
        rules(&c);
        chase_reset(&c);
        sim_t s = { .free = 1 };
        sim_reset(&s);
        static tri_t out[CHASE_TRIS];
        int near = 0, all = 0, most = 0, crashes = 0;
        for (float t = 0; t < 75 && c.state != CHASE_OVER; t += 0.016f) {
            const int was = s.crashed;
            for (int ms = 0; ms < 16; ms++) { const sticks_t in = chase_autopilot(&c, &s); sim_step(&s, &w, &PILOT, &in); }
            chase_step(&c, &s, s.m.f, 0.016f);
            if (s.crashed && !was) { crashes++; if (argc > 1) printf("\n  crash at %.0f s: %.1f %.1f %.1f, the car %.0f m off", (double)t, (double)s.p.x, (double)s.p.y, (double)s.p.z, (double)c.far); }
            near += c.near;
            all++;
            const int k = chase_tris(&c, &car, s.p, &s.m, out);
            assert(k < CHASE_TRIS);
            if (k > most) most = k;
        }
        printf("; the autopilot: near it %d %% of %.0f s, %.0f points, link %.2f, %d crashes, %d triangles\n", 100 * near / all, (double)all * 0.016, (double)c.points, (double)c.link, crashes, most);
        if (argc < 2) assert(near > all * 30 / 100 && c.points > 2000);
        chase_free(&c);
        world_free(&w);
    }
    world_free(&car);
    return 0;
}
