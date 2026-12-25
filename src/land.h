// SPDX-License-Identifier: AGPL-3.0-or-later
/* The lie of the land: heights on a grid, each of its squares two flat triangles, to fly over as they are seen. */
#ifndef FS_LAND_H
#define FS_LAND_H
#include <stdint.h>

#include "vec.h"

#define LAND_M 4.0f             /* a square's side */
#define LAND_N 176              /* squares each way */
#define LAND_SIDE (LAND_N + 1)
#define LAND_X (-376.0f)        /* the first corner */
#define LAND_Y (-324.0f)

/* Where something stands, seen from above, and what stands there on one level */
typedef struct { float x, y, hx, hy, yaw; int level; } plot_t;

float noise(int x, int y, int seed);            /* 0..1 */
float soft(float x, float y, int n, int seed);  /* the same between, smooth, and again after n; x and y from 0 */

/* The heights, or NULL without memory: hills of about 10 m times hills, 0 at the start. Plots of one level (counted from
 * 0; each has at least one) touch the ground at the same height, which *at says; flat: around them, that is so */
float *land_make(float hills, int seed, const plot_t *plot, int plots, const int *flat, float *at, int levels);
/* land may be NULL: level ground at 0 */
float land_at(const float *land, float x, float y);
v3 land_up(const float *land, float x, float y);        /* the way up from it, a unit vector */
/* Where the sun would throw p's shadow */
v3 land_shade(const float *land, v3 p, v3 sun);
#endif
