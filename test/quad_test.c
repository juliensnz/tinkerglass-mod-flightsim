// SPDX-License-Identifier: AGPL-3.0-or-later
/* The quad that Betaflight flies: it hovers, turns as asked, holds an angle, stands still on the ground, and gets
 * round every course. */
#include <stdio.h>
#include <stdlib.h>

#include "../src/land.c"
#include "../src/quad.c"
#include "../src/sim.c"
#include "../src/world.c"

static int failed;
#define CHECK(ok, ...) do { if (!(ok)) { failed++; printf("%s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)
#define GRAD (180 / FS_PI)

static tune_t tune_of(int angle) {
    quad_init(FS_RAD(700), 0.4f, angle);
    return (tune_t){ .angle = angle, .rate_max = FS_RAD(700), .expo = 0.4f, .quad = quad_step, .quad_reset = quad_reset };
}

static void fly(sim_t *s, const world_t *w, const tune_t *t, sticks_t in, float secs) {
    in.arm = 1;
    for (int i = 0; i < (int)(secs * 1000); i++) sim_step(s, w, t, &in);
}

/* Armed on the start, and 60 m up, level and still */
static sim_t up_there(const world_t *w, const tune_t *t) {
    sim_t s = { .free = 1 };
    sim_reset(&s);
    fly(&s, w, t, (sticks_t){ 0 }, 0.3f);
    CHECK(s.armed && s.landed, "not armed on the ground");
    fly(&s, w, t, (sticks_t){ .throttle = 0.4f }, 0.3f);
    s.p = v3_of(0, 0, 60);
    s.v = v3_of(0, 0, 0);
    return s;
}

static void acro(const world_t *w) {
    const tune_t t = tune_of(0);
    sim_t s = up_there(w, &t);
    /* where it neither climbs nor sinks */
    float low = 0.1f, high = 0.5f;
    for (int i = 0; i < 10; i++) {
        const float mid = (low + high) / 2;
        s = up_there(w, &t);
        fly(&s, w, &t, (sticks_t){ .throttle = mid }, 2);
        if (s.v.z > 0) high = mid; else low = mid;
    }
    CHECK(low > 0.15f && low < 0.32f, "it hovers at %.2f of the throttle", (double)low);
    CHECK(s.m.u.z > 0.999f && len(s.w) * GRAD < 3, "it does not hover quietly: %.4f, %.1f deg/s", (double)s.m.u.z, (double)(len(s.w) * GRAD));

    const struct { const char *name; sticks_t in; v3 axis; } TURN[] = {
        { "right", { .roll = 1 }, { 0, 1, 0 } }, { "left", { .roll = -1 }, { 0, -1, 0 } },
        { "nose down", { .pitch = 1 }, { -1, 0, 0 } }, { "nose up", { .pitch = -1 }, { 1, 0, 0 } },
        { "turn right", { .yaw = 1 }, { 0, 0, -1 } }, { "turn left", { .yaw = -1 }, { 0, 0, 1 } },
    };
    for (unsigned i = 0; i < sizeof TURN / sizeof *TURN; i++) {
        s = up_there(w, &t);
        sticks_t in = TURN[i].in;
        in.throttle = 0.35f;
        float when = 0, most = 0;
        for (int k = 0; k < 400; k++) {
            fly(&s, w, &t, in, 0.001f);
            const float now = dot(s.w, TURN[i].axis) * GRAD;
            if (now > most) most = now;
            if (!when && now > 630) when = (float)k;
        }
        const float is = dot(s.w, TURN[i].axis) * GRAD, else_ = len(sub(s.w, mul(TURN[i].axis, is / GRAD))) * GRAD;
        CHECK(fabsf(is - 700) < 25 && else_ < 25, "%s: %.0f deg/s, and %.0f about the others", TURN[i].name, (double)is, (double)else_);
        CHECK(when > 15 && when < (i < 4 ? 90 : 220) && most < 800, "%s: there after %.0f ms, at most %.0f deg/s", TURN[i].name, (double)when, (double)most);
        fly(&s, w, &t, (sticks_t){ .throttle = 0.35f }, 0.45f);
        CHECK(len(s.w) * GRAD < 15, "%s: still turns at %.0f deg/s when let go", TURN[i].name, (double)(len(s.w) * GRAD));
    }
    /* turning goes on with the throttle closed: airmode */
    s = up_there(w, &t);
    fly(&s, w, &t, (sticks_t){ .roll = 1 }, 0.4f);
    CHECK(s.w.y * GRAD > 600, "with no throttle it rolls at only %.0f deg/s", (double)(s.w.y * GRAD));

    s = up_there(w, &t);
    fly(&s, w, &t, (sticks_t){ .throttle = 1 }, 0.25f);
    CHECK(s.quad.volts < 23.8f && s.quad.volts > 20, "the battery under full load: %.1f V", (double)s.quad.volts);
    CHECK(s.thrust / G > 6 && s.thrust / G < 10, "it pulls %.1f g", (double)(s.thrust / G));
}

