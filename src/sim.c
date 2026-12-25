// SPDX-License-Identifier: AGPL-3.0-or-later
/* A 5" freestyle quad, roughly: 6:1 thrust, some 40 m/s flat out. The flight controller is taken as perfect: the
 * rates follow the sticks with the motors' lag. */
#include <string.h>

#include "sim.h"

#define G 9.81f
#define THRUST_MAX (6 * G)
#define MOTOR_TAU 0.04f
#define RATE_TAU 0.035f
#define DRAG_1 0.15f
#define DRAG_2 0.03f
#define LEAN_MAX FS_RAD(55)
#define CRASH_SPEED 5.0f        /* into something; slower only bumps */
#define CRASH_SHOWN 1.5f
#define FINISH_SHOWN 3.0f

static float thrust_of(float t) { return THRUST_MAX * (0.4f * t + 0.6f * t * t); }
static float throttle_for(float a) {
    const float y = clampf(a / THRUST_MAX, 0, 1);
    return (-0.4f + sqrtf(0.16f + 2.4f * y)) / 1.2f;
}

static void place(sim_t *s, v3 p, float yaw) {
    s->p = p;
    s->v = s->w = v3_of(0, 0, 0);
    s->m = m3_yaw(yaw);
    s->thrust = s->crash_t = 0;
    s->crashed = s->finished = 0;
    s->landed = 1;
}

void sim_reset(sim_t *s) {
    const float best = s->best;
    const int armed = s->armed, was = s->arm_was;
    memset(s, 0, sizeof *s);
    s->best = best;
    s->armed = armed;
    s->arm_was = was;
    place(s, v3_of(0, 0, QUAD_R), 0);
}

static void crash(sim_t *s) {
    s->crashed = 1;
    s->crash_t = 0;
    s->v = mul(s->v, 0.2f);
    s->thrust = 0;
}

static void turn(m3 *m, v3 w, float dt) {
    const v3 world = add(add(mul(m->r, w.x), mul(m->f, w.y)), mul(m->u, w.z));
    m->f = unit(mad(m->f, cross(world, m->f), dt));
    m->r = unit(sub(mad(m->r, cross(world, m->r), dt), mul(m->f, dot(m->f, mad(m->r, cross(world, m->r), dt)))));
    m->u = cross(m->r, m->f);
}

/* Off a surface with normal n that the quad is depth inside of */
static void touch(sim_t *s, v3 n, float depth, int ground) {
    s->p = mad(s->p, n, depth);
    const float into = -dot(s->v, n);
    if (into > CRASH_SPEED || (ground && s->m.u.z < 0.3f && len(s->v) > 2)) { crash(s); return; }
    if (into > 0) s->v = mad(s->v, n, into * (into > 0.5f ? 1.3f : 1));
}

static void race(sim_t *s, const world_t *w, v3 from) {
    if (s->running) s->lap += SIM_DT;
    if (!gate_passed(&w->gate[s->next], from, s->p)) return;
    const int end = w->sprint ? w->gates - 1 : 0;
    if (s->next == end && s->running) {
        s->last = s->lap;
        s->laps++;
        if (s->best <= 0 || s->last < s->best) s->best = s->last;
        if (w->sprint) { s->running = 0; s->finished = 1; s->crash_t = 0; }
    }
    if (s->next == 0) {
        s->running = 1;
        s->lap = 0;
    }
    s->next = (s->next + 1) % w->gates;
}

