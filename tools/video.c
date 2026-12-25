// SPDX-License-Identifier: AGPL-3.0-or-later
/* The demo video: the app's own code draws it, a pilot faster than the autopilot flies, and the cuts fall on the beat.
 * tools/video.sh builds and runs this, and has ffmpeg pack what comes out. The storyboard is the table SHOT. */
#define main app_main
#include "../src/main.c"
#undef main
#include <assert.h>

#include "sound.h"

#define FPS 60
#define PER_BEAT (FPS * 60 / BPM)       /* frames; a whole number */

/* The shots in order. beats: 4 make a bar. at: seconds into the lap or the game when it begins; "tools/video.sh scan"
 * shows what there is to see when. speed: 1 is as it was flown. tilt: of the camera, degrees. Of the modes only the first
 * shot has the name; a race's says which one. Nothing but numbers and words is to be changed to recut it. "\\n"
 * in the small words begins another line. */
enum { CLEAN = 1, FLASH = 2, TITLE = 4, DARK = 8 };     /* without the readings; begins white; big words in the middle; for them */
static const struct { int beats, race, mode; float at, speed, tilt; int how; const char *big, *small; } SHOT[] = {
    { 8, 5, FREE, 10.2f, 1, 25, CLEAN | TITLE | DARK, "FLIGHT SIM", "An FPV simulator inside your goggles\\nRuns the real Betaflight" },

    { 8, 0, RACE, 3, 1, 30, FLASH, "RACE", "Seven courses:  Meadow" },
    { 8, 1, RACE, 14, 1, 30, 0, "CROSSOVER", "Under the bridge and back over it" },
    { 8, 2, RACE, 28, 1, 30, 0, "DOWNTOWN", "A corner at every crossing" },
    { 8, 3, RACE, 19.5f, 1, 30, 0, "CANYON", "Between cliffs, under arches" },
    { 8, 4, RACE, 28.8f, 1, 30, 0, "SLALOM", "26 gates, left and right" },
    { 8, 5, RACE, 14.2f, 1, 30, 0, "TOWERS", "Round, over and straight down" },
    { 8, 6, RACE, 1.2f, 1, 30, 0, "FOUNDRY", "Sliding walls and turning arms" },

    { 12, 5, SHOOTER, 2.8f, 1, 15, FLASH, "SHOOTER", "Waves of drones, by night" },
    { 8, 0, SHOOTER, 6.9f, 1, 15, 0, NULL, NULL },
    { 12, 4, SHOOTER, 17.4f, 1, 15, 0, NULL, NULL },

    { 12, 3, LANDING, 21.2f, 1, -35, FLASH, "LANDING", "Ten floating pads, three quads" },
    { 8, 5, LANDING, 13.6f, 1, -35, 0, NULL, NULL },

    { 12, 1, CHASE, 7.5f, 1, 15, FLASH, "CAR CHASE", "Stay close, stay behind" },
    { 8, 3, CHASE, 43, 1, 15, 0, NULL, NULL },

    { 12, 0, FREE, 4.6f, 1, 25, FLASH, "FREE FLIGHT", "No clock, no rules" },
    { 8, 5, FREE, 18.8f, 1, 25, 0, NULL, NULL },

    { 8, 3, RACE, 6, 1, 30, CLEAN | TITLE | DARK | FLASH, "BETAFLIGHT", "Its real filters, PIDs and mixer hold your quad" },

    { 1, 3, RACE, 28.6f, 1, 30, CLEAN, NULL, NULL }, { 1, 4, SHOOTER, 4.6f, 1, 15, CLEAN, NULL, NULL },
    { 1, 0, CHASE, 9.4f, 1, 15, CLEAN, NULL, NULL }, { 1, 0, LANDING, 11.6f, 1, -35, CLEAN, NULL, NULL },
    { 1, 6, RACE, 26.9f, 1, 30, CLEAN, NULL, NULL }, { 1, 5, SHOOTER, 4.7f, 1, 15, CLEAN, NULL, NULL },
    { 1, 1, RACE, 23.4f, 1, 30, CLEAN, NULL, NULL }, { 1, 2, RACE, 42.9f, 1, 30, CLEAN, NULL, NULL },

    { 12, 5, FREE, 25.6f, 0.5f, 25, CLEAN | TITLE | DARK | FLASH, "FLIGHT SIM", "Runs the real Betaflight\\ngithub.com/juliensnz/tinkerglass-mod-flightsim" },
};
enum { SHOTS = sizeof SHOT / sizeof *SHOT };
static const int PART[MODES] = { [RACE] = PART_DRIVE, [SHOOTER] = PART_BREAK, [LANDING] = PART_CALM, [CHASE] = PART_CHASE, [FREE] = PART_FULL };

/* Free flight: a trick now and then, by the game's clock; between them the pilot flies the course's way. Few and slow:
 * one is a pleasure to watch, three in a row are not */
enum { ROLL, LOOP };
static const struct { float at; int move; } TRICK[] = { { 6.2f, ROLL }, { 19.6f, LOOP } };

