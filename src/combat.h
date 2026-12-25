// SPDX-License-Identifier: AGPL-3.0-or-later
/* The shooter: waves of targets on the race's own way, the pilot's guns, what shoots back, and the score. */
#ifndef FS_COMBAT_H
#define FS_COMBAT_H
#include <stddef.h>
#include <stdint.h>

#include "scores.h"
#include "sim.h"

#define COMBAT_FOES 14
#define COMBAT_BOLTS 48
#define COMBAT_BITS 96
#define COMBAT_SHIELD 5
#define COMBAT_TRIS 6000        /* the most that combat_tris makes */

enum { BALLOON, SCOUT, HUNTER, CARRIER, FOE_KINDS };
enum { COMBAT_READY, COMBAT_ON, COMBAT_OVER };

typedef struct { v3 p; m3 m; } pose_t;
typedef struct {
    int kind, hp;               /* hp 0: free */
    float at, way;              /* seconds into the recorded flight; how fast, and which way along it */
    v3 p, v; m3 m;
    float age, aim, flash;      /* seconds: since it came, to its next shot, it still lights up from a hit */
} foe_t;
typedef struct { v3 p, v; float left, gone; int theirs; } bolt_t;       /* left: seconds, 0: free; gone: metres */
typedef struct { v3 p, v; float left, size; uint32_t rgb; } bit_t;      /* what flies off */

typedef struct {
    pose_t *way; int ways, open;        /* a flight round the race, every COMBAT_EVERY seconds; open: it does not close */
    foe_t foe[COMBAT_FOES];
    bolt_t bolt[COMBAT_BOLTS];
    bit_t bit[COMBAT_BITS];
    int bits;                           /* where the next one goes */
    int state, wave, score, shield, combo;
    float wave_t, over_t, calm;         /* seconds in this wave, since the end, until the next wave */
    float hot, safe, combo_t;           /* to the next shot; nothing hurts; for the next hit to count more */
    int left_gun, crashed, aimed;       /* aimed: the foe in the sight, or -1 */
    int hurt, won;                      /* count the hits taken, and what was shot, for the display */
    int gain, times;                    /* what the last one gave */
    int bonus;                          /* what the last wave gave */
    scores_t best;
    uint32_t seed;
} combat_t;

/* The pilot, a frame at a time */
typedef struct {
    v3 p, v;
    m3 cam;                             /* the guns point where the camera looks */
    int trigger, automatic;             /* fires; fires by itself at what is in the sight */
    int flying, crashed;
    int wide;                           /* the demo, which flies its lap and does not aim: the guns turn to what is ahead */
} gunner_t;

int combat_new(combat_t *c, const world_t *w, uint32_t seed);   /* 0, or -1 without memory */
void combat_free(combat_t *c);
void combat_reset(combat_t *c);         /* before a game; the best scores stay */
/* 1: the game is over, and its score has joined the best ones */
int combat_step(combat_t *c, const world_t *w, const gunner_t *g, float dt);
int combat_left(const combat_t *c);     /* targets */

/* What they look like */
typedef struct { world_t mesh[FOE_KINDS]; } models_t;
int combat_models(models_t *m);         /* 0, or -1 without memory */
void combat_models_free(models_t *m);
int combat_tris(const combat_t *c, const models_t *m, const float *land, v3 cam, const m3 *look, tri_t *out);
#endif
