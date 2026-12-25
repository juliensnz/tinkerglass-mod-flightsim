// SPDX-License-Identifier: AGPL-3.0-or-later
/* A race's course: gates, what stands around them, and their triangles. */
#ifndef FS_WORLD_H
#define FS_WORLD_H
#include <stdint.h>

#include "land.h"
#include "vec.h"

#define GATE_W 3.2f             /* the usual opening */
#define GATE_H 2.6f
#define QUAD_R 0.12f            /* the quad is a sphere to what it hits */

typedef struct {
    v3 c;                       /* the opening's centre */
    float yaw;                  /* flown through towards it */
    float w, h;
    float floor;                /* what its posts stand on */
    int dive;                   /* it lies flat: flown through downwards */
} gate_t;
typedef struct { v3 c, half; float yaw; } box_t;                /* turned about z only */
typedef struct {
    v3 v[3], n;
    v3 light;                   /* what falls on it, of each colour */
    uint32_t rgb;
    int gate;                   /* whose coloured part it is, NO_GATE, STAR, or SHADOW: darkens the ground it lies on */
} tri_t;
/* An obstacle on the move, by the lap's clock: every lap finds it the same, and before the first it stands still */
typedef struct {
    box_t b;                    /* where it is in the middle */
    v3 swing;                   /* to either side of that */
    float period;               /* seconds */
    int spin;                   /* turns about its middle instead */
} mover_t;
/* colours: the horizon, the sky above, grass, earth, sunlight, light in the shade */
typedef struct { v3 haze, zenith, grass, dirt, sun, shade; } theme_t;
#define THEME_DAY { { 204, 217, 226 }, { 58, 116, 196 }, { 104, 146, 66 }, { 171, 134, 94 }, { 0.64f, 0.57f, 0.42f }, { 0.50f, 0.56f, 0.67f } }
/* Triangles that stand together: all behind the camera or beside its view, or too far to matter, they are left out */
typedef struct {
    int first, count;
    v3 c; float r;              /* a sphere around them */
    float seen;                 /* from no further than this */
} group_t;
#define NO_GATE (-1)
#define SHADOW (-2)
#define STAR (-3)               /* no haze before it */
#define SUN v3_of(0.5829f, -0.4769f, 0.6579f)           /* where it stands: a unit vector */

typedef struct {
    gate_t *gate;  int gates;
    int sprint;                 /* from the first gate to the last, not round and round */
    box_t *box;    int boxes;
    tri_t *tri;    int tris;    /* the shadows first */
    int shadows;                /* those of what stands still: ground.c draws them into the ground */
    group_t *group; int groups, cap_group;      /* every triangle is in one, in order */
    int cap_box, cap_tri;
    mover_t *mover; int movers;
    float *land;                /* its heights, or NULL: level */
    const char *name, *level, *file;    /* file: of its best laps */
    float medal[3];             /* gold, silver, bronze: seconds */
    theme_t theme;
    const v3 *road; int roads;  /* not ours: a road round and round that the ground shows instead of the way, or NULL */
    int night;                  /* the moon stands where the sun did; windows and gates are lit */
} world_t;

int world_races(void);
int world_make(world_t *w, int race);   /* 0, or -1 without memory */
int world_make_night(world_t *w, int race);
void world_free(world_t *w);

/* The ghost's quad about its own middle, larger than life to be seen from afar; its triangles at p, turned by m, into out
 * (quad->tris of them) */
int world_quad(world_t *quad, const uint32_t color[4]);  /* body, arms, propellers in front and behind */
extern const uint32_t WORLD_GHOST[4];
int world_car(world_t *car);            /* on the ground, its nose to the north */
int world_balloon(world_t *b);          /* the same way: a balloon, some 2 m high */
void world_place(const world_t *quad, v3 p, const m3 *m, tri_t *out);
/* Its shadow on the land, instead: how many triangles, at most quad->tris */
int world_shadow(const world_t *quad, const float *land, v3 p, const m3 *m, tri_t *out);

/* The gate's own axes: across, through, and the third */
m3 gate_axes(const gate_t *g);
float world_ground(const world_t *w, float x, float y);         /* how high it is there */
/* Where a quad that crashed on the way to a gate starts again */
v3 world_spawn(const world_t *w, int gate);
/* The way flown, t (0..1) from gate i to the one after it: a curve that goes through each straight. *yaw: its heading */
v3 world_way(const world_t *w, int i, float t, float *yaw);
/* How many such stretches there are: a sprint has none after its last gate */
int world_ways(const world_t *w);
/* The moving obstacles t seconds into a lap: their triangles into out (WORLD_MOVER_TRIS each at most), how many; and
 * whether a sphere at p touches one */
#define WORLD_MOVER_TRIS 200
int world_movers(const world_t *w, float t, tri_t *out);
int world_struck(const world_t *w, float t, v3 p, float r);

/* Went from a to b forwards through the gate's opening */
int gate_passed(const gate_t *g, v3 a, v3 b);
/* A sphere at p touches something other than the ground: how deep, and which way out in *n. 0: nothing */
float world_hit(const world_t *w, v3 p, float r, v3 *n);
/* How far one gets from p along way (a unit vector) before something that stands still, or the ground; at most far */
float world_ray(const world_t *w, v3 p, v3 way, float far);
#endif