/* ---- the pilot ---- */

#define G 9.81f
#define EVERY 0.5f              /* metres between two points of the line */
#define LINE_MAX 4000
static const tune_t HANDS = { .angle = 0, .rate_max = FS_RAD(900), .expo = 0 };

/* The way the autopilot takes, which is clear of everything, smoother and with the speed each corner allows */
typedef struct { v3 p[LINE_MAX], bend[LINE_MAX]; float v[LINE_MAX]; int n, open; } line_t;
/* Where the line has to go through, and how far off it may be there */
typedef struct { int at; v3 p; float off; } pin_t;

static int next_of(const line_t *l, int i, int by) {
    i += by;
    return l->open ? (i < 0 ? 0 : i >= l->n ? l->n - 1 : i) : ((i % l->n) + l->n) % l->n;
}

static int pin_order(const void *a, const void *b) { return ((const pin_t *)a)->at - ((const pin_t *)b)->at; }

/* A long smooth curve through the pins: smoothed a lot, then brought back to them by a shift that is itself smooth */
static void line_flow(line_t *l, const pin_t *pin, int pins) {
    static v3 old[LINE_MAX], by[LINE_MAX];
    for (int round = 0; round < 60; round++) {
        for (int pass = 0; pass < 60; pass++) {
            memcpy(old, l->p, sizeof old);
            for (int i = 0; i < l->n; i++) l->p[i] = add(mul(old[i], 0.5f), mul(add(old[next_of(l, i, -1)], old[next_of(l, i, 1)]), 0.25f));
        }
        memset(by, 0, sizeof by);
        for (int k = 0; k < pins; k++) {
            const pin_t *a = &pin[k], *b = &pin[(k + 1) % pins];
            const v3 da = sub(a->p, l->p[a->at]), db = sub(b->p, l->p[b->at]);
            const v3 sa = mul(da, fmaxf(0, 1 - a->off / (len(da) + 1e-4f))), sb = mul(db, fmaxf(0, 1 - b->off / (len(db) + 1e-4f)));
            const int far = k + 1 < pins ? b->at - a->at : l->open ? l->n - a->at : b->at + l->n - a->at;
            for (int i = 0; i < far; i++) {
                const float t = (float)i / (float)far, u = t * t * (3 - 2 * t);
                by[(a->at + i) % l->n] = l->open && k + 1 == pins ? sa : add(mul(sa, 1 - u), mul(sb, u));
            }
        }
        for (int i = 0; i < l->n; i++) l->p[i] = add(l->p[i], by[i]);
    }
}

static void line_find(line_t *l, const world_t *w) {
    enum { PINS = 600 };
    static pin_t pin[PINS];
    static v3 clear[LINE_MAX];
    const tune_t t = SIM_PILOT_TUNE;
    sim_t s = { 0 };
    int pins = 0;
    sim_reset(&s);
    l->n = 0;
    l->open = w->sprint;
    for (int ms = 0; ms < 300000 && !s.laps; ms++) {
        const sticks_t in = sim_autopilot(&s, w);
        const int next = s.next;
        sim_step(&s, w, &t, &in);
        if (s.running && l->n < LINE_MAX && (!l->n || len(sub(s.p, l->p[l->n - 1])) >= EVERY)) l->p[l->n++] = s.p;
        if (s.next != next && !s.laps) pin[pins++] = (pin_t){ l->n - 1, w->gate[next].c, 0.22f * fminf(w->gate[next].w, w->gate[next].h) };
    }
    if (l->open) pin[pins++] = (pin_t){ l->n - 1, w->gate[w->gates - 1].c, 0.3f };
    if (l->open) for (int k = 0; k < 30 && l->n < LINE_MAX; k++, l->n++)       /* on through the last gate */
        l->p[l->n] = mad(l->p[l->n - 1], gate_axes(&w->gate[w->gates - 1]).f, EVERY);
    assert(l->n > 50 && l->n < LINE_MAX);
    memcpy(clear, l->p, sizeof clear);
    for (int tries = 0; tries < 12; tries++) {          /* where the curve comes too near to something: as the autopilot flew */
        memcpy(l->p, clear, sizeof clear);
        line_flow(l, pin, pins);
        int more = 0, had = pins;
        v3 n;
        for (int i = 0, last = -9; i < l->n && pins < PINS; i++) {
            if (i - last < 6 || (world_hit(w, l->p[i], 0.6f, &n) <= 0 && l->p[i].z > world_ground(w, l->p[i].x, l->p[i].y) + 0.8f)) continue;
            int there = 0;
            for (int k = 0; k < had; k++) there |= abs(pin[k].at - i) < 3;
            if (there) continue;
            pin[pins++] = (pin_t){ i, clear[i], 0.1f };
            last = i;
            more++;
        }
        if (!more) break;
        qsort(pin, (size_t)pins, sizeof *pin, pin_order);
    }
}

