// SPDX-License-Identifier: AGPL-3.0-or-later
#include <stdlib.h>

#include "land.h"

float noise(int x, int y, int seed) {
    uint32_t h = (uint32_t)x * 374761393u + (uint32_t)y * 668265263u + (uint32_t)seed * 1442695041u;
    h = (h ^ h >> 13) * 1274126177u;
    return (float)((h ^ h >> 16) & 0xffff) / 65535.0f;
}

float soft(float x, float y, int n, int seed) {
    const int i = (int)x, j = (int)y;
    float u = x - (float)i, v = y - (float)j;
    u = u * u * (3 - 2 * u);
    v = v * v * (3 - 2 * v);
    const int i1 = (i + 1) % n, j1 = (j + 1) % n;
    const float a = noise(i, j, seed) * (1 - u) + noise(i1, j, seed) * u;
    const float b = noise(i, j1, seed) * (1 - u) + noise(i1, j1, seed) * u;
    return a * (1 - v) + b * v;
}

static float smooth(float t) { t = clampf(t, 0, 1); return t * t * (3 - 2 * t); }

/* Rolling where one flies, higher around it, and mountains where the land ends */
static float wild(float x, float y, float hills, int seed) {
    const float u = x - LAND_X, v = y - LAND_Y, far = hypotf(x + 25, y - 30);
    const float near = 10 * (soft(u / 47, v / 47, 64, seed) - 0.5f) + 2.2f * (soft(u / 19, v / 19, 64, seed + 1) - 0.5f);
    const float mid = 26 * soft(u / 70, v / 70, 64, seed + 2) * smooth((far - 115) / 90);
    const float ring = (22 + 34 * soft(u / 60, v / 60, 64, seed + 3)) * smooth((far - 230) / 110);
    return hills * near + mid + ring;
}

static float off_plot(const plot_t *p, float x, float y) {
    const m3 m = m3_yaw(p->yaw);
    const v3 d = v3_of(x - p->x, y - p->y, 0);
    return hypotf(fmaxf(0, fabsf(dot(d, m.r)) - p->hx), fmaxf(0, fabsf(dot(d, m.f)) - p->hy));
}

#define FLAT 6.0f               /* metres: more than a square is long from corner to corner */
#define BLEND 11.0f             /* from there on back to what is around */

float *land_make(float hills, int seed, const plot_t *plot, int plots, const int *flat, float *at, int levels) {
    float *land = malloc(LAND_SIDE * LAND_SIDE * sizeof *land);
    if (!land) return NULL;
    const float zero = wild(0, 0, hills, seed);
    for (int l = 0; l < levels; l++) {
        float x = 0, y = 0;
        int n = 0;
        for (int i = 0; i < plots; i++) if (plot[i].level == l) { x += plot[i].x; y += plot[i].y; n++; }
        at[l] = n ? wild(x / (float)n, y / (float)n, hills, seed) - zero : 0;
    }
    for (int j = 0; j < LAND_SIDE; j++)
        for (int i = 0; i < LAND_SIDE; i++) {
            const float x = LAND_X + (float)i * LAND_M, y = LAND_Y + (float)j * LAND_M;
            float open = 1, sum = 0, all = 0;           /* open: how much of it no plot has a say in */
            for (int l = 0; l < levels; l++) {
                if (!flat[l]) continue;
                float d = FLAT + BLEND;
                for (int k = 0; k < plots; k++) if (plot[k].level == l) d = fminf(d, off_plot(&plot[k], x, y));
                const float w = 1 - smooth((d - FLAT) / BLEND);
                if (w <= 0) continue;
                open *= 1 - w;
                const float say = w / (d * d + 0.1f);   /* between two, the nearer one's is more */
                sum += at[l] * say;
                all += say;
            }
            const float free = open > 0 ? wild(x, y, hills, seed) - zero : 0;
            land[j * LAND_SIDE + i] = free * open + (all > 0 ? sum / all * (1 - open) : 0);
        }
    const float start = land_at(land, 0, 0);            /* it is at 0, whatever is near it */
    for (int i = 0; i < LAND_SIDE * LAND_SIDE; i++) land[i] -= start;
    for (int l = 0; l < levels; l++) at[l] -= start;
    /* what levelled nothing stands on the land as it came out */
    for (int l = 0; l < levels; l++)
        if (!flat[l]) for (int i = 0; i < plots; i++) if (plot[i].level == l) { at[l] = land_at(land, plot[i].x, plot[i].y); break; }
    return land;
}

float land_at(const float *land, float x, float y) {
    if (!land) return 0;
    const float u = clampf((x - LAND_X) / LAND_M, 0, LAND_N - 0.001f), v = clampf((y - LAND_Y) / LAND_M, 0, LAND_N - 0.001f);
    const int i = (int)u, j = (int)v;
    const float a = u - (float)i, b = v - (float)j, *h = &land[j * LAND_SIDE + i], far = h[LAND_SIDE + 1];
    return a > b ? h[0] + a * (h[1] - h[0]) + b * (far - h[1]) : h[0] + b * (h[LAND_SIDE] - h[0]) + a * (far - h[LAND_SIDE]);
}

v3 land_up(const float *land, float x, float y) {
    const float d = 1;
    if (!land) return v3_of(0, 0, 1);
    return unit(v3_of((land_at(land, x - d, y) - land_at(land, x + d, y)) / (2 * d), (land_at(land, x, y - d) - land_at(land, x, y + d)) / (2 * d), 1));
}

v3 land_shade(const float *land, v3 p, v3 sun) {
    const float sx = sun.x / sun.z, sy = sun.y / sun.z;
    float z = land_at(land, p.x, p.y);
    v3 q = v3_of(p.x - sx * (p.z - z), p.y - sy * (p.z - z), z);
    for (int i = 0; i < 6 && land; i++) {
        z = 0.5f * (z + land_at(land, q.x, q.y));
        q = v3_of(p.x - sx * (p.z - z), p.y - sy * (p.z - z), z);
    }
    q.z = land_at(land, q.x, q.y);
    return q;
}
