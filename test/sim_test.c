// SPDX-License-Identifier: AGPL-3.0-or-later
/* The flight, the course and the picture. Arguments: only "flight" or "picture", and where that also writes its pictures. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "../src/ground.c"
#include "../src/land.c"
#include "../../../device/lib/ui/nv12.h"
#include "../src/overlay.c"
#include "../src/race.c"
#include "../src/render.c"
#include "../src/sim.c"
#include "../src/world.c"

static const tune_t ACRO = { .rate_max = FS_RAD(700), .expo = 0.4f }, ANGLE = { .angle = 1, .rate_max = FS_RAD(700) };

static void run(sim_t *s, const world_t *w, const tune_t *t, sticks_t in, float seconds) {
    for (int i = 0; i < (int)(seconds / SIM_DT + 0.5f); i++) sim_step(s, w, t, &in);
}

static sim_t up_there(void) {
    sim_t s = { 0 };
    sim_reset(&s);
    s.p = v3_of(0, 0, 60);
    s.armed = s.arm_was = 1;
    return s;
}

static void sticks(const world_t *w) {
    sim_t s = up_there();
    run(&s, w, &ACRO, (sticks_t){ .roll = 0.5f, .throttle = 0.3f, .arm = 1 }, 0.2f);
    assert(s.m.r.z < -0.2f && s.v.x > 0);               /* right stick: right side down, off to the right */
    s = up_there();
    run(&s, w, &ACRO, (sticks_t){ .pitch = 0.5f, .throttle = 0.3f, .arm = 1 }, 0.2f);
    assert(s.m.f.z < -0.2f && s.v.y > 0);               /* forward: nose down, off to the front */
    s = up_there();
    run(&s, w, &ACRO, (sticks_t){ .yaw = 0.5f, .throttle = 0.3f, .arm = 1 }, 0.2f);
    assert(s.m.f.x > 0.2f);                             /* right: nose to the right */
    s = up_there();
    run(&s, w, &ACRO, (sticks_t){ .roll = 1, .throttle = 0.3f, .arm = 1 }, 1);
    assert(fabsf(s.w.y - FS_RAD(700)) < 0.01f);         /* full stick is the max rate */
    const m3 m = s.m;
    assert(fabsf(dot(m.r, m.f)) < 1e-3f && fabsf(dot(m.r, m.u)) < 1e-3f && fabsf(len(m.u) - 1) < 1e-3f);
    s = up_there();
    run(&s, w, &ANGLE, (sticks_t){ .roll = 1, .throttle = 0.4f, .arm = 1 }, 1);
    assert(fabsf(asinf(-s.m.r.z) - LEAN_MAX) < 0.05f);
    run(&s, w, &ANGLE, (sticks_t){ .throttle = 0.4f, .arm = 1 }, 1);
    assert(s.m.u.z > 0.999f);                           /* centred: level again */
}

static void ground(const world_t *w) {
    sim_t s = { 0 };
    sim_reset(&s);
    run(&s, w, &ACRO, (sticks_t){ .throttle = 0.8f, .arm = 1 }, 1);
    assert(!s.armed && s.landed && !s.crashed);         /* not with the throttle up */
    run(&s, w, &ACRO, (sticks_t){ .arm = 1 }, 1);
    assert(s.armed && s.landed && len(s.v) < 0.05f && fabsf(s.p.z - QUAD_R) < 0.02f);
    const float hover = throttle_for(G);
    assert(fabsf(thrust_of(hover) - G) < 0.01f && hover > 0.2f && hover < 0.35f);
    run(&s, w, &ACRO, (sticks_t){ .throttle = 0.5f, .arm = 1 }, 0.5f);
    assert(s.p.z > 0.5f && !s.landed);
    run(&s, w, &ACRO, (sticks_t){ 0 }, 0.01f);
    assert(!s.armed);
    s = up_there();
    run(&s, w, &ACRO, (sticks_t){ .arm = 1 }, 6);
    assert(s.p.z < 1 && s.armed);                       /* fell, crashed, back on the start */
    s = up_there();
    s.p = v3_of(0, 0, 0.4f);                            /* a gentle landing, tilted, is none */
    s.m.f = unit(v3_of(0, 1, -0.4f));
    s.m.u = cross(s.m.r, s.m.f);
    run(&s, w, &ACRO, (sticks_t){ .arm = 1 }, 2);
    assert(!s.crashed && s.landed && s.m.u.z > 0.99f);
}

