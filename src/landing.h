// SPDX-License-Identifier: AGPL-3.0-or-later
/* The landing challenge: ten pads in the air, one after the other, the same in every game. */
#ifndef FS_LANDING_H
#define FS_LANDING_H
#include "scores.h"
#include "sim.h"

#define LANDING_PADS 10
#define LANDING_QUADS 3
#define LANDING_TRIS 600        /* the most that landing_tris makes */

enum { LANDING_READY, LANDING_ON, LANDING_OVER };

typedef struct { v3 base, swing; float r, period; } pad_t;      /* period 0: it stands still */

typedef struct {
    pad_t pad[LANDING_PADS];
    deck_t deck[2];             /* the one to land on, and the one before, which stays until the next landing */
    int decks;
    int state, n, quads, score; /* n: pads done */
    float clock, pad_t, over_t; /* seconds: of the pads' way, on this pad, since the end */
    float still, fell;          /* seconds it has stood on the pad; how fast it came down on it */
    int crashed, touched;
    /* the last landing, for the display */
    int done, gain, exact;      /* done counts them; exact: in the middle */
    float off, hard;            /* metres from the middle; m/s */
    scores_t best;
} landing_t;

int landing_new(landing_t *l, const world_t *w);        /* 0, or -1: no room for the pads */
void landing_reset(landing_t *l);       /* before a game; the best scores stay */
void landing_tick(landing_t *l);        /* the pads SIM_DT further: before each sim_step, with sim_t's deck set to l's */
/* After a frame's steps. 1: the game is over, and its score has joined the best ones */
int landing_step(landing_t *l, const sim_t *s, float dt);
/* What lands by itself, in angle mode */
sticks_t landing_autopilot(const landing_t *l, const sim_t *s);
int landing_tris(const landing_t *l, const float *land, v3 quad, v3 cam, const m3 *look, tri_t *out);
#endif