/* Free flight goes over the gates, with room for tricks */
static void line_lift(line_t *l, const world_t *w, float by) {
    static float up[LINE_MAX], old[LINE_MAX];
    v3 n;
    for (int i = 0; i < l->n; i++) for (up[i] = by; up[i] < 30 && world_hit(w, add(l->p[i], v3_of(0, 0, up[i])), 2.5f, &n) > 0;) up[i] += 1;
    for (int pass = 0; pass < 200; pass++) {
        memcpy(old, up, sizeof old);
        for (int i = 0; i < l->n; i++) up[i] = fmaxf(old[i], 0.5f * (old[next_of(l, i, -1)] + old[next_of(l, i, 1)]) - 0.01f);
    }
    for (int i = 0; i < l->n; i++) l->p[i].z += up[i];
}

/* grip: m/s^2 to the side at most */
static void line_speed(line_t *l, float grip, float top) {
    enum { WIDE = 6 };
    for (int i = 0; i < l->n; i++) {
        const v3 a = l->p[next_of(l, i, -WIDE)], b = l->p[i], c = l->p[next_of(l, i, WIDE)];
        const v3 in = unit(sub(b, a)), out = unit(sub(c, b));
        const v3 k = l->bend[i] = mul(sub(out, in), 2 / (len(sub(b, a)) + len(sub(c, b)) + 1e-3f));
        float v2 = fminf(top * top, grip / (hypotf(k.x, k.y) + 1e-4f));
        if (k.z < 0) v2 = fminf(v2, 4.5f / -k.z);          /* over a crest it can only fall */
        l->v[i] = sqrtf(fmaxf(v2, 4));
    }
    for (int k = 2 * l->n; k--;) { const int i = k % l->n, j = next_of(l, i, 1); l->v[i] = fminf(l->v[i], sqrtf(l->v[j] * l->v[j] + 2 * 0.35f * grip * EVERY)); }
    for (int k = 0; k < 2 * l->n; k++) { const int i = k % l->n, j = next_of(l, i, -1); l->v[i] = fminf(l->v[i], sqrtf(l->v[j] * l->v[j] + 2 * 0.35f * grip * EVERY)); }
    static float old[LINE_MAX];
    for (int pass = 0; pass < 60; pass++) {
        memcpy(old, l->v, sizeof old);
        for (int i = 0; i < l->n; i++) l->v[i] = 0.5f * old[i] + 0.25f * (old[next_of(l, i, -1)] + old[next_of(l, i, 1)]);
    }
}

/* The sticks for that push (gravity and air included) with the nose towards look */
static sticks_t hands(const sim_t *s, v3 push, v3 look) {
    m3 to;
    to.u = unit(push);
    to.r = unit(cross(look, to.u));
    to.f = cross(to.u, to.r);
    const v3 e = mul(add(add(cross(s->m.r, to.r), cross(s->m.f, to.f)), cross(s->m.u, to.u)), 0.5f * 10 / HANDS.rate_max);
    const float y = clampf(dot(push, s->m.u) / (6 * G), 0, 1);
    return (sticks_t){ .pitch = clampf(-dot(e, s->m.r), -1, 1), .roll = clampf(dot(e, s->m.f), -1, 1), .yaw = clampf(-dot(e, s->m.u), -0.5f, 0.5f),
                       .throttle = clampf((-0.4f + sqrtf(0.16f + 2.4f * y)) / 1.2f, 0, 1), .arm = 1 };
}

/* a, nose: the push and the way the nose points, which both change gently */
static sticks_t along(const line_t *l, const sim_t *s, int *at, const v3 *look, v3 *push, v3 *nose, float *pace) {
    int best = 0;
    for (int i = 1; i < 40; i++) if (len(sub(l->p[next_of(l, *at, i)], s->p)) < len(sub(l->p[next_of(l, *at, best)], s->p))) best = i;
    *at = next_of(l, *at, best);
    const int i = *at, soon = next_of(l, i, (int)(0.18f * len(s->v) / EVERY) + 1);
    const v3 way = unit(sub(l->p[next_of(l, i, 3)], l->p[next_of(l, i, -3)])), off = sub(l->p[i], s->p);
    if (len(*nose) < 0.5f) { *push = mul(s->m.u, s->thrust); *nose = s->m.f; *pace = len(s->v); }      /* it takes over */
    const float v = fminf(l->v[soon], *pace += 4 * SIM_DT);
    v3 a = mad(mul(sub(mul(way, v), s->v), 3.5f), mad(off, way, -dot(off, way)), 6);
    a.z = 6 * (way.z * v - s->v.z) + 16 * off.z;          /* only the throttle: that does not shake the picture */
    a = mad(a, l->bend[soon], v * v);
    a = mad(a, s->v, 0.15f + 0.03f * len(s->v));
    if (len(a) > 25) a = mul(a, 25 / len(a));
    a.z = fmaxf(a.z + G, 5);          /* never quite on its side */
    v3 ahead = unit(sub(l->p[next_of(l, i, 6 + (int)(0.7f * len(s->v) / EVERY))], s->p));
    if (look) ahead = unit(add(ahead, mul(unit(*look), 0.8f)));
    ahead.z = 0;
    if (len(ahead) < 0.2f) ahead = s->m.f;
    *push = mad(*push, sub(a, *push), SIM_DT / 0.08f);
    *nose = mad(*nose, sub(unit(ahead), *nose), SIM_DT / (look ? 0.5f : 0.2f));
    return hands(s, *push, *nose);
}

