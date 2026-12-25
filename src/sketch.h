// SPDX-License-Identifier: AGPL-3.0-or-later
/* Triangles made anew for every picture: signs, streaks, what the games add to the world. */
#ifndef FS_SKETCH_H
#define FS_SKETCH_H
#include "world.h"

typedef struct { tri_t *out; int n, cap; v3 cam; m3 look; } sketch_t;

/* Flat, and turned to the camera whichever way its corners go round; as bright as light says */
void sketch_facet(sketch_t *s, v3 a, v3 b, v3 c, uint32_t rgb, float light);
/* A sign above something, foot at its lower end, as large from afar as from near */
void sketch_mark(sketch_t *s, v3 over, float r, uint32_t rgb);
/* An arrow ahead, low in the picture, that points to something out of sight; nothing when it is in view */
void sketch_arrow(sketch_t *s, v3 to);
#endif