static void course(const world_t *w) {
    v3 n;
    assert(w->gates <= RACE_GATES && w->movers <= 16 && w->medal[0] < w->medal[1] && w->medal[1] < w->medal[2]);
    assert(!world_hit(w, v3_of(0, 0, 1), 1, &n));
    for (int i = 0; i < w->gates; i++) {
        const gate_t *g = &w->gate[i];
        const m3 m = gate_axes(g);
        const v3 a = mad(g->c, m.f, -1), b = mad(g->c, m.f, 1);
        assert(gate_passed(g, a, b) && !gate_passed(g, b, a));
        assert(!gate_passed(g, mad(a, m.r, g->w / 2 + 0.1f), mad(b, m.r, g->w / 2 + 0.1f)));
        assert(!gate_passed(g, mad(a, m.u, g->h / 2 + 0.1f), mad(b, m.u, g->h / 2 + 0.1f)));
        for (float d = -2; d <= 2; d += 0.25f) assert(!world_hit(w, mad(g->c, m.f, d), 0.4f, &n));
        assert(world_hit(w, mad(g->c, m.r, g->w / 2 + BAR), QUAD_R, &n) > 0);
        const v3 s = world_spawn(w, i);                 /* where a crash puts the quad */
        assert(!world_hit(w, v3_of(s.x, s.y, s.z + 1 - QUAD_R), 0.8f, &n));
        for (float t = 0; t < 60; t += 0.1f) assert(!world_struck(w, t, v3_of(s.x, s.y, s.z + 0.2f), 0.3f));
        const float tx = (g->c.x - TRACK_X) / TRACK_M, ty = (g->c.y - TRACK_Y) / TRACK_M;
        assert(tx > 20 && ty > 20 && tx < TRACK - 20 && ty < TRACK - 20);
    }
    /* each obstacle closes a gate at times, and leaves it open for long enough at others */
    for (int k = 0; k < w->movers; k++) {
        world_t one = *w;
        one.mover = &w->mover[k];
        one.movers = 1;
        int blocks = 0;
        for (int i = 0; i < w->gates && !blocks; i++)
            for (float d = -6; d < 6 && !blocks; d += 0.25f) {
                const v3 p = mad(w->gate[i].c, gate_axes(&w->gate[i]).f, d);
                float open = 0, most = 0;
                int shut = 0;
                for (float t = 0; t < 2 * w->mover[k].period; t += 0.01f) {
                    if (world_struck(&one, t, p, 0.3f)) { shut = 1; open = 0; }
                    else most = fmaxf(most, open += 0.01f);
                }
                if (shut) { blocks = 1; assert(most > 1); }
            }
        assert(blocks);
    }
}

