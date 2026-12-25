// SPDX-License-Identifier: AGPL-3.0-or-later
/* The quad's flight and the lap. */
#ifndef FS_SIM_H
#define FS_SIM_H
#include "quad.h"
#include "world.h"

#define SIM_DT 0.001f

typedef struct { float roll, pitch, yaw, throttle; int arm; } sticks_t;     /* -1..1: right, forward, right; throttle 0..1 */

typedef struct {
    int angle;                  /* the sticks set the lean, and centred they level the quad */
    float rate_max;             /* rad/s at full stick */
    float expo;                 /* 0..1: softer around the centre */
    /* quad_step, after quad_init: four motors and Betaflight. NULL: the simple model. Betaflight there is once, so only
     * one quad at a time can fly with it */
    v3 (*quad)(rotors_t *q, const m3 *m, v3 v, v3 *w, const float sticks[4], int armed, float dt);
    void (*quad_reset)(rotors_t *q);
} tune_t;

/* A round platform to stand on: the middle of its top, how it moves, its radius */
#define DECK_TALL 0.22f
typedef struct { v3 c, v; float r; } deck_t;

typedef struct {
    const deck_t *deck; int decks;      /* not ours; sim_reset keeps them */
    int free;                   /* no lap: the gates are only things that stand there; sim_reset keeps it */
    v3 p, v, w;                 /* w: rad/s about the body's axes */
    m3 m;
    float thrust;               /* m/s^2, lags behind the stick */
    rotors_t quad;                /* with tune_t's quad */
    int quad_on;                /* that one is as it was a moment ago, not put somewhere anew */
    int armed, arm_was, landed, crashed;
    int finished;               /* a sprint: it glides on for a moment, and stands on the start again */
    float crash_t;              /* seconds since; or since the finish */
    int next;                   /* the gate to fly through */
    int running, laps;
    float lap, last, best;      /* seconds; last and best 0: none yet */
} sim_t;

void sim_reset(sim_t *s);       /* on the start, the lap stopped; the best time stays */
void sim_step(sim_t *s, const world_t *w, const tune_t *t, const sticks_t *in);     /* SIM_DT further */
void sim_crash(sim_t *s);
/* What flies the course by itself, in angle mode */
sticks_t sim_autopilot(const sim_t *s, const world_t *w);
/* The sticks, with that tune, for an acceleration in the world (hovering is 0), and a turn by off (radians) */
sticks_t sim_steer(const sim_t *s, v3 a, float off);
#define SIM_PILOT_TUNE ((tune_t){ .angle = 1, .rate_max = FS_RAD(600), .expo = 0 })
#endif
