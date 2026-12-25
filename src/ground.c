// SPDX-License-Identifier: AGPL-3.0-or-later
#include <stdlib.h>
#include <string.h>

#include "ground.h"

static void stamp(uint8_t *track, float x, float y, float edge) {
    const float core = edge - 1.4f;
    const int cx = (int)((x - TRACK_X) / TRACK_M), cy = (int)((y - TRACK_Y) / TRACK_M), r = (int)(edge / TRACK_M) + 1;
    for (int j = cy - r; j <= cy + r; j++)
        for (int i = cx - r; i <= cx + r; i++) {
            if (i < 0 || j < 0 || i >= TRACK || j >= TRACK) continue;
            const float d = hypotf(TRACK_X + ((float)i + 0.5f) * TRACK_M - x, TRACK_Y + ((float)j + 0.5f) * TRACK_M - y);
            const int v = (int)(255 * clampf((edge - d) / (edge - core), 0, 1));
            uint8_t *p = &track[j * TRACK + i];
            if (v > *p) *p = (uint8_t)v;
        }
}

int ground_make(ground_t *g) {
    g->grit = malloc(GRIT * GRIT);
    g->cloud = malloc(CLOUD * CLOUD);
    g->mark = calloc(MARKS, sizeof *g->mark);
    if (!g->grit || !g->cloud || !g->mark) { ground_free(g); return -1; }
    for (int y = 0; y < GRIT; y++)
        for (int x = 0; x < GRIT; x++)
            g->grit[y * GRIT + x] = (uint8_t)(255 * (0.55f * noise(x, y, 1) + 0.45f * soft((float)x / 4, (float)y / 4, GRIT / 4, 2)));
    for (int y = 0; y < CLOUD; y++)
        for (int x = 0; x < CLOUD; x++) {
            float v = 0, k = 0.5f;
            for (int cells = 5; cells <= 80; cells *= 2, k *= 0.5f)
                v += k * soft((float)(x * cells) / CLOUD, (float)(y * cells) / CLOUD, cells, cells);
            g->cloud[y * CLOUD + x] = (uint8_t)(255 * clampf(v, 0, 1));
        }
    return 0;
}

/* A shadow's triangle, on a picture of the ground twice as fine as the track: soft edges come from there */
#define FINE (2 * TRACK)
static void shade(uint8_t *fine, const tri_t *t) {
    float x[3], y[3];
    for (int i = 0; i < 3; i++) {
        x[i] = (t->v[i].x - TRACK_X) * (2 / TRACK_M) - 0.5f;
        y[i] = (t->v[i].y - TRACK_Y) * (2 / TRACK_M) - 0.5f;
    }
    const int y0 = (int)clampf(ceilf(fminf(y[0], fminf(y[1], y[2]))), 0, FINE), y1 = (int)clampf(floorf(fmaxf(y[0], fmaxf(y[1], y[2]))), -1, FINE - 1);
    for (int j = y0; j <= y1; j++) {
        float lo = 1e9f, hi = -1e9f;
        for (int i = 0; i < 3; i++) {                   /* where its sides cross the row */
            const int k = (i + 1) % 3;
            const float a = y[i] - (float)j, b = y[k] - (float)j;
            if ((a > 0 && b > 0) || (a < 0 && b < 0)) continue;
            const float p = a == b ? x[i] : x[i] + (x[k] - x[i]) * a / (a - b), q = a == b ? x[k] : p;
            lo = fminf(lo, fminf(p, q));
            hi = fmaxf(hi, fmaxf(p, q));
        }
        const int from = (int)clampf(ceilf(lo), 0, FINE), to = (int)clampf(floorf(hi), -1, FINE - 1);
        if (to >= from) memset(&fine[(size_t)j * FINE + (size_t)from], 1, (size_t)(to - from + 1));
    }
}

/* How the sun falls on a slope, and how bare a steep one is */
static float lit(const world_t *w, float x, float y, float *steep) {
    const float d = LAND_M;                             /* smooth: over the edges of the land's triangles */
    const v3 n = unit(v3_of(world_ground(w, x - d, y) - world_ground(w, x + d, y), world_ground(w, x, y - d) - world_ground(w, x, y + d), 2 * d));
    *steep = clampf((0.93f - n.z) * 6, 0, 0.8f);
    return clampf(0.35f + 0.65f * fmaxf(0, dot(n, SUN)) / SUN.z, 0.4f, 1.5f);
}