/* The hills: level where something stands, not so steep that one could not land, and firm wherever one comes down */
static void hills(const world_t *w) {
    float lo = 0, hi = 0, steep = 0;
    assert(fabsf(world_ground(w, 0, 0)) < 1e-3f && fabsf(world_ground(w, 0.5f, 1)) < 0.05f);
    for (int j = 0; j < 180; j += 2)
        for (int i = 0; i < 180; i += 2) {
            const float x = (float)i - 115, y = (float)j - 60, z = world_ground(w, x, y);
            lo = fminf(lo, z);
            hi = fmaxf(hi, z);
            steep = fmaxf(steep, hypotf(world_ground(w, x + 0.5f, y) - world_ground(w, x - 0.5f, y), world_ground(w, x, y + 0.5f) - world_ground(w, x, y - 0.5f)));
            /* what it looks like is where it is */
            if ((i + j) % 14) continue;
            const v3 from = v3_of(x + 9, y - 5, z + 40), way = unit(sub(v3_of(x, y, z), from));
            world_t bare = { .land = w->land };
            const v3 hit = mad(from, way, world_ray(&bare, from, way, 100));
            assert(fabsf(hit.z - world_ground(w, hit.x, hit.y)) < 0.03f);
        }
    printf("%s: from %.1f to %.1f m, at most %.0f %% steep; ", w->name, (double)lo, (double)hi, (double)steep * 100);
    assert(hi - lo > 4 && hi - lo < 25 && steep < 0.95f);
    for (int i = 0; i < w->gates; i++) {
        const gate_t *g = &w->gate[i];
        const m3 m = m3_yaw(g->yaw);
        for (float d = -g->w / 2; d <= g->w / 2 && g->floor - world_ground(w, g->c.x, g->c.y) < 1; d += 0.4f) {
            const v3 p = mad(g->c, m.r, d);
            assert(fabsf(world_ground(w, p.x, p.y) - g->floor) < 0.4f);
        }
    }
    /* on a slope: it comes to rest, along it, and takes off again */
    sim_t s = { 0 };
    for (int k = 0; k < 40; k++) {
        const float x = -100 + 4.1f * (float)k, y = 100 - 3.3f * (float)k, z = world_ground(w, x, y);
        v3 n;
        if (world_hit(w, v3_of(x, y, z + 1), 3, &n) > 0 || land_up(w->land, x, y).z < 0.86f) continue;
        sim_reset(&s);
        s.free = 1;
        s.p = v3_of(x, y, z + 0.5f);
        run(&s, w, &ACRO, (sticks_t){ .arm = 1 }, 3);
        assert(!s.crashed && s.landed && len(s.v) == 0 && hypotf(s.p.x - x, s.p.y - y) < 2);
        assert(fabsf(s.p.z - world_ground(w, s.p.x, s.p.y) - QUAD_R) < 0.01f && dot(s.m.u, land_up(w->land, s.p.x, s.p.y)) > 0.99f);
        run(&s, w, &ACRO, (sticks_t){ .arm = 1, .throttle = 0.6f }, 0.6f);
        assert(!s.landed && s.p.z > world_ground(w, s.p.x, s.p.y) + 0.8f);
    }
}

static void crashes(const world_t *w) {
    /* into a gate's post */
    sim_t s = up_there();
    const gate_t *g = &w->gate[0];
    s.p = v3_of(GATE_W / 2 + BAR, g->c.y - 3, g->c.z);
    s.v = v3_of(0, 15, 0);
    run(&s, w, &ACRO, (sticks_t){ .arm = 1, .throttle = 0.28f }, 0.4f);
    assert(s.crashed && s.p.y < g->c.y && !s.next);
}

/* every race can be flown, lap after lap, and its obstacles do hit who does not look */
static void flown(int race) {
    world_t w;
    assert(!world_make(&w, race));
    course(&w);
    hills(&w);
    const tune_t t = SIM_PILOT_TUNE;
    sim_t s = { 0 };
    sim_reset(&s);
    for (int ms = 0; ms < 250000 && s.laps < 3; ms++) {
        const sticks_t in = sim_autopilot(&s, &w);
        sim_step(&s, &w, &t, &in);
        assert(!s.crashed);
    }
    assert(s.laps == 3 && w.medal[0] > s.best * 0.4f && w.medal[0] < s.best * 0.6f && w.medal[2] > s.best * 0.65f && w.medal[2] < s.best * 0.9f);
    printf("%s: %d gates, autopilot %.2f s, %d triangles\n", w.name, w.gates, (double)s.best, w.tris);
    if (w.movers) {
        const mover_t *m = &w.mover[0];
        sim_reset(&s);
        s.running = s.next = 1;
        s.p = m->b.c;
        run(&s, &w, &ACRO, (sticks_t){ .arm = 1 }, 0.002f);
        assert(s.crashed);
        tri_t *out = malloc((size_t)(w.movers * WORLD_MOVER_TRIS) * sizeof *out);
        for (float at = 0; at < 12; at += 0.1f) {
            const int n = world_movers(&w, at, out);
            assert(n > 24 * w.movers && n <= w.movers * WORLD_MOVER_TRIS);
        }
        free(out);
    }
    world_free(&w);
}

