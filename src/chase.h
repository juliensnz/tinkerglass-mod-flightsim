// SPDX-License-Identifier: AGPL-3.0-or-later
/* The chase: a car on a road round the course, faster and faster, and the pilot who stays behind it. */
#ifndef FS_CHASE_H
#define FS_CHASE_H
#include "scores.h"
#include "sim.h"

#define CHASE_ROAD 1600         /* metres at most */
#define CHASE_NEAR 12.0f        /* this near counts */
#define CHASE_TRIS 700          /* the most that chase_tris makes */

enum { CHASE_READY, CHASE_ON, CHASE_OVER };

typedef struct {
    v3 *road; int roads;        /* a metre apart, round and round, seen from above: z is 0 */
    const float *land;          /* the world's */
    float *most;                /* how fast it takes each */
    int state, waits;           /* waits: for the pilot, who crashed */
    float at, speed, brakes;    /* metres along the road; m/s; seconds the lights stay on */
    v3 p; m3 m;                 /* the car: on the ground, in its middle */
    float t, over_t, wait_t;
    float far, link;            /* metres to it; 1 to 0, when it is lost */
    float close_t, points;      /* seconds without a break near it */
    int times, near, crashed, hits;
    scores_t best;
} chase_t;

int chase_new(chase_t *c, const world_t *w);    /* 0, or -1 without memory or a way for it */
void chase_free(chase_t *c);
void chase_reset(chase_t *c);           /* before a game; the best scores stay */
/* look: the camera's forward. 1: the game is over, and its score has joined the best ones */
int chase_step(chase_t *c, sim_t *s, v3 look, float dt);
sticks_t chase_autopilot(const chase_t *c, const sim_t *s);
int chase_tris(const chase_t *c, const world_t *car, v3 cam, const m3 *look, tri_t *out);
#endif