void sim_step(sim_t *s, const world_t *w, const tune_t *t, const sticks_t *in) {
    /* the switch arms once the throttle is down, as a flight controller has it */
    if (!in->arm) s->armed = 0;
    else if (!s->arm_was && in->throttle < 0.05f) s->armed = 1;
    if (!in->arm || s->armed) s->arm_was = in->arm;

    if (s->finished) {
        s->p = mad(s->p, s->v, SIM_DT);
        s->p.z = fmaxf(s->p.z, QUAD_R);
        s->v = mul(s->v, 1 - 1.5f * SIM_DT);
        if ((s->crash_t += SIM_DT) >= FINISH_SHOWN) { place(s, v3_of(0, 0, QUAD_R), 0); s->lap = 0; }
        return;
    }
    if (s->crashed) {
        if ((s->crash_t += SIM_DT) >= CRASH_SHOWN) {
            if (s->running) place(s, world_spawn(w, s->next), w->gate[s->next].yaw);
            else sim_reset(s);
            s->armed = in->arm;
        }
        if (s->running) s->lap += SIM_DT;
        return;
    }

    v3 want = v3_of(0, 0, 0);
    if (s->armed) {
        const float stick[3] = { -in->pitch, in->roll, -in->yaw };
        float r[3];
        for (int i = 0; i < 3; i++) r[i] = t->rate_max * stick[i] * (1 - t->expo + t->expo * stick[i] * stick[i]);
        if (t->angle) {
            const float roll = atan2f(-s->m.r.z, s->m.u.z), nose = asinf(clampf(s->m.f.z, -1, 1));
            r[0] = 9 * (stick[0] * LEAN_MAX - nose);
            r[1] = 9 * (stick[1] * LEAN_MAX - roll);
        }
        want = v3_of(r[0], r[1], r[2]);
    }
    s->w = mad(s->w, sub(want, s->w), SIM_DT / RATE_TAU);
    s->thrust += ((s->armed ? thrust_of(clampf(in->throttle, 0, 1)) : 0) - s->thrust) * (SIM_DT / MOTOR_TAU);

    const v3 from = s->p;
    v3 a = mul(s->m.u, s->thrust);
    a.z -= G;
    a = mad(a, s->v, -(DRAG_1 + DRAG_2 * len(s->v)));
    s->v = mad(s->v, a, SIM_DT);
    s->p = mad(s->p, s->v, SIM_DT);

    s->landed = s->p.z <= QUAD_R;
    if (s->landed) {
        touch(s, v3_of(0, 0, 1), QUAD_R - s->p.z, 1);
        if (s->crashed) return;
        /* on its skids: it slides to a stop, and tips back onto them */
        s->v = mul(s->v, 1 - 4 * SIM_DT);
        s->w = v3_of(0, 0, s->w.z);
        const v3 up = cross(s->m.u, v3_of(0, 0, 1));
        s->w.x += 6 * dot(up, s->m.r);
        s->w.y += 6 * dot(up, s->m.f);
        if (s->m.u.z < -0.99f) s->w.x += 1;
    }
    turn(&s->m, s->w, SIM_DT);

    v3 n;
    const float depth = world_hit(w, s->p, QUAD_R, &n);
    if (depth > 0) touch(s, n, depth, 0);
    if (!s->crashed && world_struck(w, s->lap, s->p, QUAD_R)) crash(s);
    if (!s->crashed) race(s, w, from);
}

sticks_t sim_autopilot(const sim_t *s, const world_t *w) {
    const gate_t *g = &w->gate[s->next];
    const v3 dir = gate_axes(g).f, to = sub(g->c, s->p);
    /* a point on the gate's axis that moves up to it and through as the quad gets near */
    const float wide = g->dive ? hypotf(to.x, to.y) * 1.5f + fmaxf(0, to.z + 1) : hypotf(to.x, to.y);
    const v3 aim = sub(mad(g->c, dir, 2.5f - clampf(0.7f * wide, 0, g->dive ? 5 : 14)), s->p);
    const float far = hypotf(aim.x, aim.y) + 1e-3f;
    float speed = 9;
    if (g->dive) speed = fminf(speed, 1.6f * far);
    /* something moves in the gate: slower until it will be out of the way */
    const float near = len(to), ahead = -dot(to, dir);
    if (w->movers && near < 16 && ahead < 0)
        for (float d = -2.5f; d < 7; d += 0.5f) {
            const float when = s->lap + (near + d) / fmaxf(6, len(s->v));
            if (near + d > 0 && world_struck(w, when, mad(g->c, dir, d), 0.6f)) speed = near < 6 ? 0.5f : 4;
        }
    v3 a = v3_of(2.2f * (aim.x / far * speed - s->v.x), 2.2f * (aim.y / far * speed - s->v.y), 0);
    const float level_z = g->dive ? aim.z : g->c.z - s->p.z;
    a.z = 5 * (clampf(2 * level_z, -4, 6) - s->v.z);
    const float heading = atan2f(-s->m.f.x, s->m.f.y);
    float off = atan2f(-aim.x, aim.y) - heading;
    off -= 2 * FS_PI * roundf(off / (2 * FS_PI));
    const m3 level = m3_yaw(heading);
    const float up = G + clampf(a.z, -6, 12);
    sticks_t c = { .arm = 1 };
    c.pitch = clampf(atan2f(dot(a, level.f), up) / LEAN_MAX, -0.8f, 0.8f);
    c.roll = clampf(atan2f(dot(a, level.r), up) / LEAN_MAX, -0.8f, 0.8f);
    c.yaw = clampf(-off * 0.35f, -0.4f, 0.4f);
    c.throttle = s->armed ? throttle_for(up / clampf(s->m.u.z, 0.5f, 1)) : 0;
    return c;
}