/* A trick: up first, then round, faster in the middle of it. 0 when none is on */
static int trick(const sim_t *s, float now, sticks_t *in) {
    for (size_t i = 0; i < sizeof TRICK / sizeof *TRICK; i++) {
        const int loop = TRICK[i].move == LOOP;
        const float t = now - TRICK[i].at, up = loop ? 0.4f : 0.55f, round = loop ? 1.45f : 1.15f;
        if (t < 0 || t >= up + round) continue;
        if (t < up) { v3 f = s->m.f; f.z = 0; *in = hands(s, v3_of(s->v.x * 0.6f, s->v.y * 0.6f, loop ? 24 : 21), f); return 1; }
        const float u = (t - up) / round, rate = 2 * FS_PI / round / HANDS.rate_max * (1 - 0.6f * cosf(2 * FS_PI * u));
        *in = (sticks_t){ .arm = 1, .throttle = loop ? 0.6f : 0.12f };
        if (loop) in->pitch = -rate; else in->roll = rate;
        return 1;
    }
    return 0;
}

/* As landing_autopilot has it: over everything, across and down, but in a hurry */
static sticks_t lander(const landing_t *l, const sim_t *s, v3 *push, v3 *nose) {
    const deck_t *d = &l->deck[0];
    const v3 to = sub(d->c, s->p);
    const float side = hypotf(to.x, to.y), above = -to.z - QUAD_R, high = d->c.z + 31 - s->p.z;
    if (l->state == LANDING_OVER || (above < 0.04f && side < d->r)) return (sticks_t){ .arm = 1 };
    v3 v = d->v;
    if (side > 2.5f && high > 3) v.z = 12;
    else if (side > 1) { const float fast = fminf(16, 1.1f * side); v.x += to.x / side * fast; v.y += to.y / side * fast; v.z = clampf(high, -3, 3); }
    else { v.x += 1.8f * to.x; v.y += 1.8f * to.y; v.z += side < 0.6f ? -clampf(1.3f * above, 0.7f, 13) : 0; }
    v3 a = v3_of(2 * (v.x - s->v.x), 2 * (v.y - s->v.y), 0);
    if (len(a) > 6) a = mul(a, 6 / len(a));
    a.z = G + clampf(4 * (v.z - s->v.z), -5, 10);
    if (len(*nose) < 0.5f) { *push = mul(s->m.u, s->thrust); *nose = s->m.f; }
    *push = mad(*push, sub(a, *push), SIM_DT / 0.15f);
    return hands(s, *push, *nose);
}

/* Behind the car at one distance, over the middle of its road, the nose easing after it */
static sticks_t chaser(const chase_t *c, const sim_t *s, v3 *push, v3 *nose, float *pace) {
    enum { BEHIND = 8, SOFT = 4 };
    v3 to = v3_of(0, 0, 0), way = to;
    float high = 0;
    for (int k = -SOFT; k <= SOFT; k++) {
        const int i = (((int)c->at - BEHIND + k) % c->roads + c->roads) % c->roads, j = (i + 1) % c->roads;
        const float t = c->at - floorf(c->at);
        const v3 at = add(mul(c->road[i], 1 - t), mul(c->road[j], t));
        to = mad(to, at, 1.0f / (2 * SOFT + 1));
        way = add(way, sub(c->road[j], c->road[i]));
        high = fmaxf(high, land_at(c->land, at.x, at.y) + 40);
    }
    v3 off = v3_of(to.x - s->p.x, to.y - s->p.y, 0);
    if (len(off) > 4) off = mul(off, 4 / len(off));
    if (len(*nose) < 0.5f) { *push = mul(s->m.u, s->thrust); *nose = s->m.f; *pace = len(s->v); }
    *pace += (c->speed - *pace) * SIM_DT / 0.7f;        /* it does not brake as hard as the car: the distance gives */
    way = unit(way);
    v3 a = mad(mul(sub(mul(way, *pace), v3_of(s->v.x, s->v.y, 0)), 2.5f), off, 2);
    const float back = dot(a, way);
    if (back < -3.5f) a = mad(a, way, -3.5f - back);
    if (len(a) > 10) a = mul(a, 10 / len(a));
    a = mad(a, s->v, 0.15f + 0.03f * len(s->v));
    a.z = G + clampf(5 * (high - 40 + 2.0f - s->p.z) - 4 * s->v.z, -6, 10);
    v3 look = sub(c->p, s->p);
    look.z = 0;
    *push = mad(*push, sub(a, *push), SIM_DT / 0.1f);
    *nose = mad(*nose, sub(unit(look), *nose), SIM_DT / 0.25f);
    return hands(s, *push, *nose);
}

