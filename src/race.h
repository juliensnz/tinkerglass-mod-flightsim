// SPDX-License-Identifier: AGPL-3.0-or-later
/* The laps: what they took from gate to gate, the best ones, and the best one's way as a ghost. */
#ifndef FS_RACE_H
#define FS_RACE_H
#include <stddef.h>
#include <stdint.h>

#include "sim.h"

#define RACE_TOP 5
#define RACE_GATES 32
#define RACE_SAMPLES (5 * 60 * 25)      /* a longer lap counts, but leaves no ghost */

typedef struct { int16_t p[3], r[3], f[3]; } sample_t;          /* cm; right and forward as 1/32767 */

typedef struct {
    float split[RACE_GATES];            /* seconds into the lap at each gate; [0] unused */
    sample_t *at;                       /* every RACE_EVERY seconds from the start line */
    int samples;                        /* 0: no ghost */
} lap_t;

typedef struct {
    uint32_t course;
    int gates;
    float top[RACE_TOP];                /* seconds, the fastest first; 0: none */
    lap_t best, now;
    int running, next, laps, full;
    /* the last gate, for the display */
    int passed;                         /* counts them */
    float time, gap;                    /* at that gate; against the best lap so far */
    int lap_done, has_gap, record;
} race_t;

int race_new(race_t *r, const world_t *w);      /* 0, or -1 without memory */
void race_free(race_t *r);
/* After each sim_step. 1: a lap has just joined the best ones */
int race_watch(race_t *r, const sim_t *s);
/* Where the best lap's quad was t seconds into it: 1, or 0 when there is none (any more) */
int race_ghost(const race_t *r, float t, v3 *p, m3 *m);

/* The best laps as a file: its size, 0 without memory; *out is malloc'd */
size_t race_pack(const race_t *r, uint8_t **out);
/* 0, or -1 when it is damaged or from another course; r is then as it was */
int race_unpack(race_t *r, const uint8_t *b, size_t n);
#define RACE_FILE_MAX (256 + RACE_SAMPLES * sizeof(sample_t))
#endif