static void laps(const world_t *w) {
    sim_t s = { 0 };
    sim_reset(&s);
    const tune_t t = SIM_PILOT_TUNE;
    for (int ms = 0; ms < 120000 && s.laps < 2; ms++) {
        const sticks_t in = sim_autopilot(&s, w);
        sim_step(&s, w, &t, &in);
        assert(!s.crashed);
    }
    assert(s.laps == 2 && s.best > 10 && s.best < 60 && s.best <= s.last);
    printf("autopilot: laps of %.2f s\n", (double)s.best);
    sim_reset(&s);
    assert(s.best > 0 && !s.running && s.next == 0);
}

/* one lap by the autopilot, which starts it when it is not running; slower by hold seconds */
static int lap(sim_t *s, race_t *r, const world_t *w, float hold) {
    const tune_t t = SIM_PILOT_TUNE;
    const int laps = s->laps;
    for (int ms = 0; ms < 120000; ms++) {
        sticks_t in = sim_autopilot(s, w);
        if (s->running && s->next == 3 && hold > 0) { s->lap += hold; hold = 0; }
        sim_step(s, w, &t, &in);
        const int joined = race_watch(r, s);
        if (s->laps != laps) return joined;
        assert(!joined);
    }
    assert(!"no lap");
    return 0;
}

static void race_test(const world_t *w) {
    race_t r, q;
    sim_t s = { 0 };
    v3 p;
    m3 m;
    assert(!race_new(&r, w) && !race_new(&q, w));
    assert(!race_ghost(&r, 0, &p, &m));
    sim_reset(&s);
    assert(lap(&s, &r, w, 5) && r.lap_done && r.record && !r.has_gap && r.passed == w->gates);
    const float slow = r.top[0];
    assert(slow == s.last && r.best.samples > 0);
    for (int i = 2; i < w->gates; i++) assert(r.best.split[i] > r.best.split[i - 1] && r.best.split[i] < slow);
    assert(lap(&s, &r, w, 0) && r.record && r.has_gap && r.gap < -4 && r.top[1] == slow);
    /* the ghost goes through the gates when the lap did */
    const float fast = r.top[0];
    assert(abs(r.best.samples - (int)(fast / EVERY)) <= 2);
    assert(race_ghost(&r, r.best.split[4], &p, &m));
    assert(len(sub(p, w->gate[4].c)) < 1.5f && fabsf(dot(m.r, m.f)) < 1e-3f && fabsf(len(m.u) - 1) < 1e-3f);
    assert(!race_ghost(&r, fast + 1, &p, &m) && !race_ghost(&r, -1, &p, &m));
    /* slower laps join the list and leave the ghost; the list keeps the five fastest */
    const uint32_t ghost = fnv(r.best.at, (size_t)r.best.samples * sizeof(sample_t), FNV);
    assert(lap(&s, &r, w, 3) && !r.record && r.gap > 0 && r.top[1] > fast && r.top[2] == slow);
    assert(lap(&s, &r, w, 7) && lap(&s, &r, w, 8) && r.top[4] > 0 && !lap(&s, &r, w, 20));
    for (int i = 1; i < RACE_TOP; i++) assert(r.top[i] >= r.top[i - 1]);
    assert(r.top[0] == fast && ghost == fnv(r.best.at, (size_t)r.best.samples * sizeof(sample_t), FNV));

    /* there and back through the file; nothing else is taken for one */
    uint8_t *b;
    const size_t n = race_pack(&r, &b);
    assert(n && n <= RACE_FILE_MAX && !race_unpack(&q, b, n));
    assert(!memcmp(q.top, r.top, sizeof r.top) && !memcmp(q.best.split, r.best.split, sizeof r.best.split) && q.best.samples == r.best.samples);
    assert(ghost == fnv(q.best.at, (size_t)q.best.samples * sizeof(sample_t), FNV));
    for (size_t k = 0; k < n; k += k < 300 ? 1 : 97) {
        assert(race_unpack(&q, b, k));
        b[k] ^= 0x10;
        assert(race_unpack(&q, b, n));
        b[k] ^= 0x10;
    }
    q.course++;
    assert(race_unpack(&q, b, n) && q.top[0] == fast);
    free(b);

    /* back to the start in the middle of a lap: it counts for nothing */
    const int passed = r.passed;
    sim_reset(&s);
    assert(!race_watch(&r, &s) && !r.running && r.passed == passed);
    assert(lap(&s, &r, w, 9) == 0 && r.top[0] == fast);
    race_free(&r);
    race_free(&q);
}

