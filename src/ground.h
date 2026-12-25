// SPDX-License-Identifier: AGPL-3.0-or-later
/* The pictures the ground and the sky are drawn from, made at the start. */
#ifndef FS_GROUND_H
#define FS_GROUND_H
#include <stdint.h>

#include "world.h"

#define GRIT 256                /* blades of grass: a tile of noise, a byte each */
#define CLOUD 512               /* soft noise: clouds, and patches in the lawn */
#define TRACK 1024              /* how trodden the ground is, TRACK_M a pixel from (TRACK_X, TRACK_Y) */
#define TRACK_M 0.1875f
#define TRACK_X (-121.0f)
#define TRACK_Y (-66.0f)
#define TRACK_FAR (TRACK * TRACK)       /* where the same at a quarter of the size follows it, for the distance */

typedef struct { uint8_t *grit, *cloud, *track; } ground_t;
int ground_make(ground_t *g);   /* 0, or -1 without memory */
void ground_track(ground_t *g, const world_t *w);       /* the track of this race */
void ground_free(ground_t *g);
#endif