static void angle(const world_t *w) {
    const tune_t t = tune_of(1);
    sim_t s = up_there(w, &t);
    fly(&s, w, &t, (sticks_t){ .roll = 0.5f, .throttle = 0.3f }, 1);
    const float lean = acosf(clampf(s.m.u.z, -1, 1)) * GRAD;
    CHECK(s.m.u.x > 0 && lean > 15 && lean < 45, "half the stick leans it %.0f degrees", (double)lean);
    fly(&s, w, &t, (sticks_t){ .throttle = 0.3f }, 1);
    CHECK(s.m.u.z > 0.998f, "let go it does not level: %.3f", (double)s.m.u.z);
    /* turned round the world it still knows where up is */
    fly(&s, w, &t, (sticks_t){ .yaw = 0.7f, .throttle = 0.3f }, 1.1f);
    fly(&s, w, &t, (sticks_t){ .pitch = 0.5f, .throttle = 0.3f }, 1);
    CHECK(s.m.f.z < -0.25f && fabsf(s.m.r.z) < 0.05f, "nose %.2f, side %.2f", (double)s.m.f.z, (double)s.m.r.z);
    CHECK(s.v.x * s.m.f.x + s.v.y * s.m.f.y > 2, "it does not fly where it leans: %.1f m/s", (double)dot(s.v, s.m.f));
    for (int i = 0; i < 5; i++) fly(&s, w, &t, (sticks_t){ .throttle = 0.3f }, 0.4f);
    CHECK(s.m.u.z > 0.998f, "it does not level: %.3f", (double)s.m.u.z);
}

static void ground(const world_t *w) {
    const tune_t t = tune_of(0);
    sim_t s = { .free = 1 };
    sim_reset(&s);
    fly(&s, w, &t, (sticks_t){ 0 }, 0.5f);
    fly(&s, w, &t, (sticks_t){ .throttle = 0.35f }, 0.6f);
    CHECK(!s.landed && s.p.z > 0.8f, "it does not take off: %.2f m", (double)s.p.z);
    int ms = 0;
    while (!s.landed && !s.crashed && ms++ < 20000) fly(&s, w, &t, (sticks_t){ .throttle = s.v.z < -1.5f ? 0.3f : 0.1f }, 0.001f);
    CHECK(s.landed, "it does not come down: %.1f m", (double)s.p.z);
    fly(&s, w, &t, (sticks_t){ 0 }, 2);
    const v3 at = s.p;
    int off = 0;
    for (int i = 0; i < 2000; i++) { fly(&s, w, &t, (sticks_t){ 0 }, 0.001f); off += !s.landed; }
    CHECK(!s.crashed && !off && len(sub(s.p, at)) < 0.01f && s.m.u.z > 0.99f, "it does not stand: %d ms in the air, %.3f m on, %.3f", off, (double)len(sub(s.p, at)), (double)s.m.u.z);
    s.armed = 0;
    const sticks_t none = { 0 };
    for (int i = 0; i < 1000; i++) sim_step(&s, w, &t, &none);
    CHECK(s.quad.w[0] < 150 && s.landed, "disarmed its motors turn at %.0f rad/s", (double)s.quad.w[0]);
}