/* from end to end: the finish ends it, the quad glides on and is back on the start, armed, for the next run */
static void sprint(void) {
    world_t w;
    race_t r;
    sim_t s = { 0 };
    v3 p;
    m3 m;
    assert(!world_make(&w, 2) && w.sprint && !race_new(&r, &w));
    sim_reset(&s);
    for (int k = 1; k <= 2; k++) {
        assert(lap(&s, &r, &w, k == 1 ? 3 : 0) && s.finished && !s.running && s.laps == k && s.next == 0);
        assert(r.lap_done && r.record && r.passed == k * (w.gates - 1) && r.time == s.last && r.has_gap == (k == 2));
        assert(race_ghost(&r, r.best.split[5], &p, &m) && len(sub(p, w.gate[5].c)) < 1.5f);
        const v3 end = s.p;
        const tune_t t = SIM_PILOT_TUNE;
        for (int i = 0; i < 2900; i++) { const sticks_t in = sim_autopilot(&s, &w); sim_step(&s, &w, &t, &in); assert(!race_watch(&r, &s)); }
        assert(s.finished && !s.crashed && len(sub(s.p, end)) < 12);
        for (int i = 0; i < 200; i++) { const sticks_t in = sim_autopilot(&s, &w); sim_step(&s, &w, &t, &in); assert(!race_watch(&r, &s)); }
        assert(!s.finished && !s.running && s.lap == 0 && s.armed && hypotf(s.p.x, s.p.y) < 1);
    }
    assert(r.top[0] < r.top[1] && r.top[2] == 0);
    for (int i = 2; i < w.gates - 1; i++) assert(r.best.split[i] > r.best.split[i - 1] && r.best.split[i] < r.top[0]);
    /* back to the start right after a finish */
    lap(&s, &r, &w, 0);
    sim_reset(&s);
    assert(!race_watch(&r, &s) && lap(&s, &r, &w, 9) && s.laps == 1);
    race_free(&r);
    world_free(&w);
}

static uint32_t at(const uint32_t *px, int x, int y) { return px[(size_t)y * 1920 + (size_t)x]; }

