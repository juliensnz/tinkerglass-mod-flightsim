// SPDX-License-Identifier: AGPL-3.0-or-later
#include <stdio.h>
#include <string.h>

#include "scores.h"

int scores_join(scores_t *s, int score) {
    int k = 0;
    while (k < SCORES_TOP && s->top[k] >= score) k++;
    s->place = k < SCORES_TOP && score > 0 ? k : -1;
    if (s->place < 0) return 0;
    memmove(&s->top[k + 1], &s->top[k], (size_t)(SCORES_TOP - 1 - k) * sizeof s->top[0]);
    s->top[k] = score;
    return 1;
}

int scores_pack(const scores_t *s, char *out, size_t n) {
    return snprintf(out, n, "scores %d %d %d %d %d\n", s->top[0], s->top[1], s->top[2], s->top[3], s->top[4]);
}

int scores_unpack(scores_t *s, const char *text) {
    int t[SCORES_TOP];
    if (sscanf(text, "scores %9d %9d %9d %9d %9d", &t[0], &t[1], &t[2], &t[3], &t[4]) != SCORES_TOP) return -1;
    for (int i = 0; i < SCORES_TOP; i++) if (t[i] < 0 || (i && t[i] > t[i - 1])) return -1;
    memcpy(s->top, t, sizeof t);
    return 0;
}