/* ---- a game under way ---- */

typedef struct {
    game_t g; sim_t s; line_t line; news_t news; reading_t rd; sticks_t in;
    int at, passed, flies, gates, shots, crashes;       /* flies: the pilot has taken over from the autopilot */
    int64_t us, split_at;
    v3 push, nose;
    float clock, tilt, left, pace;                            /* left: of a step of the sim */
} play_t;

static sticks_t pilot(play_t *p, const tune_t **t) {
    static const tune_t EASY = SIM_PILOT_TUNE;
    const game_t *g = &p->g;
    const sim_t *s = &p->s;
    *t = &EASY;
    if (g->mode == LANDING) {
        if (!s->armed) return landing_autopilot(&g->land, s);
        *t = &HANDS;
        return lander(&g->land, s, &p->push, &p->nose);
    }
    if (g->mode == CHASE) {
        if (g->chase.state != CHASE_ON || s->landed || s->crashed || p->clock < 1.5f) { p->nose = v3_of(0, 0, 0); return chase_autopilot(&g->chase, s); }
        *t = &HANDS;
        return chaser(&g->chase, s, &p->push, &p->nose, &p->pace);
    }
    if (s->crashed || s->finished || (s->landed && len(s->v) < 2)) p->flies = 0;
    if (!p->flies && s->running && s->next == 1 && !s->landed && !s->crashed && !s->finished) { p->flies = 1; p->at = 0; }
    if (!p->flies && g->mode == FREE && s->next > 1 && !s->landed && !s->crashed) {     /* it goes on after a crash too */
        p->flies = 1;
        for (int i = 0; i < p->line.n; i++) if (len(sub(p->line.p[i], s->p)) < len(sub(p->line.p[p->at], s->p))) p->at = i;
    }
    if (!p->flies) { p->nose = v3_of(0, 0, 0); return sim_autopilot(s, &g->w); }
    *t = &HANDS;
    sticks_t in;
    if (g->mode == FREE && trick(s, p->clock, &in)) { p->push = v3_of(0, 0, G); p->nose = s->m.f; return in; }
    v3 look;
    const v3 *at = NULL;
    if (g->mode == SHOOTER) {                           /* the nose goes to the target most nearly ahead */
        float best = 0.45f;
        const v3 way = unit(sub(p->line.p[next_of(&p->line, p->at, 12)], s->p));
        for (int i = 0; i < COMBAT_FOES; i++) {
            const v3 to = sub(g->fight.foe[i].p, s->p);
            const float far = len(to), good = dot(unit(to), way) - 0.006f * far;
            if (g->fight.foe[i].hp && far > 3 && far < 60 && good > best) { best = good; look = to; at = &look; }
        }
    }
    return along(&p->line, s, &p->at, at, &p->push, &p->nose, &p->pace);
}

static void step(play_t *p, float dt) {
    game_t *g = &p->g;
    sim_t *s = &p->s;
    p->clock += dt;
    p->us += (int64_t)(dt * 1e6f);
    for (p->left += dt / SIM_DT; p->left >= 1; p->left--) {
        const tune_t *t;
        if (g->mode == LANDING) { landing_tick(&g->land); s->deck = g->land.deck; s->decks = g->land.decks; }
        const int next = s->next, crashed = s->crashed;
        p->in = pilot(p, &t);
        sim_step(s, &g->w, t, &p->in);
        p->gates += s->next != next;
        p->crashes += s->crashed && !crashed;
        if (g->mode == RACE) race_watch(&g->race, s);
    }
    const camera_t c = render_camera(s->p, &s->m, p->tilt, FS_RAD(110));
    if (g->mode == SHOOTER) {
        const int gun = g->fight.left_gun;
        combat_step(&g->fight, &g->w, &(gunner_t){ s->p, s->v, c.m, 0, 1, s->armed && !s->landed, s->crashed, 1 }, dt);
        p->shots += g->fight.left_gun != gun;
    }
    if (g->mode == LANDING) landing_step(&g->land, s, dt);
    if (g->mode == CHASE) chase_step(&g->chase, s, c.m.f, dt);
}

static void readings(screen_t *sc, play_t *p) {
    game_t *g = &p->g;
    const sim_t *s = &p->s;
    read_off(&p->rd, &g->w, s, &p->in, g->chase.far, p->us);
    flight(sc, s, &p->in, &p->rd, FPS, g->mode == SHOOTER && g->fight.aimed >= 0);
    if (g->mode == RACE) {
        laps(sc, s, &g->race, &g->w, &p->rd);
        if (g->race.passed != p->passed) { p->passed = g->race.passed; p->split_at = p->us; }
        if (p->split_at && p->us - p->split_at < 2500000 && s->running) split(sc, &g->race, &g->w);
    } else if (g->mode == SHOOTER) battle(sc, &g->fight, s, &p->news, p->us);
    else if (g->mode == LANDING) pads(sc, &g->land, s, &p->rd.s, &p->news, p->us);
    else if (g->mode == CHASE) pursuit(sc, &g->chase, s, p->rd.far);
}