/* the frame as the display takes it, and back as colours */
static void draw_over(render_t *r, const world_t *w, const camera_t *c, int next, const tri_t *more, int mores, uint32_t *px, int scale, const overlay_t *over) {
    enum { STRIDE = 2048 };
    static uint8_t frame[STRIDE * 1080 * 3 / 2 + 1];
    memset(frame, 0, sizeof frame);
    render_frame(r, w, c, next, more, mores, &(target_t){ frame, frame + STRIDE * 1080, STRIDE, over }, scale);
    assert(!frame[1920] && !frame[STRIDE * 1080 - 1] && !frame[sizeof frame - 1]);     /* only its own columns */
    for (int y = 0; y < 1080; y++)
        for (int x = 0; x < 1920; x++) {
            assert(frame[y * STRIDE + x] >= 16 && frame[STRIDE * 1080 + y / 2 * STRIDE + x] >= 16);        /* and all of them */
            px[y * 1920 + x] = nv12_pixel(frame, frame + STRIDE * 1080, STRIDE, x, y);
        }
}
#define draw(r, w, c, next, more, mores, px, scale) draw_over(r, w, c, next, more, mores, px, scale, NULL)

static void overlays(render_t *r, const world_t *w, const camera_t *c, uint32_t *px, const char *dir);

static void write_ppm(const char *dir, const char *name, int i, const uint32_t *px) {
    char p[512];
    snprintf(p, sizeof p, "%s/%s-%d.ppm", dir, name, i);
    FILE *f = fopen(p, "wb");
    assert(f);
    fprintf(f, "P6\n1920 1080\n255\n");
    for (int k = 0; k < 1920 * 1080; k++) {
        const uint8_t q[3] = { (uint8_t)(px[k] >> 16), (uint8_t)(px[k] >> 8), (uint8_t)px[k] };
        fwrite(q, 1, 3, f);
    }
    fclose(f);
}

