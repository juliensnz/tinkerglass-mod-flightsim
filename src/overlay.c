// SPDX-License-Identifier: AGPL-3.0-or-later
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "overlay.h"

int overlay_new(overlay_t *o, uint32_t *canvas) {
    memset(o, 0, sizeof *o);
    o->canvas = canvas;
    const size_t all = OVERLAY_W * OVERLAY_H;
    o->luma = calloc(all, 3);
    if (!o->luma) return -1;
    o->luma_left = o->luma + all;
    o->chroma = o->luma_left + all;
    o->chroma_left = o->chroma + all / 2;
    memset(canvas, 0, all * 4);
    return 0;
}

void overlay_free(overlay_t *o) {
    free(o->luma);
    memset(o, 0, sizeof *o);
}

void overlay_begin(overlay_t *o) {
    for (int i = 0; i < OVERLAY_ITEMS; i++) o->item[i].wanted = 0;
}

static void clear(overlay_t *o, const overlay_item_t *t) {
    for (int y = t->y; y < t->y + t->h; y++) memset(o->canvas + (size_t)y * OVERLAY_W + t->x, 0, (size_t)t->w * 4);
}

int overlay_want(overlay_t *o, int x, int y, int w, int h, const char *says) {
    w = (x + w + 1) & ~1; h = (y + h + 1) & ~1;
    x = x < 0 ? 0 : x & ~1; y = y < 0 ? 0 : y & ~1;
    w = (w > OVERLAY_W ? OVERLAY_W : w) - x; h = (h > OVERLAY_H ? OVERLAY_H : h) - y;
    if (w <= 0 || h <= 0 || !*says) return 0;
    overlay_item_t *free_one = NULL;
    for (int i = 0; i < OVERLAY_ITEMS; i++) {
        overlay_item_t *t = &o->item[i];
        if (!t->says[0]) { if (!free_one) free_one = t; continue; }
        if (t->x == x && t->y == y && t->w == w && t->h == h && !strncmp(t->says, says, sizeof t->says - 1)) { t->wanted = 1; return 0; }
        /* something else is, or was, in its place: that is over */
        if (t->x < x + w && x < t->x + t->w && t->y < y + h && y < t->y + t->h) { clear(o, t); t->says[0] = 0; if (!free_one) free_one = t; }
    }
    if (!free_one) return 0;
    *free_one = (overlay_item_t){ .x = x, .y = y, .w = w, .h = h, .wanted = 2 };
    snprintf(free_one->says, sizeof free_one->says, "%s", says);
    clear(o, free_one);
    return 1;
}

static int luma_of(uint32_t c) {
    return 16 + ((47 * (int)(c >> 16 & 255) + 157 * (int)(c >> 8 & 255) + 16 * (int)(c & 255) + 128) >> 8);
}

void overlay_drawn(overlay_t *o) {
    for (int i = 0; i < OVERLAY_ITEMS; i++) {
        overlay_item_t *t = &o->item[i];
        if (t->wanted != 2) continue;
        t->wanted = 1;
        for (int y = t->y; y < t->y + t->h; y++) {
            const size_t row = (size_t)y * OVERLAY_W;
            for (int x = t->x; x < t->x + t->w; x++) {
                const uint32_t c = o->canvas[row + (size_t)x];
                const int a = (int)(c >> 24);
                o->luma_left[row + (size_t)x] = (uint8_t)(255 - a);
                o->luma[row + (size_t)x] = a ? (uint8_t)((luma_of(c) * a + 127) / 255) : 0;
            }
        }
        for (int y = t->y; y < t->y + t->h; y += 2)
            for (int x = t->x; x < t->x + t->w; x += 2) {
                int all = 0, r = 0, g = 0, b = 0;
                for (int k = 0; k < 4; k++) {
                    const uint32_t c = o->canvas[(size_t)(y + k / 2) * OVERLAY_W + (size_t)(x + k % 2)];
                    const int a = (int)(c >> 24);
                    all += a; r += (int)(c >> 16 & 255) * a; g += (int)(c >> 8 & 255) * a; b += (int)(c & 255) * a;
                }
                const size_t at = (size_t)(y / 2) * OVERLAY_W + (size_t)x;
                const int a = (all + 2) / 4;
                o->chroma_left[at] = o->chroma_left[at + 1] = (uint8_t)(255 - a);
                if (!all) { o->chroma[at] = o->chroma[at + 1] = 0; continue; }
                r /= all; g /= all; b /= all;
                o->chroma[at] = (uint8_t)(((128 + ((-26 * r - 87 * g + 112 * b + 128) >> 8)) * a + 127) / 255);
                o->chroma[at + 1] = (uint8_t)(((128 + ((112 * r - 102 * g - 10 * b + 128) >> 8)) * a + 127) / 255);
            }
    }
}

void overlay_end(overlay_t *o) {
    for (int i = 0; i < OVERLAY_ITEMS; i++) {
        overlay_item_t *t = &o->item[i];
        if (t->says[0] && !t->wanted) { clear(o, t); t->says[0] = 0; }
    }
}

int overlay_on(const overlay_t *o, int y) {
    for (int i = 0; i < OVERLAY_ITEMS; i++) {
        const overlay_item_t *t = &o->item[i];
        if (t->says[0] && y >= t->y && y < t->y + t->h) return 1;
    }
    return 0;
}

static void lay(uint8_t *restrict row, const uint8_t *restrict adds, const uint8_t *restrict left, int n) {
    for (int i = 0; i < n; i++) {
        const uint16_t v = (uint16_t)(row[i] * left[i] + 128);
        row[i] = (uint8_t)(adds[i] + (uint8_t)((uint16_t)(v + (v >> 8)) >> 8));
    }
}

void overlay_luma(const overlay_t *o, int y, uint8_t *row) {
    const size_t at = (size_t)y * OVERLAY_W;
    for (int i = 0; i < OVERLAY_ITEMS; i++) {
        const overlay_item_t *t = &o->item[i];
        if (!t->says[0] || y < t->y || y >= t->y + t->h) continue;
        lay(row + t->x, o->luma + at + t->x, o->luma_left + at + t->x, t->w);
    }
}

void overlay_chroma(const overlay_t *o, int y, uint8_t *row) {
    const size_t at = (size_t)y * OVERLAY_W;
    for (int i = 0; i < OVERLAY_ITEMS; i++) {
        const overlay_item_t *t = &o->item[i];
        if (!t->says[0] || 2 * y < t->y || 2 * y >= t->y + t->h) continue;
        lay(row + t->x, o->chroma + at + t->x, o->chroma_left + at + t->x, t->w);
    }
}