/* A lap at that pace: its time, or 0 when it ends against something or misses a gate */
static float try_lap(play_t *p, float grip, float top) {
    line_speed(&p->line, grip, top);
    memset(&p->s, 0, sizeof p->s);
    sim_reset(&p->s);
    p->flies = p->crashes = 0;
    p->nose = v3_of(0, 0, 0);
    float should = 5;
    for (int i = 0; i < p->line.n; i++) should += 1.1f * EVERY / p->line.v[i];
    while (!p->s.laps && !p->crashes && p->s.lap < should) step(p, 1.0f / FPS);
    return p->crashes || !p->s.laps ? 0 : p->s.last;
}

/* Opens it and flies until its shot begins */
static void begin(play_t *p, render_t *r, int race, int mode, float tilt, float at) {
    memset(p, 0, sizeof *p);
    p->us = 1000000;
    p->tilt = FS_RAD(tilt);
    assert(!game_open(&p->g, r, race, mode));
    if (mode == RACE || mode == SHOOTER || mode == FREE) line_find(&p->line, &p->g.w);
    if (mode == FREE) line_lift(&p->line, &p->g.w, 5);
    if (mode == RACE) {                                 /* the best lap first, its ghost flies ahead; then one a little slower */
        float best = 0, then = 0, grip = 11, top = 15;
        race_t *ghost = &p->g.race;
        for (; grip > 5 && !then; top > 11.5f ? (top -= 0.5f) : (top = 15, grip -= 0.5f)) {     /* obstacles move: a little slower may do */
            race_t kept = *ghost, empty = { 0 };        /* a trial leaves no trace */
            assert(!race_new(&empty, &p->g.w));
            *ghost = empty;
            const float lap = try_lap(p, grip, top);
            if (!best && lap) { best = lap; race_free(&kept); continue; }
            then = lap;
            race_free(ghost);
            *ghost = kept;
        }
        fprintf(stderr, "%s: best %.1f s, this one %.1f s\n", p->g.w.name, (double)best, (double)then);
        if (!then) fprintf(stderr, "warning: the pilot cannot fly %s cleanly\n", p->g.w.name);
    } else line_speed(&p->line, mode == SHOOTER ? 6 : 8, mode == SHOOTER ? 9 : 13);
    if (mode == SHOOTER) { p->g.fight.seed = 99 + (uint32_t)race; p->g.fight.wave = 5; }        /* later waves show more */
    const sim_t zero = { .free = mode == LANDING || mode == CHASE };
    p->s = zero;
    sim_reset(&p->s);
    p->flies = p->crashes = p->at = 0;
    p->nose = v3_of(0, 0, 0);
    p->clock = p->left = 0;
    while ((mode == RACE ? p->s.lap : p->clock) < at) step(p, 1.0f / FPS);
    p->passed = p->g.race.passed;
    p->news = (news_t){ p->g.fight.hurt, mode == LANDING ? p->g.land.done : p->g.fight.won, 0, 0 };
    p->crashes = 0;
}

/* How restless a shot is: how fast the camera turns and how much that changes, on average, and how far it leans */
typedef struct { v3 turn; m3 was; float turns, jerks, leans; int n; } calm_t;
static void calm_add(calm_t *c, const m3 *m) {
    if (c->n) {
        const v3 w = mul(add(add(cross(c->was.r, m->r), cross(c->was.f, m->f)), cross(c->was.u, m->u)), 0.5f * FPS * 180 / FS_PI);
        const v3 d = mul(sub(w, c->turn), FPS);
        c->turns += dot(w, w);
        if (c->n > 1) c->jerks += dot(d, d);
        c->turn = w;
    }
    c->leans = fmaxf(c->leans, acosf(clampf(m->u.z, -1, 1)) * 180 / FS_PI);
    c->was = *m;
    c->n++;
}

/* ---- the picture ---- */

typedef struct { render_t *r; screen_t sc; looks_t looks; tri_t *more; } studio_t;
static uint8_t frame[TG_UI_W * TG_UI_H * 3 / 2];

static void draw(studio_t *st, play_t *p, int clean) {
    game_t *g = &p->g;
    const sim_t *s = &p->s;
    const world_t *w = &g->w;
    const camera_t c = render_camera(s->p, &s->m, p->tilt, FS_RAD(110));
    overlay_begin(&st->sc.over);
    if (!clean) readings(&st->sc, p);
    overlay_end(&st->sc.over);
    int n = world_shadow(&st->looks.quad, w->land, s->p, &s->m, st->more);
    v3 at;
    m3 lies;
    n += world_movers(w, s->lap, st->more + n);
    if (g->mode == SHOOTER) n += combat_tris(&g->fight, &st->looks.foes, w->land, c.p, &c.m, st->more + n);
    if (g->mode == LANDING) n += landing_tris(&g->land, w->land, s->p, c.p, &c.m, st->more + n);
    if (g->mode == CHASE) n += chase_tris(&g->chase, &st->looks.car, c.p, &c.m, st->more + n);
    if (g->mode == RACE && s->running && race_ghost(&g->race, s->lap, &at, &lies) && len(sub(at, s->p)) > GHOST_NEAR) {
        world_place(&st->looks.quad, at, &lies, st->more + n);
        n += st->looks.quad.tris;
        n += world_shadow(&st->looks.quad, w->land, at, &lies, st->more + n);
    }
    render_frame(st->r, w, &c, g->mode == RACE ? s->next : -1, st->more, n, &(target_t){ frame, frame + TG_UI_W * TG_UI_H, TG_UI_W, &st->sc.over }, 2);
}