static void picture(const world_t *w, const char *dir) {
    uint32_t *px = calloc(1920 * 1080, 4), *one = calloc(1920 * 1080, 4);
    render_t *r = render_new(4), *alone = render_new(1);
    assert(px && one && r && alone);
    assert(!render_world(r, w) && !render_world(alone, w));
    const m3 level = m3_yaw(0);
    camera_t c = render_camera(v3_of(0, 0, 1.9f), &level, 0, FS_RAD(110));
    draw(r, w, &c, 0, NULL, 0, px, 2);
    assert((at(px, 960, 100) & 255) > (at(px, 960, 100) >> 16 & 255));              /* blue sky above */
    assert((at(px, 500, 1000) >> 8 & 255) > (at(px, 500, 1000) & 255));             /* green below */
    int lit = 0;
    for (int i = 0; i < 1920 * 1080; i++) lit += (px[i] >> 16 & 255) > 150 && (px[i] & 255) < 60;
    assert(lit > 500);                                                             /* the next gate's orange */
    for (int i = 0; i < 1920 * 1080; i++) assert(px[i] >> 24 == 255);
    draw(alone, w, &c, 0, NULL, 0, one, 2);
    assert(!memcmp(px, one, 1920 * 1080 * 4));                                      /* however many draw it */

    overlays(r, w, &c, one, dir);

    /* the other races, as their pilot sees them */
    for (int k = 0; k < 2 * world_races(); k++) {      /* by day, and by night */
        world_t v;
        const int night = k >= world_races();
        assert(!(night ? world_make_night(&v, k - world_races()) : world_make(&v, k)) && v.night == night);
        assert(!render_world(r, &v));
        /* the ground close by, all over: room for the grain in every channel, or a pixel turns into another colour */
        for (int y = -60; y < 120; y += 4) {
            uint32_t row[1];
            for (int x = 0; x < 180; x += 5) {
                const float iz = 0.5f;
                r->cam.p = v3_of((float)(x - 115), (float)y + 0.5f, 2);
                lawn(r, row, &iz, 0, 1, v3_of(0, 0, -1), v3_of(0, 0, 0));
                for (int c = 0; c < 24; c += 8) assert((row[0] >> c & 255) >= 26 && (row[0] >> c & 255) <= 229);
            }
        }
        tri_t *mv = malloc((size_t)(v.movers * WORLD_MOVER_TRIS + 1) * sizeof *mv);
        sim_t f = { 0 };
        sim_reset(&f);
        const tune_t pt = SIM_PILOT_TUNE;
        for (int i = 0, seen = 0; f.laps < 1; i++) {
            const sticks_t in = sim_autopilot(&f, &v);
            sim_step(&f, &v, &pt, &in);
            if (i % (night ? 4000 : 1000)) continue;
            const camera_t fc = render_camera(f.p, &f.m, FS_RAD(15), FS_RAD(110));
            draw(r, &v, &fc, f.next, mv, world_movers(&v, f.lap, mv), px, 2);
            if (night) {                                /* dark, but not black: what stands there can be seen */
                double all = 0;
                for (int j = 0; j < 1920 * 1080; j++) all += px[j] >> 8 & 255;
                assert(all / (1920 * 1080) > 12 && all / (1920 * 1080) < 90);
            }
            if (dir && f.running && ++seen % 2 == 0) { char nm[32]; snprintf(nm, sizeof nm, "race%d", k); write_ppm(dir, nm, seen / 2, px); }
        }
        free(mv);
        world_free(&v);
    }
    assert(!render_world(r, w));
    draw(r, w, &c, 0, NULL, 0, px, 2);

    /* the ghost, ahead and leaning */
    world_t quad;
    assert(!world_quad(&quad, WORLD_GHOST));
    tri_t *g = malloc((size_t)quad.tris * sizeof *g);
    m3 lean = level;
    turn(&lean, v3_of(-0.4f, 0.3f, 0), 1);
    world_place(&quad, v3_of(0.4f, 3, 2), &lean, g);
    draw(r, w, &c, 0, g, quad.tris, one, 2);
    int changed = 0;
    for (int i = 0; i < 1920 * 1080; i++) changed += px[i] != one[i];
    assert(changed > 3000 && changed < 100000);
    if (dir) write_ppm(dir, "ghost", 0, one);
    free(g);
    world_free(&quad);

    /* anywhere on the way, and in any attitude, inside things too: nothing out of bounds (run it with TG_ASAN=1) */
    sim_t s = { 0 };
    sim_reset(&s);
    const tune_t t = SIM_PILOT_TUNE;
    double ms = 0;
    int shots = 0, frames = 0;
    for (int i = 0; i < 40000; i++) {
        const sticks_t in = sim_autopilot(&s, w);
        sim_step(&s, w, &t, &in);
        if (i % 100) continue;
        c = render_camera(s.p, &s.m, FS_RAD(15), FS_RAD(110));
        struct timespec a, b;
        static uint8_t frame[1920 * 1620];
        clock_gettime(CLOCK_MONOTONIC, &a);
        render_frame(r, w, &c, s.next, NULL, 0, &(target_t){ frame, frame + 1920 * 1080, 1920, NULL }, 2);
        clock_gettime(CLOCK_MONOTONIC, &b);
        ms += (double)(b.tv_sec - a.tv_sec) * 1e3 + (double)(b.tv_nsec - a.tv_nsec) / 1e6;
        frames++;
        if (!dir || i % 5000 != 1000) continue;
        draw(r, w, &c, s.next, NULL, 0, px, 2);
        write_ppm(dir, "view", shots++, px);
    }
    for (int i = 0; i < 300; i++) {
        m3 m = m3_yaw((float)i);
        turn(&m, v3_of(sinf((float)i), cosf((float)i * 3), 0), 1);
        const gate_t *g = &w->gate[i % w->gates];
        c = render_camera(add(g->c, v3_of(sinf((float)i * 7) * 2, cosf((float)i * 5) * 2, -1)), &m, 0, FS_RAD(140));
        draw(r, w, &c, i % w->gates, NULL, 0, px, 2 + i % 2);
    }
    printf("picture: %.2f ms a frame on this machine, %d triangles\n", ms / frames, w->tris);
    render_free(r);
    render_free(alone);
    free(px);
    free(one);
}

