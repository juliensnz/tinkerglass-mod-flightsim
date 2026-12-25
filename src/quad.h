// SPDX-License-Identifier: AGPL-3.0-or-later
/* The other flight model: a quad of four motors and propellers that Betaflight holds in the air (fc.h). */
#ifndef FS_QUAD_H
#define FS_QUAD_H
#include "vec.h"

typedef struct {
    float w[4];                 /* how fast each motor turns, rad/s: rear right, front right, rear left, front left */
    float volts;                /* the battery's, under load */
    float wash[4], gust;        /* prop wash: how much each propeller's thrust shakes, and how strongly now */
    unsigned seed;
    float thrust;               /* all four together, N */
    float held[4];              /* the sticks as Betaflight has them, and since when */
    float held_t;
} rotors_t;

#define QUAD_MASS 0.70f         /* kg, with its battery */

void quad_init(float rate_max, float expo, int angle);
void quad_reset(rotors_t *q);
/* dt further (a sim's step), of a quad that lies as m, moves with v and turns with *w (rad/s about its axes): turns w
 * on and gives the acceleration, gravity left out. sticks: right, forward, right, throttle */
v3 quad_step(rotors_t *q, const m3 *m, v3 v, v3 *w, const float sticks[4], int armed, float dt);
#endif