/* All of it towards one brightness, without colour: k of 256 */
static void wash(int k, int luma) {
    const int all = TG_UI_W * TG_UI_H;
    for (int i = 0; i < all * 3 / 2; i++) { const int to = i < all ? luma : 128; frame[i] = (uint8_t)(frame[i] + ((to - frame[i]) * k >> 8)); }
}

/* The words are pictures that tools/video.sh had drawn: WORDS_W x WORDS_H, RGBA */
enum { WORDS_W = 1920, WORDS_H = 400 };
static void words(const uint8_t *b, int x0, int y0, float seen) {
    const int all = (int)(seen * 256);
    for (int y = 0; y < WORDS_H; y++)
        for (int x = 0; x < WORDS_W; x++) {
            const uint8_t *c = b + ((size_t)y * WORDS_W + (size_t)x) * 4;
            const int a = c[3] * all >> 8, X = x + x0, Y = y + y0;
            if (!a || X < 0 || X >= TG_UI_W || Y < 0 || Y >= TG_UI_H) continue;
            uint8_t *l = frame + (size_t)Y * TG_UI_W + X;
            *l = (uint8_t)(*l + ((16 + ((47 * c[0] + 157 * c[1] + 16 * c[2] + 128) >> 8)) - *l) * a / 255);
            if ((X | Y) & 1) continue;
            uint8_t *uv = frame + (size_t)TG_UI_W * TG_UI_H + (size_t)(Y / 2) * TG_UI_W + X;
            uv[0] = (uint8_t)(uv[0] + ((128 + ((-26 * c[0] - 87 * c[1] + 112 * c[2] + 128) >> 8)) - uv[0]) * a / 255);
            uv[1] = (uint8_t)(uv[1] + ((128 + ((112 * c[0] - 102 * c[1] - 10 * c[2] + 128) >> 8)) - uv[1]) * a / 255);
        }
}

static void put_words(const uint8_t *b, int how, int f, int frames, int last) {
    const float in = clampf((float)f / 14, 0, 1), ease = 1 - (1 - in) * (1 - in) * (1 - in), out = last ? 1 : clampf((float)(frames - f) / 8, 0, 1);
    if (how & TITLE) words(b, 0, 330 + (int)((1 - ease) * 50), ease * out);
    else words(b, (int)((ease - 1) * 500), 560, ease * out);
}

static uint8_t *words_read(const char *dir, int shot) {
    char path[TGC_PATH_MAX];
    snprintf(path, sizeof path, "%s/%02d.rgba", dir, shot);
    uint8_t *b = malloc(WORDS_W * WORDS_H * 4);
    FILE *f = fopen(path, "rb");
    assert(b && f && fread(b, 1, WORDS_W * WORDS_H * 4, f) == WORDS_W * WORDS_H * 4);
    fclose(f);
    return b;
}

/* ---- */

static void put_frame(void) { assert(fwrite(frame, 1, sizeof frame, stdout) == sizeof frame); }

/* One frame every so many seconds of a game's first ones, to choose from */
static void scan(studio_t *st, int race, int mode, float every, float until) {
    static play_t p;
    begin(&p, st->r, race, mode, mode == RACE ? 30 : mode == LANDING ? -35 : mode == FREE ? 25 : 15, 0);
    for (float at = every; at <= until && !(p.s.laps && mode == RACE); at += every) {
        while ((mode == RACE ? p.s.lap : p.clock) < at && !(p.s.laps && mode == RACE)) step(&p, 1.0f / FPS);
        draw(st, &p, 0);
        put_frame();
    }
    if (p.crashes) fprintf(stderr, "%s, %s: crashed %d times\n", p.g.w.name, MODE[mode], p.crashes);
    game_free(&p.g);
}

/* video words: the words of each shot, for tools/video.sh. video scan <race> <mode> <every> <until>: frames to choose
 * from. video <folder with the words> <sound file> [first shot] [last shot]: the video. Frames go to stdout as NV12 */
