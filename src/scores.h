// SPDX-License-Identifier: AGPL-3.0-or-later
/* The best scores of a game, and their file: a line of text. */
#ifndef FS_SCORES_H
#define FS_SCORES_H
#include <stddef.h>

#define SCORES_TOP 5
#define SCORES_TEXT 96
typedef struct { int top[SCORES_TOP], place; } scores_t;        /* place: where the last one went, or -1 */

int scores_join(scores_t *s, int score);        /* 1: it is one of them */
int scores_pack(const scores_t *s, char *out, size_t n);
int scores_unpack(scores_t *s, const char *text);       /* 0, or -1 when it is none; s is then as it was */
#endif