static void fill_box(uint32_t *canvas, int x, int y, int w, int h, uint32_t c) {
    for (int j = y; j < y + h; j++) for (int i = x; i < x + w; i++) canvas[j * 1920 + i] = c;
}
static int close_to(uint32_t a, uint32_t b, int by) {
    for (int s = 0; s < 24; s += 8) if (abs((int)(a >> s & 255) - (int)(b >> s & 255)) > by) return 0;
    return 1;
}

static void overlays(render_t *r, const world_t *w, const camera_t *c, uint32_t *px, const char *dir) {
    overlay_t o;
    uint32_t *canvas = malloc(1920 * 1080 * 4), *bare = malloc(1920 * 1080 * 4);
    assert(canvas && bare && !overlay_new(&o, canvas));
    for (int scale = 2; scale <= 3; scale++) {
        draw(r, w, c, 0, NULL, 0, bare, scale);
        overlay_begin(&o);
        assert(overlay_want(&o, 101, 201, 99, 49, "red") == (scale == 2));      /* made even: 100, 200, 100, 50 */
        if (scale == 2) { fill_box(canvas, 100, 200, 100, 50, 0xffff0000); overlay_drawn(&o); }
        assert(overlay_want(&o, 1000, 900, 200, 100, "glass") == (scale == 2));
        if (scale == 2) { fill_box(canvas, 1000, 900, 200, 100, 0x80000000); overlay_drawn(&o); }
        overlay_end(&o);
        draw_over(r, w, c, 0, NULL, 0, px, scale, &o);
        for (int y = 0; y < 1080; y++)
            for (int x = 0; x < 1920; x++) {
                const uint32_t a = px[y * 1920 + x], b = bare[y * 1920 + x];
                if (x >= 100 && x < 200 && y >= 200 && y < 250) assert(close_to(a, 0xffff0000, 4));
                else if (x >= 1000 && x < 1200 && y >= 900 && y < 1000) assert(close_to(a, b >> 1 & 0x7f7f7f, 6));
                else assert(a == b);
            }
    }
    /* another text in the same place takes it over; what nobody wants goes, from the canvas too */
    overlay_begin(&o);
    assert(!overlay_want(&o, 101, 201, 99, 49, "red") && overlay_want(&o, 90, 210, 60, 20, "blue"));
    overlay_drawn(&o);
    overlay_end(&o);
    int used = 0;
    for (int i = 0; i < OVERLAY_ITEMS; i++) used += o.item[i].says[0] != 0;
    assert(used == 1);
    for (int i = 0; i < 1920 * 1080; i++) assert(!canvas[i]);
    draw_over(r, w, c, 0, NULL, 0, px, 3, &o);
    assert(!memcmp(px, bare, 1920 * 1080 * 4));
    overlay_begin(&o);
    for (int i = 0; i < OVERLAY_ITEMS + 5; i++) if (overlay_want(&o, 0, 40 * i, 20, 20, "x")) overlay_drawn(&o);       /* one too many: left out */
    overlay_want(&o, 1900, 1070, 500, 500, "corner");
    overlay_want(&o, -50, -50, 20, 20, "outside");
    (void)dir;
    overlay_free(&o);
    free(canvas);
    free(bare);
}

int main(int argc, char **argv) {
    world_t w;
    assert(!world_make(&w, 0) && w.gates == 8 && world_races() == 7);
    /* the two halves can run at the same time */
    const int flight = argc < 2 || !strcmp(argv[1], "flight"), seen = argc < 2 || !strcmp(argv[1], "picture");
    if (flight) {
        sticks(&w);
        ground(&w);
        crashes(&w);
        for (int i = 0; i < world_races(); i++) flown(i);
        laps(&w);
        race_test(&w);
        sprint();
    }
    if (seen) picture(&w, argc > 2 ? argv[2] : NULL);
    world_free(&w);
    return 0;
}
