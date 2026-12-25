// SPDX-License-Identifier: AGPL-3.0-or-later
/* A flat-shaded picture of the world, by the CPU. */
#ifndef FS_RENDER_H
#define FS_RENDER_H
#include <stdint.h>

#include "overlay.h"
#include "world.h"

typedef struct render render_t;
typedef struct { v3 p; m3 m; float hfov; } camera_t;    /* hfov in radians */

/* The quad's camera: tilted up by tilt (radians) */
camera_t render_camera(v3 p, const m3 *body, float tilt, float hfov);

/* before the first frame of a race: its ground and colours; 0, or -1 without memory. w->land has to stay */
int render_world(render_t *r, const world_t *w);
render_t *render_new(int threads);                      /* NULL without memory; the caller's thread is one of them */
void render_free(render_t *r);
/* Where a picture of RENDER_W x RENDER_H goes: NV12 (BT.709, limited range), and what lies over it, or NULL */
#define RENDER_W 1920
#define RENDER_H 1080
typedef struct { uint8_t *luma, *chroma; int stride; const overlay_t *over; } target_t;
/* drawn at 1/scale (2 or 3) of that; next: the gate to light up, or -1; more: triangles besides the world's, or NULL */
void render_frame(render_t *r, const world_t *w, const camera_t *cam, int next, const tri_t *more, int mores,
                  const target_t *out, int scale);
#endif