int main(int argc, char **argv) {
    if (argc == 2 && !strcmp(argv[1], "words")) {
        for (int i = 0; i < SHOTS; i++) if (SHOT[i].big) printf("%02d|%d|%s|%s\n", i, !!(SHOT[i].how & TITLE), SHOT[i].big, SHOT[i].small);
        return 0;
    }
    static studio_t st;
    static play_t p;
    st.sc.ui = tg_ui_open_canvas("video");
    assert(argc > 2 && st.sc.ui && !overlay_new(&st.sc.over, tg_ui_pixels(st.sc.ui)));
    st.r = render_new(8);
    assert(st.r && !world_quad(&st.looks.quad, WORLD_GHOST) && !world_car(&st.looks.car) && !combat_models(&st.looks.foes));
    st.more = malloc((3 * (size_t)st.looks.quad.tris + 16 * WORLD_MOVER_TRIS + COMBAT_TRIS + LANDING_TRIS + CHASE_TRIS) * sizeof *st.more);
    assert(st.more);
    if (!strcmp(argv[1], "scan")) { assert(argc == 6); scan(&st, atoi(argv[2]), atoi(argv[3]), (float)atof(argv[4]), (float)atof(argv[5])); return 0; }

    const int from = argc > 3 ? atoi(argv[3]) : 0, to = argc > 4 ? atoi(argv[4]) : argc > 3 ? from : SHOTS - 1;
    assert(from >= 0 && to < SHOTS && from <= to);
    const int dry = !strcmp(argv[2], "dry");            /* only the flight, to see how it goes */
    int beats = 0, bars = 0, f = 0;
    static int part[1000];
    for (int i = from; i <= to; i++) {
        const int p = !i ? PART_INTRO : i == SHOTS - 1 ? PART_END : SHOT[i].how & CLEAN ? PART_FULL : PART[SHOT[i].mode];
        for (int b = 0; b < SHOT[i].beats; b++, beats++) if (beats % 4 == 0) { assert(bars < 1000); part[bars++] = p; }
    }
    const int frames = beats * PER_BEAT;
    mix_t m = { .n = beats * BEAT, .seed = 7 };
    m.l = calloc((size_t)m.n, sizeof(float)); m.r = calloc((size_t)m.n, sizeof(float)); m.duck = malloc((size_t)m.n * sizeof(float));
    float *thrust = calloc((size_t)frames, sizeof(float)), *speed = calloc((size_t)frames, sizeof(float));
    assert(m.l && m.r && m.duck && thrust && speed);
    for (int i = 0; i < m.n; i++) m.duck[i] = 1;
    if (!dry) music(&m, part, bars);
    for (int i = from; i <= to; i++) {
        const int n = SHOT[i].beats * PER_BEAT, how = SHOT[i].how, start = f;
        uint8_t *says = SHOT[i].big ? words_read(argv[1], i) : NULL;
        begin(&p, st.r, SHOT[i].race, SHOT[i].mode, SHOT[i].tilt, SHOT[i].at);
        calm_t calm = { 0 };
        for (int k = 0; k < n; k++, f++) {
            const int gates = p.gates, shots = p.shots, won = p.g.fight.won, hurt = p.g.fight.hurt, done = p.g.land.done;
            step(&p, SHOT[i].speed / FPS);
            calm_add(&calm, &p.s.m);
            if (dry) continue;
            draw(&st, &p, how & CLEAN);
            if (how & DARK) wash(90, 16);
            if (how & FLASH && k < 9) wash(200 * (9 - k) / 9, 235);
            if (says) put_words(says, how, k, n > 144 && !(how & TITLE) ? 144 : n, i == SHOTS - 1);
            if (i == SHOTS - 1 && n - k <= 30) wash(256 * (31 - (n - k)) / 30, 16);
            put_frame();
            const int now = (int)((int64_t)f * RATE / FPS);
            if (!(how & CLEAN)) {
                if (p.gates != gates && p.g.mode == RACE) event(&m, now, SOUND_GATE);
                if (p.shots != shots) event(&m, now, SOUND_SHOT);
                if (p.g.fight.won != won) event(&m, now, SOUND_BOOM);
                if (p.g.fight.hurt != hurt) event(&m, now, SOUND_HURT);
                if (p.g.land.done != done) event(&m, now, SOUND_LANDED);
            }
            thrust[f] = clampf(p.s.thrust / (6 * G), 0, 1) * SHOT[i].speed;
            speed[f] = len(p.s.v) * SHOT[i].speed;
        }
        fprintf(stderr, "%5.1f s  shot %2d: %-9s %-11s  turns %3.0f deg/s, changing by %4.0f deg/s^2, leans up to %3.0f deg\n", (double)start / FPS, i, p.g.w.name, MODE[p.g.mode],
                (double)sqrtf(calm.turns / (float)calm.n), (double)sqrtf(calm.jerks / (float)calm.n), (double)calm.leans);
        if (p.crashes) fprintf(stderr, "warning: shot %d has a crash in it\n", i);
        if (state_of(&p.g) == COMBAT_OVER) fprintf(stderr, "warning: shot %d: the game is over\n", i);
        game_free(&p.g);
        free(says);
    }
    if (dry) return 0;
    motors(&m, thrust, speed, frames, FPS);
    assert(!sound_write(&m, argv[2]));
    return 0;
}