/* The shaking of the prop wash is there when it sinks straight down, and not when it flies ahead */
static void wash(const world_t *w) {
    const tune_t t = tune_of(0);
    float shakes[2];
    for (int ahead = 0; ahead < 2; ahead++) {
        sim_t s = up_there(w, &t);
        fly(&s, w, &t, (sticks_t){ 0 }, 0.8f);
        s.v.y = ahead ? 15 : 0;
        shakes[ahead] = 0;
        for (int i = 0; i < 300; i++) { fly(&s, w, &t, (sticks_t){ .throttle = 0.35f }, 0.001f); shakes[ahead] = fmaxf(shakes[ahead], len(s.w) * GRAD); }
    }
    CHECK(shakes[0] > 2 * shakes[1] && shakes[0] > 5 && shakes[0] < 120, "prop wash turns it at %.0f deg/s, and %.0f when it flies on", (double)shakes[0], (double)shakes[1]);
}

/* What each throttle gives, standing still: the autopilot has it from the simple model's curve */
#define STEPS 40
static void curve(float pull[STEPS + 1]) {
    const m3 m = m3_yaw(0);
    for (int i = 0; i <= STEPS; i++) {
        rotors_t q;
        quad_reset(&q);
        for (int k = 0; k < 400; k++) { v3 still = v3_of(0, 0, 0); quad_step(&q, &m, still, &still, (float[]){ 0, 0, 0, (float)i / STEPS }, 1, SIM_DT); }
        pull[i] = q.thrust / QUAD_MASS;
    }
}

static float same_pull(const float pull[STEPS + 1], float throttle) {
    const float a = thrust_of(throttle);
    int i = 1;
    while (i < STEPS && pull[i] < a) i++;
    return clampf(((float)(i - 1) + (a - pull[i - 1]) / (pull[i] - pull[i - 1])) / STEPS, 0, 1);
}

/* Betaflight makes the motors do what the autopilot asks */
static void course(int n) {
    world_t w;
    if (world_make(&w, n)) { CHECK(0, "no memory"); return; }
    const tune_t t = { .angle = 1, .rate_max = FS_RAD(600), .quad = quad_step, .quad_reset = quad_reset };
    quad_init(t.rate_max, 0, 1);
    float pull[STEPS + 1];
    curve(pull);
    sim_t s = { 0 };
    sim_reset(&s);
    int crashes = 0, was = 0;
    for (int i = 0; i < 400 * 1000 && s.laps < 1; i++) {
        sticks_t in = sim_autopilot(&s, &w);
        in.throttle = same_pull(pull, in.throttle);
        sim_step(&s, &w, &t, &in);
        if (s.crashed && !was) crashes++;
        was = s.crashed;
        if (!isfinite(s.p.x + s.p.y + s.p.z + s.v.x + s.v.y + s.v.z)) { CHECK(0, "%s: lost", w.name); break; }
    }
    printf("%s: %.1f s, %d crashes\n", w.name, (double)s.last, crashes);
    CHECK(s.laps == 1 && crashes == 0, "%s: %d laps, %d crashes, next gate %d", w.name, s.laps, crashes, s.next);
    world_free(&w);
}

/* Once put somewhere anew nothing of the flight before is left in it: the same sticks fly the same way */
static void again(const world_t *w) {
    const tune_t t = tune_of(0);
    v3 end[2];
    for (int i = 0; i < 2; i++) {
        sim_t s = { .free = 1 };
        sim_reset(&s);
        fly(&s, w, &t, (sticks_t){ 0 }, 0.3f);
        fly(&s, w, &t, (sticks_t){ .throttle = 0.5f, .roll = 0.3f, .yaw = 0.2f }, 0.6f);
        end[i] = s.p;
        fly(&s, w, &t, (sticks_t){ .throttle = 1, .pitch = -1 }, 1);
    }
    CHECK(len(sub(end[0], end[1])) < 0.05f, "the second flight ends %.2f m from the first", (double)len(sub(end[0], end[1])));
}

int main(void) {
    world_t w;
    if (world_make(&w, 0)) return 1;
    acro(&w);
    angle(&w);
    ground(&w);
    wash(&w);
    again(&w);
    world_free(&w);
    for (int i = 0; i < world_races(); i++) course(i);
    if (!failed) printf("ok\n");
    return failed ? 1 : 0;
}