static uint16_t mark_of(float track, float light) { return (uint16_t)((int)(255 * track) | (int)clampf(light * LIT, 0, 255) << 8); }

int ground_track(ground_t *g, const world_t *w) {
    uint8_t *track = calloc(TRACK, TRACK), *fine = calloc(FINE, FINE);
    float *slope = malloc(2 * (TRACK / 16 + 1) * (TRACK / 16 + 1) * sizeof *slope);
    if (!track || !fine || !slope) { free(track); free(fine); free(slope); return -1; }
    for (int i = 0; i < w->roads; i++) stamp(track, w->road[i].x, w->road[i].y, 3.2f);
    for (int i = 0; i < world_ways(w) && !w->roads; i++) {
        const gate_t *a = &w->gate[i], *b = &w->gate[(i + 1) % w->gates];
        const int steps = (int)(hypotf(b->c.x - a->c.x, b->c.y - a->c.y) * 4) + 1;
        for (int k = 0; k <= steps; k++) {
            float yaw;
            const v3 p = world_way(w, i, (float)k / (float)steps, &yaw);
            stamp(track, p.x, p.y, 2.3f);
        }
    }
    for (float y = -1; y < w->gate[0].c.y; y += 0.25f) stamp(track, 0, y, 2.3f);       /* and from the start */
    for (int i = 0; i < w->shadows; i++) shade(fine, &w->tri[i]);
    /* the light on the slopes, every sixteenth pixel, and between those */
    enum { S = TRACK / 16 + 1 };
    for (int y = 0; y < S; y++)
        for (int x = 0; x < S; x++) {
            float *s = &slope[2 * (y * S + x)];
            s[0] = lit(w, TRACK_X + 16 * TRACK_M * (float)x, TRACK_Y + 16 * TRACK_M * (float)y, &s[1]);
        }
    for (int y = 0; y < TRACK; y++)
        for (int x = 0; x < TRACK; x++) {
            const float *s = &slope[2 * (y / 16 * S + x / 16)], u = (float)(x % 16) / 16, v = (float)(y % 16) / 16;
            float at[2];
            for (int k = 0; k < 2; k++) at[k] = (s[k] * (1 - u) + s[2 + k] * u) * (1 - v) + (s[2 * S + k] * (1 - u) + s[2 * S + 2 + k] * u) * v;
            /* three by three pixels of the finer picture, the outer ones for half */
            int dark = 0;
            for (int j = -1; j <= 2; j++)
                for (int i = -1; i <= 2; i++) {
                    const int fx = 2 * x + i, fy = 2 * y + j;
                    if (fx >= 0 && fy >= 0 && fx < FINE && fy < FINE) dark += fine[(size_t)fy * FINE + (size_t)fx] * (i == 0 || i == 1 ? 2 : 1) * (j == 0 || j == 1 ? 2 : 1);
                }
            g->mark[y * TRACK + x] = mark_of(fmaxf((float)track[y * TRACK + x] / 255, at[1]), at[0] * (1 - 0.43f * (float)dark / 36));
        }
    for (int y = 0; y < TRACK / 4; y++)
        for (int x = 0; x < TRACK / 4; x++) {
            int bare = 0, light = 0;
            for (int k = 0; k < 16; k++) {
                const uint16_t m = g->mark[(4 * y + k / 4) * TRACK + 4 * x + k % 4];
                bare += m & 255;
                light += m >> 8;
            }
            g->mark[TRACK_FAR + y * (TRACK / 4) + x] = (uint16_t)(bare / 16 | light / 16 << 8);
        }
    for (int y = 0; y < WIDE; y++)
        for (int x = 0; x < WIDE; x++) {
            float steep;
            const float light = lit(w, LAND_X + ((float)x + 0.5f) * WIDE_M, LAND_Y + ((float)y + 0.5f) * WIDE_M, &steep);
            g->mark[TRACK_WIDE + y * WIDE + x] = mark_of(steep, light);
        }
    free(track);
    free(fine);
    free(slope);
    return 0;
}

void ground_free(ground_t *g) {
    free(g->grit); free(g->cloud); free(g->mark);
    memset(g, 0, sizeof *g);
}
