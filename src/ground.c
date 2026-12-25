// SPDX-License-Identifier: AGPL-3.0-or-later
#include <stdlib.h>
#include <string.h>

#include "ground.h"

static float noise(int x, int y, int seed) {
    uint32_t h = (uint32_t)x * 374761393u + (uint32_t)y * 668265263u + (uint32_t)seed * 1442695041u;
    h = (h ^ h >> 13) * 1274126177u;
    return (float)((h ^ h >> 16) & 0xffff) / 65535.0f;
}

/* Smooth noise that repeats after n cells */
static float soft(float x, float y, int n, int seed) {
    const int i = (int)x, j = (int)y;
    float u = x - (float)i, v = y - (float)j;
    u = u * u * (3 - 2 * u);
    v = v * v * (3 - 2 * v);
    const int i1 = (i + 1) % n, j1 = (j + 1) % n;
    const float a = noise(i, j, seed) * (1 - u) + noise(i1, j, seed) * u;
    const float b = noise(i, j1, seed) * (1 - u) + noise(i1, j1, seed) * u;
    return a * (1 - v) + b * v;
}

static void stamp(uint8_t *track, float x, float y) {
    const float core = 0.9f, edge = 2.3f;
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
    g->track = calloc(TRACK * TRACK + TRACK * TRACK / 16, 1);
    if (!g->grit || !g->cloud || !g->track) { ground_free(g); return -1; }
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

void ground_track(ground_t *g, const world_t *w) {
    memset(g->track, 0, TRACK * TRACK);
    for (int i = 0; i < world_ways(w); i++) {
        const gate_t *a = &w->gate[i], *b = &w->gate[(i + 1) % w->gates];
        const int steps = (int)(hypotf(b->c.x - a->c.x, b->c.y - a->c.y) * 4) + 1;
        for (int k = 0; k <= steps; k++) {
            float yaw;
            const v3 p = world_way(w, i, (float)k / (float)steps, &yaw);
            stamp(g->track, p.x, p.y);
        }
    }
    for (float y = -1; y < w->gate[0].c.y; y += 0.25f) stamp(g->track, 0, y);       /* and from the start */
    for (int y = 0; y < TRACK / 4; y++)
        for (int x = 0; x < TRACK / 4; x++) {
            int sum = 0;
            for (int k = 0; k < 16; k++) sum += g->track[(4 * y + k / 4) * TRACK + 4 * x + k % 4];
            g->track[TRACK_FAR + y * (TRACK / 4) + x] = (uint8_t)(sum / 16);
        }
}

void ground_free(ground_t *g) {
    free(g->grit); free(g->cloud); free(g->track);
    memset(g, 0, sizeof *g);
}
