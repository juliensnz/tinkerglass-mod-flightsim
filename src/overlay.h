// SPDX-License-Identifier: AGPL-3.0-or-later
/* Text and cards over the picture. They are drawn on the toolkit's canvas, and only when what they say changes; what
 * the picture needs of them is kept in the frame's own format, ready to be laid over its rows. */
#ifndef FS_OVERLAY_H
#define FS_OVERLAY_H
#include <stdint.h>

#define OVERLAY_ITEMS 24
#define OVERLAY_W 1920
#define OVERLAY_H 1080

typedef struct {
    int x, y, w, h;
    char says[200];             /* what is drawn there; empty: free */
    int wanted;                 /* in the frame being made */
} overlay_item_t;

typedef struct {
    uint32_t *canvas;           /* 0xAARRGGBB, straight; not ours */
    uint8_t *luma, *luma_left;          /* what it adds, and how much of the picture it leaves, of 255 */
    uint8_t *chroma, *chroma_left;
    overlay_item_t item[OVERLAY_ITEMS];
} overlay_t;

int overlay_new(overlay_t *o, uint32_t *canvas);        /* 0, or -1 without memory */
void overlay_free(overlay_t *o);

/* A frame: begin, then for each item want it, and when that says 1 draw it into the (cleared) canvas there and call
 * drawn; end drops the items not wanted. An item's rectangle is made even, and must not overlap another's */
void overlay_begin(overlay_t *o);
int overlay_want(overlay_t *o, int x, int y, int w, int h, const char *says);
void overlay_drawn(overlay_t *o);
void overlay_end(overlay_t *o);

/* Is there anything on the row y of the luma, or of the chroma with it? */
int overlay_on(const overlay_t *o, int y);
/* Over one row of the frame: y of the luma, or of the chroma (half as many) */
void overlay_luma(const overlay_t *o, int y, uint8_t *row);
void overlay_chroma(const overlay_t *o, int y, uint8_t *row);
#endif
