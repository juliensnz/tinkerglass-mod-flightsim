// SPDX-License-Identifier: AGPL-3.0-or-later
#include <stdlib.h>
#include <string.h>

#include "race.h"

#define EVERY 0.04f             /* seconds between two samples */
#define JUMP 4.0f               /* metres: a quad put back after a crash, not flown there */

/* The file: this, the samples, and a checksum of both. Little-endian, as every machine this runs on. A change of the
 * flight that makes old times worthless takes a new version */
typedef struct {
    char magic[4];
    uint32_t version, course, gates, samples;
    float top[RACE_TOP], split[RACE_GATES];
} head_t;
#define VERSION 1
_Static_assert(sizeof(sample_t) == 18 && sizeof(head_t) + 4 <= 256, "the file's layout");

#define FNV 2166136261u
static uint32_t fnv(const void *data, size_t n, uint32_t h) {
    const uint8_t *b = data;
    for (size_t i = 0; i < n; i++) h = (h ^ b[i]) * 16777619u;
    return h;
}

static int16_t small(float v) { return (int16_t)lrintf(clampf(v, -32767, 32767)); }
static v3 big(const int16_t a[3], float k) { return v3_of((float)a[0] * k, (float)a[1] * k, (float)a[2] * k); }

int race_new(race_t *r, const world_t *w) {
    memset(r, 0, sizeof *r);
    r->gates = w->gates;
    /* only what version 0.2 had of a gate counts for ones that are nothing more, so that its best laps still do */
    for (int i = 0; i < w->gates; i++) {
        const gate_t *g = &w->gate[i];
        const float four[4] = { g->c.x, g->c.y, g->c.z, g->yaw };
        r->course = fnv(four, sizeof four, i ? r->course : FNV);
        if (g->dive || g->w != GATE_W || g->h != GATE_H) r->course = fnv(g, sizeof *g, r->course);
    }
    if (w->sprint) r->course = fnv(&w->sprint, sizeof w->sprint, r->course);
    r->course = fnv(w->mover, (size_t)w->movers * sizeof *w->mover, r->course);
    r->best.at = malloc(RACE_SAMPLES * sizeof(sample_t));
    r->now.at = malloc(RACE_SAMPLES * sizeof(sample_t));
    if (r->best.at && r->now.at && w->gates <= RACE_GATES) return 0;
    race_free(r);
    return -1;
}

void race_free(race_t *r) {
    free(r->best.at);
    free(r->now.at);
    memset(r, 0, sizeof *r);
}

static void begin(race_t *r) {
    memset(r->now.split, 0, sizeof r->now.split);
    r->now.samples = r->full = 0;
}

static void sample(race_t *r, const sim_t *s) {
    if (r->full || s->lap < (float)r->now.samples * EVERY) return;
    if (r->now.samples == RACE_SAMPLES) { r->full = 1; return; }
    r->now.at[r->now.samples++] = (sample_t){
        { small(s->p.x * 100), small(s->p.y * 100), small(s->p.z * 100) },
        { small(s->m.r.x * 32767), small(s->m.r.y * 32767), small(s->m.r.z * 32767) },
        { small(s->m.f.x * 32767), small(s->m.f.y * 32767), small(s->m.f.z * 32767) },
    };
}

static int finish(race_t *r, float time) {
    int k = 0;
    while (k < RACE_TOP && r->top[k] > 0 && r->top[k] <= time) k++;
    r->record = k == 0;
    if (k == RACE_TOP) return 0;
    memmove(&r->top[k + 1], &r->top[k], (size_t)(RACE_TOP - 1 - k) * sizeof r->top[0]);
    r->top[k] = time;
    if (k == 0) {
        const lap_t old = r->best;
        if (r->full) r->now.samples = 0;
        r->best = r->now;
        r->now = old;
    }
    return 1;
}

int race_watch(race_t *r, const sim_t *s) {
    int joined = 0;
    const int gate = r->next, lap = s->laps > r->laps, went = s->next != r->next;
    r->next = s->next;
    if (lap && r->running) {
        r->has_gap = r->top[0] > 0;
        r->gap = s->last - r->top[0];
        r->time = s->last;
        joined = finish(r, s->last);
        r->lap_done = 1;
        r->passed++;
    } else if (s->running && went && gate > 0) {
        r->time = r->now.split[gate] = s->lap;
        r->has_gap = r->top[0] > 0;
        r->gap = s->lap - r->best.split[gate];
        r->lap_done = r->record = 0;
        r->passed++;
    }
    r->laps = s->laps;
    if (s->running && went && gate == 0) begin(r);      /* over the start line */
    r->running = s->running;
    if (s->running) sample(r, s);
    return joined;
}

int race_ghost(const race_t *r, float t, v3 *p, m3 *m) {
    const float at = t / EVERY;
    const int i = (int)at;
    if (t < 0 || i + 1 >= r->best.samples) return 0;
    const sample_t *a = &r->best.at[i], *b = a + 1;
    const v3 from = big(a->p, 0.01f), to = big(b->p, 0.01f);
    const float k = len(sub(to, from)) > JUMP ? 0 : at - (float)i, one = 1 / 32767.0f;
    *p = mad(from, sub(to, from), k);
    m->f = unit(add(mul(big(a->f, one), 1 - k), mul(big(b->f, one), k)));
    const v3 right = add(mul(big(a->r, one), 1 - k), mul(big(b->r, one), k));
    m->r = unit(sub(right, mul(m->f, dot(m->f, right))));
    m->u = cross(m->r, m->f);
    return 1;
}

size_t race_pack(const race_t *r, uint8_t **out) {
    const size_t body = sizeof(head_t) + (size_t)r->best.samples * sizeof(sample_t);
    uint8_t *b = malloc(body + 4);
    if (!b) return 0;
    head_t h = { { 'F', 'S', 'L', 'P' }, VERSION, r->course, (uint32_t)r->gates, (uint32_t)r->best.samples, { 0 }, { 0 } };
    memcpy(h.top, r->top, sizeof h.top);
    memcpy(h.split, r->best.split, sizeof h.split);
    memcpy(b, &h, sizeof h);
    memcpy(b + sizeof h, r->best.at, body - sizeof h);
    const uint32_t sum = fnv(b, body, FNV);
    memcpy(b + body, &sum, 4);
    *out = b;
    return body + 4;
}

int race_unpack(race_t *r, const uint8_t *b, size_t n) {
    head_t h;
    uint32_t sum;
    if (n < sizeof h + 4) return -1;
    memcpy(&h, b, sizeof h);
    memcpy(&sum, b + n - 4, 4);
    if (memcmp(h.magic, "FSLP", 4) || h.version != VERSION || h.course != r->course || h.gates != (uint32_t)r->gates ||
        h.samples > RACE_SAMPLES || n != sizeof h + h.samples * sizeof(sample_t) + 4 || sum != fnv(b, n - 4, FNV)) return -1;
    for (int i = 0; i < RACE_TOP; i++)
        if (!(h.top[i] >= 0 && h.top[i] < 1e5f) || (i && h.top[i] > 0 && !(h.top[i - 1] > 0 && h.top[i - 1] <= h.top[i]))) return -1;
    memcpy(r->top, h.top, sizeof h.top);
    memcpy(r->best.split, h.split, sizeof h.split);
    memcpy(r->best.at, b + sizeof h, h.samples * sizeof(sample_t));
    r->best.samples = (int)h.samples;
    return 0;
}
