// SPDX-License-Identifier: AGPL-3.0-or-later
/* The picture is drawn in strips, each with its own small colour and depth buffer that stays in a core's cache, then
 * enlarged into the frame, in the frame's own format: there is no whole picture in colour anywhere. The threads take the strips one by one. The inner loops are written for the compiler's
 * vectorizer: no branches, no calls. */
#ifdef __aarch64__
#include <arm_neon.h>
#endif
#include <pthread.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

#include "ground.h"
#include "render.h"

#define STRIP 20                /* rows; a multiple of 4 */
#define WIDTH_MAX (RENDER_W / 2)
#define STRIPS_MAX (RENDER_H / 2 / STRIP + 1)
#define THREADS_MAX 8
#define NEAR 0.06f
#define FOG 0.0065f             /* 1/m */


typedef struct { float x[3], y[3], iz[3]; uint32_t rgb; int top, bottom, left, right, shadow; float near; } flat_t;
                                /* on the screen; iz: 1/depth; shadow: how much light it leaves, of 256, or 0: none */

typedef struct { float far; int group; } near_t;

/* The land is drawn in patches, the farther ones from fewer of its heights */
#define PATCH 8                 /* squares each way */
#define PATCHES (LAND_N / PATCH)
typedef struct { v3 c; float r; } ball_t;
/* One of its triangles, ready to draw: the rows from top to mid between the edges 0 and 1, from there to bottom between 0
 * and 2; an edge is x + by * the row, and the depth z + zx * the column + zy * the row */
typedef struct { int top, mid, bottom, left; float x[3], by[3], z, zx, zy; } slope_t;

/* What each strip has to draw: at[from[s]] up to at[from[s + 1]], in the order it was put */
typedef struct { int32_t *at; int cap, from[STRIPS_MAX + 1]; } bins_t;

struct render {
    ground_t ground;
    theme_t theme;
    int night;
    const float *land;          /* the world's, not ours */
    ball_t block[PATCHES * PATCHES];      /* around each */
    flat_t *flat;
    int flats, cap;
    slope_t *slope;
    int slopes;
    bins_t slope_in, flat_in;
    near_t *near;               /* the groups in view, by distance */
    int cap_near;
    /* the frame being drawn */
    camera_t cam;
    float focal;
    target_t out;
    int w, h, scale, strips;
    atomic_int strip;
    uint32_t *px;               /* the caller's own strip */
    float *depth;
    /* the threads */
    pthread_mutex_t mu;
    pthread_cond_t go, done;
    pthread_t thread[THREADS_MAX];
    int threads, busy, quit;
    unsigned frame;
};

static uint32_t rgb_of(v3 c) { return 0xff000000u | (uint32_t)c.x << 16 | (uint32_t)c.y << 8 | (uint32_t)c.z; }
static v3 mix(v3 a, v3 b, float t) { return add(mul(a, 1 - t), mul(b, t)); }

camera_t render_camera(v3 p, const m3 *b, float tilt, float hfov) {
    const float s = sinf(tilt), c = cosf(tilt);
    return (camera_t){ p, { b->r, add(mul(b->f, c), mul(b->u, s)), sub(mul(b->u, c), mul(b->f, s)) }, hfov };
}

/* ---- the world's triangles on the screen ---- */

static void put_flat(render_t *r, const v3 *a, const v3 *b, const v3 *c, uint32_t rgb, int shadow) {
    const v3 *v[3] = { a, b, c };
    flat_t *f = &r->flat[r->flats];
    float lo_x = 1e9f, hi_x = -1e9f, lo_y = 1e9f, hi_y = -1e9f;
    for (int i = 0; i < 3; i++) {
        f->iz[i] = 1 / v[i]->y;
        f->x[i] = (float)r->w * 0.5f + r->focal * v[i]->x * f->iz[i];
        f->y[i] = (float)r->h * 0.5f - r->focal * v[i]->z * f->iz[i];
        lo_x = fminf(lo_x, f->x[i]); hi_x = fmaxf(hi_x, f->x[i]);
        lo_y = fminf(lo_y, f->y[i]); hi_y = fmaxf(hi_y, f->y[i]);
    }
    if (hi_x < 0 || lo_x > (float)r->w || hi_y < 0 || lo_y > (float)r->h) return;
    f->rgb = rgb;
    f->shadow = shadow;
    f->top = (int)clampf(lo_y, 0, (float)r->h);
    f->bottom = (int)clampf(hi_y + 1, 0, (float)r->h);
    f->left = (int)clampf(lo_x, 0, (float)(r->w - 1));
    f->right = (int)clampf(hi_x, 0, (float)(r->w - 1));
    f->near = fmaxf(f->iz[0], fmaxf(f->iz[1], f->iz[2]));
    r->flats++;
}

static float clear_at(float far) { return 1 / (1 + far * FOG + far * far * FOG * FOG); }

static void put_seen(render_t *r, const tri_t *t, int next) {
    const m3 *m = &r->cam.m;
    const v3 to = sub(t->v[0], r->cam.p);
    if (dot(to, t->n) >= 0) return;                     /* seen from behind */
    v3 c[4];                                            /* right, depth, up */
    int in = 0;
    for (int k = 0; k < 3; k++) {
        const v3 d = sub(t->v[k], r->cam.p);
        c[k] = v3_of(dot(d, m->r), dot(d, m->f), dot(d, m->u));
        in += c[k].y > NEAR;
    }
    if (!in) return;
    const float clear = t->gate == STAR ? 1 : clear_at(len(to));
    uint32_t color = 0;
    int shadow = 0;
    if (t->gate == SHADOW) shadow = 255 - (int)(110 * clear);
    else {
        const int lit_up = next >= 0 && t->gate == next;                /* bright also against the light */
        const uint32_t of = lit_up ? 0xff7a08 : t->rgb;
        const v3 l = lit_up ? add(mul(t->light, 0.4f), v3_of(0.62f, 0.62f, 0.62f)) : t->light;
        const v3 lit = v3_of(fminf(255, (float)(of >> 16 & 255) * l.x), fminf(255, (float)(of >> 8 & 255) * l.y),
                             fminf(255, (float)(of & 255) * l.z));
        color = rgb_of(mix(r->theme.haze, lit, clear));
    }
    if (in == 3) { put_flat(r, &c[0], &c[1], &c[2], color, shadow); return; }
    v3 o[4];
    int n = 0;
    for (int k = 0; k < 3; k++) {
        const v3 a = c[k], b = c[(k + 1) % 3];
        if (a.y > NEAR) o[n++] = a;
        if ((a.y > NEAR) != (b.y > NEAR)) o[n++] = mad(a, sub(b, a), (NEAR - a.y) / (b.y - a.y));
    }
    put_flat(r, &o[0], &o[1], &o[2], color, shadow);
    if (n == 4) put_flat(r, &o[0], &o[2], &o[3], color, shadow);
}

static int nearer_first(const void *a, const void *b) {
    const near_t *p = a, *q = b;
    return p->far < q->far ? -1 : p->far > q->far ? 1 : p->group - q->group;
}

typedef struct { float x, z, kx, kz; } view_t;          /* the view's sides, as planes through the camera */
static int outside(const render_t *r, const view_t *v, v3 d, float ball) {
    const float x = fabsf(dot(d, r->cam.m.r)), y = dot(d, r->cam.m.f), z = fabsf(dot(d, r->cam.m.u));
    return y < -ball || (x - y * v->x) * v->kx > ball || (z - y * v->z) * v->kz > ball;
}

#define SLOPES 12000            /* more than are ever in view */

static void put_slope(render_t *r, const v3 *a, const v3 *b, const v3 *c) {
    const v3 *v[3] = { a, b, c };
    float x[3], y[3], iz[3];
    for (int i = 0; i < 3; i++) {
        iz[i] = 1 / v[i]->y;
        x[i] = (float)r->w * 0.5f + r->focal * v[i]->x * iz[i] - 0.5f;          /* the middle of a pixel is at a whole number */
        y[i] = (float)r->h * 0.5f - r->focal * v[i]->z * iz[i] - 0.5f;
    }
    if ((x[0] < 0 && x[1] < 0 && x[2] < 0) || (x[0] > (float)r->w && x[1] > (float)r->w && x[2] > (float)r->w)) return;
    int hi = 0, lo = 0;
    for (int i = 1; i < 3; i++) { if (y[i] < y[hi]) hi = i; if (y[i] >= y[lo]) lo = i; }
    const int m = 3 - hi - lo, top = (int)ceilf(clampf(y[hi], 0, (float)r->h)), bottom = (int)ceilf(clampf(y[lo], 0, (float)r->h));
    if (top >= bottom || hi == lo || r->slopes == SLOPES) return;
    const float area = (x[1] - x[0]) * (y[2] - y[0]) - (x[2] - x[0]) * (y[1] - y[0]);
    if (!(fabsf(area) > 1e-6f)) return;
    slope_t *s = &r->slope[r->slopes++];
    const int from[3] = { hi, hi, m }, to[3] = { lo, m, lo };       /* always downwards: the same for both triangles at an edge */
    for (int e = 0; e < 3; e++) {
        const float high = y[to[e]] - y[from[e]];
        s->by[e] = high > 0 ? (x[to[e]] - x[from[e]]) / high : 0;
        s->x[e] = x[from[e]] - s->by[e] * y[from[e]];
    }
    s->top = top;
    s->mid = (int)ceilf(clampf(y[m], 0, (float)r->h));
    s->bottom = bottom;
    s->left = (x[lo] - x[hi]) * (y[m] - y[hi]) < (x[m] - x[hi]) * (y[lo] - y[hi]);         /* edge 0 is on the left */
    const float one = 1 / area;
    s->zx = ((iz[1] - iz[0]) * (y[2] - y[0]) - (iz[2] - iz[0]) * (y[1] - y[0])) * one;
    s->zy = ((iz[2] - iz[0]) * (x[1] - x[0]) - (iz[1] - iz[0]) * (x[2] - x[0])) * one;
    s->z = iz[0] - x[0] * s->zx - y[0] * s->zy;
}

/* One triangle of the land, in the camera's axes: right, depth, up */
static void put_land(render_t *r, const v3 *a, const v3 *b, const v3 *c) {
    const v3 *v[3] = { a, b, c };
    const int in = (a->y > NEAR) + (b->y > NEAR) + (c->y > NEAR);
    if (!in || dot(cross(sub(*b, *a), sub(*c, *a)), *a) >= 0) return;       /* from below */
    if (in == 3) { put_slope(r, a, b, c); return; }
    v3 o[4];
    int n = 0;
    for (int k = 0; k < 3; k++) {
        const v3 p = *v[k], q = *v[(k + 1) % 3];
        if (p.y > NEAR) o[n++] = p;
        if ((p.y > NEAR) != (q.y > NEAR)) o[n++] = mad(p, sub(q, p), (NEAR - p.y) / (q.y - p.y));
    }
    put_slope(r, &o[0], &o[1], &o[2]);
    if (n == 4) put_slope(r, &o[0], &o[2], &o[3]);
}

static void see_land(render_t *r, const view_t *view) {
    const m3 *m = &r->cam.m;
    r->slopes = 0;
    for (int b = 0; b < PATCHES * PATCHES; b++) {
        const ball_t *o = &r->block[b];
        const v3 d = sub(o->c, r->cam.p);
        if (outside(r, view, d, o->r)) continue;
        const float far = len(d) - o->r;
        const int step = far < 32 ? 1 : far < 80 ? 2 : far < 170 ? 4 : 8, n = PATCH / step;
        const int i0 = b % PATCHES * PATCH, j0 = b / PATCHES * PATCH;
        v3 at[(PATCH + 1) * (PATCH + 1)];
        for (int j = 0; j <= n; j++)
            for (int i = 0; i <= n; i++) {
                const int x = i0 + i * step, y = j0 + j * step;
                const v3 p = v3_of(LAND_X + (float)x * LAND_M - r->cam.p.x, LAND_Y + (float)y * LAND_M - r->cam.p.y,
                                   (r->land ? r->land[y * LAND_SIDE + x] : 0) - r->cam.p.z);
                at[j * (PATCH + 1) + i] = v3_of(dot(p, m->r), dot(p, m->f), dot(p, m->u));
            }
        for (int j = 0; j < n; j++)
            for (int i = 0; i < n; i++) {
                const v3 *q = &at[j * (PATCH + 1) + i], *far_q = q + PATCH + 2;
                put_land(r, q, q + 1, far_q);
                put_land(r, q, far_q, q + PATCH + 1);
            }
        /* patches of different steps do not quite meet: an edge that hangs down closes the gap */
        const float deep = 0.35f * (float)step;
        const v3 down = v3_of(-deep * m->r.z, -deep * m->f.z, -deep * m->u.z);
        for (int k = 0; k < n; k++) {
            const v3 *side[4][2] = { { &at[k], &at[k + 1] }, { &at[n * (PATCH + 1) + k + 1], &at[n * (PATCH + 1) + k] },
                                     { &at[(k + 1) * (PATCH + 1)], &at[k * (PATCH + 1)] }, { &at[k * (PATCH + 1) + n], &at[(k + 1) * (PATCH + 1) + n] } };
            for (int s = 0; s < 4; s++) {
                const v3 *a = side[s][0], *c = side[s][1], al = add(*a, down), cl = add(*c, down);
                put_land(r, &al, &cl, c);
                put_land(r, &al, c, a);
            }
        }
    }
}

/* Which of n things that go from the row *top to before *bottom each strip has */
static int sort_out(bins_t *b, const int *top, const int *bottom, size_t each, int n, int strips) {
    int32_t many[STRIPS_MAX + 1] = { 0 }, all = 0;
    for (int pass = 0; pass < 2; pass++) {
        for (int i = 0; i < n; i++) {
            const int t = *(const int *)(const void *)((const char *)top + (size_t)i * each), e = *(const int *)(const void *)((const char *)bottom + (size_t)i * each);
            if (e <= t) continue;
            /* a strip also draws the first row of the next one */
            const int last = (e - 1) / STRIP;
            for (int s = t && t % STRIP == 0 ? t / STRIP - 1 : t / STRIP; s <= last && s < strips; s++) {
                if (pass) b->at[many[s]++] = i; else many[s]++;
            }
        }
        if (pass) break;
        for (int s = 0; s < strips; s++) { b->from[s] = all; all += many[s]; many[s] = b->from[s]; }
        b->from[strips] = all;
        if (b->cap < all) {
            int32_t *at = realloc(b->at, (size_t)(2 * all) * sizeof *at);
            if (!at) return -1;
            b->at = at;
            b->cap = 2 * all;
        }
    }
    return 0;
}

static int project(render_t *r, const world_t *w, int next, const tri_t *more, int mores) {
    const int all = 2 * (w->tris + mores);          /* a triangle cut at the near plane becomes two */
    if (r->cap < all) {
        flat_t *n = realloc(r->flat, (size_t)all * sizeof *n);
        if (!n) return -1;
        r->flat = n;
        r->cap = all;
    }
    if (r->cap_near < w->groups) {
        near_t *n = realloc(r->near, (size_t)w->groups * sizeof *n);
        if (!n) return -1;
        r->near = n;
        r->cap_near = w->groups;
    }
    r->flats = 0;
    const float half = (float)r->w * 0.5f / r->focal, up = (float)r->h * 0.5f / r->focal;
    const view_t view = { half, up, 1 / sqrtf(1 + half * half), 1 / sqrtf(1 + up * up) };
    see_land(r, &view);
    near_t *near = r->near;
    int nears = 0;
    for (int g = 0; g < w->groups; g++) {
        const group_t *o = &w->group[g];
        const v3 d = sub(o->c, r->cam.p);
        /* the shadows are in the ground already */
        if (o->first < w->shadows || outside(r, &view, d, o->r) || dot(d, d) > (o->seen + o->r) * (o->seen + o->r)) continue;
        near[nears++] = (near_t){ o->r > 150 ? 1e9f : dot(d, d), g };        /* the stars are around everything */
    }
    /* what darkens the ground goes before what stands on it; that from near to far, so that what is hidden is passed
     * over (fill) */
    for (int i = 0; i < mores; i++) if (more[i].gate == SHADOW) put_seen(r, &more[i], next);
    for (int i = 0; i < mores; i++) if (more[i].gate != SHADOW) put_seen(r, &more[i], next);
    qsort(near, (size_t)nears, sizeof *near, nearer_first);
    for (int k = 0; k < nears; k++) {
        const group_t *o = &w->group[near[k].group];
        for (int i = o->first; i < o->first + o->count; i++) put_seen(r, &w->tri[i], next);
    }
    return sort_out(&r->slope_in, &r->slope[0].top, &r->slope[0].bottom, sizeof(slope_t), r->slopes, r->strips) ||
           sort_out(&r->flat_in, &r->flat[0].top, &r->flat[0].bottom, sizeof(flat_t), r->flats, r->strips);
}

/* ---- one strip ---- */

#define FAR 3000.0f             /* where the ground ends: all haze long before, and still fine as an int */

static uint32_t between(uint32_t a, uint32_t b) { return (a & b) + ((a ^ b) >> 1 & 0x7f7f7f7f); }

/* Pixels are looked up between two loops that the compiler can vectorize: where, then what, then its colour */
static void sky(const render_t *r, uint32_t *restrict px, int from, int to, v3 d, v3 dx) {
    int32_t at[WIDTH_MAX];
    float cloud[WIDTH_MAX];
    const v3 haze = r->theme.haze, zenith = r->theme.zenith;
    /* the clouds, and the light around the sun or the moon */
    const v3 white = r->night ? v3_of(44, 54, 86) : v3_of(252, 252, 253), shine = r->night ? v3_of(200, 212, 235) : v3_of(255, 238, 190);
    const float thick = r->night ? 0.12f : 0.55f, wide = r->night ? 0.16f : 0.33f;
    if (from >= to) return;
    for (int x = from; x < to; x++) {
        const float k = (float)x, vz = d.z + k * dx.z, high = 165 / (vz > 0.02f ? vz : 0.02f);
        const int u = (int)((d.x + k * dx.x) * high + 65536.0f), v = (int)((d.y + k * dx.y) * high + 65536.0f);
        at[x] = (v & (CLOUD - 1)) * CLOUD + (u & (CLOUD - 1));
    }
    for (int x = from; x < to; x++) cloud[x] = r->ground.cloud[at[x]];
    for (int x = from; x < to; x++) {
        const float k = (float)x, vx = d.x + k * dx.x, vy = d.y + k * dx.y, vz = d.z + k * dx.z;
        const float one = 1 / sqrtf(vx * vx + vy * vy + vz * vz), up = vz * one;
        float t = up * 1.9f;
        t = t < 0 ? 0 : t > 1 ? 1 : t;
        t = t * (2 - t);
        float c = (cloud[x] - 122) * (1 / 62.0f), low = up * 5 - 0.35f, sun = (vx * SUN.x + vy * SUN.y + vz * SUN.z) * one;
        c = c < 0 ? 0 : c > 1 ? 1 : c;
        low = low < 0 ? 0 : low > 1 ? 1 : low;
        c = c * (2 - c) * low * 0.92f;
        const float grey = (cloud[x] > 165 ? cloud[x] - 165 : 0) * thick;       /* where they are thick */
        sun = sun < 0 ? 0 : sun;
        sun *= sun; sun *= sun; sun *= sun; sun *= sun;                         /* ^16: a wide glow */
        float disc = sun; disc *= disc; disc *= disc; disc *= disc; disc *= disc; disc *= disc;
        const float glow = sun * wide + disc * 0.9f;                           /* ^512: the sun itself */
        float R = haze.x + (zenith.x - haze.x) * t, G = haze.y + (zenith.y - haze.y) * t, B = haze.z + (zenith.z - haze.z) * t;
        R += (white.x - grey - R) * c; G += (white.y - grey - G) * c; B += (white.z - grey * 0.8f - B) * c;
        R += shine.x * glow; G += shine.y * glow; B += shine.z * glow;
        R = R > 255 ? 255 : R; G = G > 255 ? 255 : G; B = B > 255 ? 255 : B;
        px[x] = 0xff000000u | (uint32_t)(int)R << 16 | (uint32_t)(int)G << 8 | (uint32_t)(int)B;
    }
}

/* The ground iz (1/depth) away along each pixel's ray: grass in patches that fade to their mean before they get smaller
 * than the pixels, the trodden track, the light and the shadows */
#define FINE_FAR 9.0f          /* nearer than this the marks are looked at between their pixels too */
static void lawn(const render_t *r, uint32_t *restrict px, const float *restrict iz, int from, int to, v3 d, v3 dx) {
    int32_t at[2][WIDTH_MAX];
    float far[WIDTH_MAX], patch[WIDTH_MAX], bare[WIDTH_MAX], light[WIDTH_MAX], mx[WIDTH_MAX], my[WIDTH_MAX];
    const v3 cam = r->cam.p, haze = r->theme.haze, grass = r->theme.grass, soil = r->theme.dirt;
    if (from >= to) return;
    for (int x = from; x < to; x++) {
        const float k = (float)x;
        const float vx = d.x + k * dx.x, vy = d.y + k * dx.y, t = 1 / (iz[x] > 1 / FAR ? iz[x] : 1 / FAR);
        const float gx = cam.x + t * vx, gy = cam.y + t * vy;
        far[x] = t * (1.0f + 0.35f * (vx * vx + vy * vy));      /* near enough for shading */
        /* the offsets: an int cuts off downwards only above 0 */
        const int cx = (int)(gx * 6 + 262144.0f), cy = (int)(gy * 6 + 262144.0f);
        at[0][x] = (cy & (CLOUD - 1)) * CLOUD + (cx & (CLOUD - 1));
        const float tx = (gx - TRACK_X) * (1 / TRACK_M), ty = (gy - TRACK_Y) * (1 / TRACK_M);
        const float ix = tx < 1 ? 1 : tx > TRACK - 2 ? TRACK - 2 : tx, iy = ty < 1 ? 1 : ty > TRACK - 2 ? TRACK - 2 : ty;
        const int near = (int)iy * TRACK + (int)ix, small = TRACK_FAR + ((int)iy >> 2) * (TRACK / 4) + ((int)ix >> 2);
        float wx = (gx - LAND_X) * (1 / WIDE_M), wy = (gy - LAND_Y) * (1 / WIDE_M);
        wx = wx < 0 ? 0 : wx > WIDE - 1 ? WIDE - 1 : wx;
        wy = wy < 0 ? 0 : wy > WIDE - 1 ? WIDE - 1 : wy;
        const int wide = TRACK_WIDE + (int)wy * WIDE + (int)wx, in = far[x] < 30 ? near : small;
        at[1][x] = tx == ix && ty == iy ? in : wide;
        mx[x] = tx;
        my[x] = ty;
    }
    for (int x = from; x < to; x++) {
        const uint16_t *m = &r->ground.mark[at[1][x]];
        patch[x] = r->ground.cloud[at[0][x]];
        if (far[x] < FINE_FAR && at[1][x] < TRACK_FAR) {
            const float u = mx[x] - 0.5f, v = my[x] - 0.5f;
            const int i = (int)u, j = (int)v;
            const uint32_t fx = (uint32_t)((u - (float)i) * 256), fy = (uint32_t)((v - (float)j) * 256);
            m = &r->ground.mark[j * TRACK + i];
            /* both bytes at once, each with room above it */
#define WIDER(a) (((uint32_t)(a) & 255) | ((uint32_t)(a) & 0xff00) << 8)
            const uint32_t top = (WIDER(m[0]) * (256 - fx) + WIDER(m[1]) * fx) >> 8 & 0xff00ff;
            const uint32_t low = (WIDER(m[TRACK]) * (256 - fx) + WIDER(m[TRACK + 1]) * fx) >> 8 & 0xff00ff;
            const uint32_t all = (top * (256 - fy) + low * fy) >> 8;
            bare[x] = (float)(all & 255);
            light[x] = (float)(all >> 16 & 255);
        } else {
            bare[x] = (float)(*m & 255);
            light[x] = (float)(*m >> 8);
        }
    }
    for (int x = from; x < to; x++) {
        const float f = far[x], m = 1 - f * 0.008f, wide = (patch[x] - 124) * (m > 0 ? m : 0);
        float dirt = bare[x] * (1 / 255.0f) + wide * 0.004f * (bare[x] > 0 ? 1.0f : 0.0f);
        dirt = dirt < 0 ? 0 : dirt > 1 ? 1 : dirt;
        dirt *= 0.85f;
        const float shade = (1 + wide * 0.0030f) * light[x] * (1.0f / LIT), dry = wide * 0.22f;    /* patches: also yellower */
        float R = (grass.x + dry + (soil.x - grass.x - dry) * dirt) * shade;
        float G = (grass.y + (soil.y - grass.y) * dirt) * shade, B = (grass.z + (soil.z - grass.z) * dirt) * shade;
        /* room for what grain adds and takes */
        R = R < 27 ? 27 : R > 228 ? 228 : R; G = G < 27 ? 27 : G > 228 ? 228 : G; B = B < 27 ? 27 : B > 228 ? 228 : B;
        const float ff = f * FOG, clear = 1 / (1 + ff + ff * ff);
        px[x] = 0xff000000u | (uint32_t)(int)(haze.x + (R - haze.x) * clear) << 16 |
                (uint32_t)(int)(haze.y + (G - haze.y) * clear) << 8 | (uint32_t)(int)(haze.z + (B - haze.z) * clear);
    }
}

/* The rays of a row: the first pixel's, and what each further one adds */
static v3 rays(const render_t *r, int y, v3 *dx) {
    const m3 *m = &r->cam.m;
    const float up = ((float)r->h * 0.5f - (float)y - 0.5f) / r->focal, step = 1 / r->focal;
    *dx = mul(m->r, step);
    return add(add(m->f, mul(m->u, up)), mul(*dx, 0.5f - (float)r->w * 0.5f));
}

/* The backdrop is made from every fourth pixel of every fourth row, soft as it is, and the means in between. That
 * comes after the things that stand before it, and is left out where they cover it: their pixels have COVERED in their
 * depth */
#define COVERED 2u              /* bits of a depth: too small to matter to it */
#define DARKENED 1u
#define KNOTS (WIDTH_MAX / 4 + 1)
#define KNOT_ROWS (STRIP / 4 + 2)
typedef struct { float iz[KNOT_ROWS][KNOTS]; uint32_t px[KNOT_ROWS][KNOTS]; uint8_t open[KNOT_ROWS][KNOTS + 3]; } knots_t;

/* The knots of a row where any block around them is open */
static void shade_knots(const render_t *r, uint32_t *px, const float *iz, const uint8_t *above, const uint8_t *below, v3 d, v3 dx) {
    const int n = r->w / 4 + 1;
#define WANTED(x) (above[x] | below[x] | ((x) ? above[(x) - 1] | below[(x) - 1] : 0))
    for (int x = 0; x < n;) {
        if (!WANTED(x)) { x++; continue; }
        const int first = x, land = iz[x] > 0;
        while (x < n && (iz[x] > 0) == land && WANTED(x)) x++;
        if (land) lawn(r, px, iz, first, x, d, dx); else sky(r, px, first, x, d, dx);
    }
}

/* The blades of grass and grains of earth close by, two pixels wide and two rows high */
#define GRIT_FAR 7.0f
static void grain(const render_t *r, int y, int rows, uint32_t *restrict px, const float *restrict depth) {
    int32_t at[WIDTH_MAX / 2], much[WIDTH_MAX / 2];
    int from = 0, to = r->w / 2;
    const uint32_t *tags = (const uint32_t *)(const void *)depth;
#define FAR_OFF(x) (depth[2 * (x)] <= 1 / GRIT_FAR || tags[2 * (x)] & tags[2 * (x) + 1] & COVERED)
    while (from < to && FAR_OFF(from)) from++;
    while (from < to && FAR_OFF(to - 1)) to--;
    if (from >= to) return;
    v3 dx;
    const v3 d = rays(r, y, &dx), cam = r->cam.p;
    dx = mul(dx, 2);
    for (int x = from; x < to; x++) {
        const float k = (float)x, iz = depth[2 * x], t = 1 / (iz > 1 / GRIT_FAR ? iz : 1 / GRIT_FAR);
        const int gx = (int)((cam.x + t * (d.x + k * dx.x)) * 28 + 262144.0f), gy = (int)((cam.y + t * (d.y + k * dx.y)) * 28 + 262144.0f);
        at[x] = (gy & (GRIT - 1)) * GRIT + (gx & (GRIT - 1));
        much[x] = (int)((1 - t * (1 / GRIT_FAR)) * 52);
    }
    for (int x = from; x < to; x++) {
        const int by = ((int)r->ground.grit[at[x]] - 127) * much[x] >> 8;
        at[x] = by * 0x010101;
    }
    /* all three channels at once: near ground lies between 26 and 229 in each, and by is at most 26 either way */
    const uint32_t *restrict tag = (const uint32_t *)(const void *)depth;
    const float nearest = 1 / GRIT_FAR;
    uint32_t limit;
    memcpy(&limit, &nearest, 4);
    for (int k = 0; k < rows; k++, px += r->w, tag += r->w)
        for (int x = from; x < to; x++) {
            /* the row below may see less of the ground. All ones where it is this near: positive floats compare as ints */
            const uint32_t a = tag[2 * x], b = tag[2 * x + 1], near = (uint32_t)((int32_t)(limit - a) >> 31);
            px[2 * x] += (uint32_t)at[x] & near & ((a >> 1 & 1) - 1);
            px[2 * x + 1] += (uint32_t)at[x] & near & ((b >> 1 & 1) - 1);
        }
}

/* What the land leaves in the knots, before anything stands before it */
static void tie(const render_t *r, const float *depth, int rows, knots_t *k) {
    for (int j = 0; j <= (rows + 3) / 4; j++) {
        const float *d = depth + (size_t)(4 * j < rows ? 4 * j : rows - 1) * (size_t)r->w;
        for (int i = 0; i < r->w / 4; i++) k->iz[j][i] = d[4 * i];
        k->iz[j][r->w / 4] = d[r->w - 1];
    }
}

/* Of the four by four pixels of each block of a band: all covered, some, or none? */
enum { SHUT, PARTLY, OPEN };
static void find_open(const uint32_t *restrict tag, int rows, int w, uint8_t *restrict open) {
    int x = 0;
#ifdef __aarch64__
    const uint32x4_t bit = vdupq_n_u32(COVERED);
    for (; x + 16 <= w; x += 16) {
        uint32x4_t all[4], any[4];
        for (int c = 0; c < 4; c++) all[c] = any[c] = vld1q_u32(tag + x + 4 * c);
        for (int y = 1; y < rows; y++)
            for (int c = 0; c < 4; c++) {
                const uint32x4_t t = vld1q_u32(tag + (size_t)y * (size_t)w + x + 4 * c);
                all[c] = vandq_u32(all[c], t);
                any[c] = vorrq_u32(any[c], t);
            }
        for (int c = 0; c < 4; c++) { all[c] = vandq_u32(all[c], bit); any[c] = vandq_u32(any[c], bit); }
        const uint32x4_t least = vpminq_u32(vpminq_u32(all[0], all[1]), vpminq_u32(all[2], all[3]));
        const uint32x4_t most = vpmaxq_u32(vpmaxq_u32(any[0], any[1]), vpmaxq_u32(any[2], any[3]));
        const uint32x4_t v = vaddq_u32(vandq_u32(vceqzq_u32(least), vdupq_n_u32(1)), vandq_u32(vceqzq_u32(most), vdupq_n_u32(1)));
        const uint16x4_t o = vmovn_u32(v);
        vst1_lane_u32((uint32_t *)(void *)(open + x / 4), vreinterpret_u32_u8(vmovn_u16(vcombine_u16(o, o))), 0);
    }
#endif
    for (; x < w; x += 4) {
        uint32_t all = ~0u, any = 0;
        for (int y = 0; y < rows; y++) for (int i = 0; i < 4; i++) { const uint32_t t = tag[(size_t)y * (size_t)w + (size_t)(x + i)]; all &= t; any |= t; }
        open[x / 4] = all & COVERED ? SHUT : any & COVERED ? PARTLY : OPEN;
    }
    open[w / 4] = SHUT;
}

/* Is there an edge between these four: of the land before the sky, or of a hill before a farther one? */
static int edge(float a, float b, float c, float d) {
    const float least = fminf(fminf(a, b), fminf(c, d)), most = fmaxf(fmaxf(a, b), fmaxf(c, d));
    return most > 2 * least && most > 1 / 250.0f;
}

/* One block between four knots, by hand: along an edge each pixel has the colour of the one that is as far away */
static void block(uint32_t *px, const float *depth, int w, int rows, const uint32_t of[4], const float iz[4]) {
    const int sharp = edge(iz[0], iz[1], iz[2], iz[3]);
    for (int y = 0; y < rows; y++) {
        const uint32_t *t = (const uint32_t *)(const void *)(depth + y * w);
        const uint32_t l1 = between(of[0], of[2]), r1 = between(of[1], of[3]);
        const uint32_t l = y == 0 ? of[0] : y == 1 ? between(of[0], l1) : y == 2 ? l1 : between(l1, of[2]);
        const uint32_t q = y == 0 ? of[1] : y == 1 ? between(of[1], r1) : y == 2 ? r1 : between(r1, of[3]), m = between(l, q);
        const uint32_t soft4[4] = { l, between(l, m), m, between(m, q) };
        for (int x = 0; x < 4; x++) {
            if (t[x] & COVERED) continue;
            int best = 0;
            if (sharp) for (int c = 1; c < 4; c++) best = fabsf(iz[c] - depth[y * w + x]) < fabsf(iz[best] - depth[y * w + x]) ? c : best;
            px[y * w + x] = sharp ? of[best] : soft4[x];
        }
    }
}

/* The rows y0 to y1 of the backdrop */
/* clear: nothing covers any of it */
static void backdrops(const render_t *r, uint32_t *px, const float *depth, knots_t *k, int clear, int y0, int y1) {
    static const uint8_t none[KNOTS + 3];
    const int w = r->w, rows = y1 - y0, bands = (rows + 3) / 4, alone = rows % 4 == 1;     /* alone: a last row that is one of knots itself */
    for (int j = 0; j < bands; j++) {
        const int h = rows - 4 * j < 4 ? rows - 4 * j : 4;
        if (clear) { memset(k->open[j], OPEN, (size_t)w / 4); k->open[j][w / 4] = SHUT; }
        else find_open((const uint32_t *)(const void *)depth + (size_t)(4 * j) * (size_t)w, h, w, k->open[j]);
    }
    for (int j = 0; j <= bands - alone; j++) {
        v3 dx;
        const int y = 4 * j < rows ? 4 * j : rows - 1;
        const v3 d = rays(r, y0 + y, &dx);
        shade_knots(r, k->px[j], k->iz[j], j ? k->open[j - 1] : none, j < bands ? k->open[j] : none, d, mul(dx, 4));
    }
    for (int j = 0; j < bands; j++) {
        const uint8_t *open = k->open[j];
        const int next = j + 1 - (alone && j == bands - 1);
        const uint32_t *a = k->px[j], *b = k->px[next];
        const float *ia = k->iz[j], *ib = k->iz[next];
        const int h = rows - 4 * j < 4 ? rows - 4 * j : 4;
        uint32_t *row = px + (size_t)(4 * j) * (size_t)w;
        const float *deep = depth + (size_t)(4 * j) * (size_t)w;
        int i = 0;
#ifdef __aarch64__
        const uint32x4_t bit = vdupq_n_u32(COVERED);
        for (; i + 4 <= w / 4; i += 4) {
            uint32_t any;
            memcpy(&any, open + i, 4);
            if (!any) continue;
            /* an edge in one of the four blocks: by hand */
            const float32x4_t p = vld1q_f32(ia + i), q = vld1q_f32(ia + i + 1), s = vld1q_f32(ib + i), t = vld1q_f32(ib + i + 1);
            const float32x4_t least = vminq_f32(vminq_f32(p, q), vminq_f32(s, t)), most = vmaxq_f32(vmaxq_f32(p, q), vmaxq_f32(s, t));
            const uint32x4_t sharp = vandq_u32(vcgtq_f32(most, vaddq_f32(least, least)), vcgtq_f32(most, vdupq_n_f32(1 / 250.0f)));
            if (vmaxvq_u32(sharp)) {
                for (int c = i; c < i + 4; c++)
                    if (open[c]) block(row + 4 * c, deep + 4 * c, w, h, (const uint32_t[4]){ a[c], a[c + 1], b[c], b[c + 1] }, (const float[4]){ ia[c], ia[c + 1], ib[c], ib[c + 1] });
                continue;
            }
            /* vhadd is between, of each byte */
            const uint8x16_t a0 = vreinterpretq_u8_u32(vld1q_u32(a + i)), a4 = vreinterpretq_u8_u32(vld1q_u32(a + i + 1));
            const uint8x16_t b0 = vreinterpretq_u8_u32(vld1q_u32(b + i)), b4 = vreinterpretq_u8_u32(vld1q_u32(b + i + 1));
            const uint8x16_t l2 = vhaddq_u8(a0, b0), r2 = vhaddq_u8(a4, b4);
            const uint8x16_t left[4] = { a0, vhaddq_u8(a0, l2), l2, vhaddq_u8(l2, b0) }, right[4] = { a4, vhaddq_u8(a4, r2), r2, vhaddq_u8(r2, b4) };
            for (int y = 0; y < h; y++) {
                const uint8x16_t m = vhaddq_u8(left[y], right[y]);
                const uint32x4x4_t v = { { vreinterpretq_u32_u8(left[y]), vreinterpretq_u32_u8(vhaddq_u8(left[y], m)), vreinterpretq_u32_u8(m), vreinterpretq_u32_u8(vhaddq_u8(m, right[y])) } };
                if (any == OPEN * 0x01010101u) { vst4q_u32(row + (size_t)y * (size_t)w + 4 * i, v); continue; }
                const uint32x4x2_t e = vzipq_u32(v.val[0], v.val[2]), o = vzipq_u32(v.val[1], v.val[3]);
                const uint32x4x2_t f = vzipq_u32(e.val[0], o.val[0]), g = vzipq_u32(e.val[1], o.val[1]);
                const uint32x4_t line[4] = { f.val[0], f.val[1], g.val[0], g.val[1] };
                uint32_t *to = row + (size_t)y * (size_t)w + 4 * i;
                const uint32_t *tag = (const uint32_t *)(const void *)(deep + (size_t)y * (size_t)w + 4 * i);
                for (int c = 0; c < 4; c++) vst1q_u32(to + 4 * c, vbslq_u32(vtstq_u32(vld1q_u32(tag + 4 * c), bit), vld1q_u32(to + 4 * c), line[c]));
            }
        }
#endif
        for (; i < w / 4; i++)
            if (open[i]) block(row + 4 * i, deep + 4 * i, w, h, (const uint32_t[4]){ a[i], a[i + 1], b[i], b[i + 1] }, (const float[4]){ ia[i], ia[i + 1], ib[i], ib[i + 1] });
    }
    for (int y = 0; y < rows; y += 2) grain(r, y0 + y, y + 1 < rows ? 2 : 1, px + (size_t)y * (size_t)w, depth + (size_t)y * (size_t)w);
}

/* How far the land is, nothing else, in the even rows (rows_between): its colours come later */
static void sink(const slope_t *s, int y0, int y1, int w, float *restrict depth) {
#ifdef __aarch64__
    static const float ramp[4] = { 0, 1, 2, 3 };
    const float32x4_t ramps = vmulq_n_f32(vld1q_f32(ramp), s->zx), four = vdupq_n_f32(4 * s->zx);
#endif
    const float wide = (float)w;
    const int from = s->top > y0 ? s->top : y0, to = s->bottom < y1 ? s->bottom : y1;
    for (int y = from + (from & 1); y < to; y += 2) {
        const float yc = (float)y;
        const int e = y < s->mid ? 1 : 2;
        const float p = s->x[0] + s->by[0] * yc, q = s->x[e] + s->by[e] * yc, lo = s->left ? p : q, hi = s->left ? q : p;
        int x = (int)ceilf(lo > 0 ? lo : 0);
        const int end = (int)ceilf(hi < wide ? hi : wide);
        if (x >= end) continue;
        float *d = depth + (size_t)(y - y0) * (size_t)w;
        float z = s->z + s->zx * (float)x + s->zy * yc;
#ifdef __aarch64__
        float32x4_t zs = vaddq_f32(vdupq_n_f32(z), ramps);
        for (; x + 4 <= end; x += 4) {
            vst1q_f32(d + x, vmaxq_f32(vld1q_f32(d + x), zs));
            zs = vaddq_f32(zs, four);
        }
        z = vgetq_lane_f32(zs, 0);
#endif
        for (; x < end; x++, z += s->zx) d[x] = z > d[x] ? z : d[x];
    }
}

/* Sixteen pixels at a time: passed over where all that is there already is nearer, and only written where all of it is
 * farther. By hand, as the compiler's loop spends most of its time waiting for its own results on these cores */
static void fill(uint32_t *restrict px, float *restrict depth, int n, float iz, float step, uint32_t rgb) {
    int i = 0;
#ifdef __aarch64__
    static const float ramp[4] = { 0, 1, 2, 3 };
    const float32x4_t first = vfmaq_n_f32(vdupq_n_f32(iz), vld1q_f32(ramp), step);
    const uint32x4_t color = vdupq_n_u32(rgb), tag = vdupq_n_u32(COVERED);
#define TAGGED(z) vreinterpretq_f32_u32(vorrq_u32(vreinterpretq_u32_f32(z), tag))
    for (; i + 16 <= n; i += 16) {
        float32x4_t z0 = vaddq_f32(first, vdupq_n_f32((float)i * step)), z1 = vaddq_f32(z0, vdupq_n_f32(4 * step));
        float32x4_t z2 = vaddq_f32(z0, vdupq_n_f32(8 * step)), z3 = vaddq_f32(z0, vdupq_n_f32(12 * step));
        const float32x4_t d0 = vld1q_f32(depth + i), d1 = vld1q_f32(depth + i + 4), d2 = vld1q_f32(depth + i + 8), d3 = vld1q_f32(depth + i + 12);
        const uint32x4_t m0 = vcgtq_f32(z0, d0), m1 = vcgtq_f32(z1, d1), m2 = vcgtq_f32(z2, d2), m3 = vcgtq_f32(z3, d3);
        /* a byte for each pixel */
        const uint8x16_t m = vcombine_u8(vmovn_u16(vcombine_u16(vmovn_u32(m0), vmovn_u32(m1))), vmovn_u16(vcombine_u16(vmovn_u32(m2), vmovn_u32(m3))));
        const uint64_t lo = vgetq_lane_u64(vreinterpretq_u64_u8(m), 0), hi = vgetq_lane_u64(vreinterpretq_u64_u8(m), 1);
        if (!(lo | hi)) continue;
        z0 = TAGGED(z0); z1 = TAGGED(z1); z2 = TAGGED(z2); z3 = TAGGED(z3);
        if ((lo & hi) == ~(uint64_t)0) {
            vst1q_f32(depth + i, z0); vst1q_f32(depth + i + 4, z1); vst1q_f32(depth + i + 8, z2); vst1q_f32(depth + i + 12, z3);
            vst1q_u32(px + i, color); vst1q_u32(px + i + 4, color); vst1q_u32(px + i + 8, color); vst1q_u32(px + i + 12, color);
            continue;
        }
        vst1q_f32(depth + i, vbslq_f32(m0, z0, d0)); vst1q_f32(depth + i + 4, vbslq_f32(m1, z1, d1));
        vst1q_f32(depth + i + 8, vbslq_f32(m2, z2, d2)); vst1q_f32(depth + i + 12, vbslq_f32(m3, z3, d3));
        vst1q_u32(px + i, vbslq_u32(m0, color, vld1q_u32(px + i))); vst1q_u32(px + i + 4, vbslq_u32(m1, color, vld1q_u32(px + i + 4)));
        vst1q_u32(px + i + 8, vbslq_u32(m2, color, vld1q_u32(px + i + 8))); vst1q_u32(px + i + 12, vbslq_u32(m3, color, vld1q_u32(px + i + 12)));
    }
#endif
    for (; i < n; i++) {
        const float z = iz + (float)i * step;
        uint32_t bits;
        if (!(z > depth[i])) continue;
        px[i] = rgb;
        memcpy(&bits, &z, 4);
        bits |= COVERED;
        memcpy(&depth[i], &bits, 4);
    }
}

/* The land about where a shadow lies, once: a bit of its depth, which the land leaves clear, says where it is dark
 * already. The shadow is flat and the land is not, so about there is as near as it gets */
static void darken(uint32_t *restrict px, float *restrict depth, int n, float iz, float step, uint32_t light) {
    int i = 0;
#ifdef __aarch64__
    static const float ramp[4] = { 0, 1, 2, 3 };
    const float32x4_t first = vfmaq_n_f32(vdupq_n_f32(iz), vld1q_f32(ramp), step);
    const uint8x8_t much = vdup_n_u8((uint8_t)light);   /* shadows leave less than all of it: under 256 */
    const uint32x4_t opaque = vdupq_n_u32(0xff000000u), last = vdupq_n_u32(DARKENED);
    for (; i + 4 <= n; i += 4) {
        const float32x4_t d = vld1q_f32(depth + i), z = vaddq_f32(first, vdupq_n_f32((float)i * step));
        const uint32x4_t bits = vreinterpretq_u32_f32(d);
        const uint32x4_t m = vandq_u32(vandq_u32(vcgtq_f32(z, vmulq_n_f32(d, 0.65f)), vcltq_f32(z, vmulq_n_f32(d, 1.5f))), vceqzq_u32(vandq_u32(bits, vdupq_n_u32(DARKENED | COVERED))));
        if (!vmaxvq_u32(m)) continue;
        const uint8x16_t c = vld1q_u8((const uint8_t *)(px + i));
        const uint8x16_t k = vcombine_u8(vshrn_n_u16(vmull_u8(vget_low_u8(c), much), 8), vshrn_n_u16(vmull_u8(vget_high_u8(c), much), 8));
        vst1q_u32(px + i, vbslq_u32(m, vorrq_u32(vreinterpretq_u32_u8(k), opaque), vreinterpretq_u32_u8(c)));
        vst1q_f32(depth + i, vreinterpretq_f32_u32(vorrq_u32(bits, vandq_u32(m, last))));
    }
#endif
    for (; i < n; i++) {
        const float z = iz + (float)i * step;
        const uint32_t c = px[i];
        uint32_t bits;
        memcpy(&bits, &depth[i], 4);
        if (!(z > depth[i] * 0.65f && z < depth[i] * 1.5f) || bits & (DARKENED | COVERED)) continue;
        px[i] = 0xff000000u | ((c & 0xff00ff) * light >> 8 & 0xff00ff) | ((c & 0xff00) * light >> 8 & 0xff00);
        bits |= DARKENED;
        memcpy(&depth[i], &bits, 4);
    }
}

/* The odd rows of the land: halfway, but at the edge of a hill as the row above. And the bits clear that tell what is covered or dark */
static void rows_between(float *restrict depth, int rows, int w) {
    for (int y = 0; y < rows; y += 2) {
        float *restrict a = depth + (size_t)y * (size_t)w, *restrict m = a + w;
        const float *restrict b = y + 2 < rows ? m + w : a;
        int x = 0;
#ifdef __aarch64__
        const uint32x4_t last = vdupq_n_u32(DARKENED | COVERED);
        for (; x + 4 <= w; x += 4) {
            const float32x4_t p = vld1q_f32(a + x), q = vld1q_f32(b + x), half = vmulq_n_f32(vaddq_f32(p, q), 0.5f);
            const uint32x4_t near = vcltq_f32(vabdq_f32(p, q), vmulq_n_f32(half, 0.5f));
            vst1q_f32(a + x, vreinterpretq_f32_u32(vbicq_u32(vreinterpretq_u32_f32(p), last)));
            if (y + 1 < rows) vst1q_f32(m + x, vreinterpretq_f32_u32(vbicq_u32(vreinterpretq_u32_f32(vbslq_f32(near, half, p)), last)));
        }
#endif
        for (; x < w; x++) {
            const float half = 0.5f * (a[x] + b[x]), v = fabsf(a[x] - b[x]) < 0.5f * half ? half : a[x];
            uint32_t bits;
            memcpy(&bits, &a[x], 4); bits &= ~(DARKENED | COVERED); memcpy(&a[x], &bits, 4);
            if (y + 1 >= rows) continue;
            memcpy(&bits, &v, 4); bits &= ~(DARKENED | COVERED); memcpy(&m[x], &bits, 4);
        }
    }
}

static void triangle(const render_t *r, const flat_t *f, int y0, int y1, uint32_t *px, float *depth) {
    const float area = (f->x[1] - f->x[0]) * (f->y[2] - f->y[0]) - (f->x[2] - f->x[0]) * (f->y[1] - f->y[0]);
    if (!(fabsf(area) > 1e-6f)) return;
    const float s = area > 0 ? 1 : -1;
    /* each edge as the x where it crosses a row, at + by * y; the inside is right of the left ones and left of the
     * right ones. A level edge bounds nothing that the rows (top, bottom) and the other two do not */
    float at[2][3], by[2][3];
    int n[2] = { 0, 0 };
    float lo_y = -1e9f, hi_y = 1e9f;
    for (int i = 0; i < 3; i++) {
        const int j = (i + 1) % 3;
        const float a = s * (f->y[i] - f->y[j]), b = s * (f->x[j] - f->x[i]);
        if (a == 0) {
            if (b > 0) lo_y = fmaxf(lo_y, f->y[i]); else hi_y = fminf(hi_y, f->y[i]);
            continue;
        }
        const int side = a < 0, k = n[side]++;
        by[side][k] = -b / a;
        at[side][k] = f->x[i] - by[side][k] * f->y[i] - 0.5f;
    }
    const float zx = ((f->iz[1] - f->iz[0]) * (f->y[2] - f->y[0]) - (f->iz[2] - f->iz[0]) * (f->y[1] - f->y[0])) / area;
    const float zy = ((f->iz[2] - f->iz[0]) * (f->x[1] - f->x[0]) - (f->iz[1] - f->iz[0]) * (f->x[2] - f->x[0])) / area;
    const int from = f->top > y0 ? f->top : y0, to = f->bottom < y1 ? f->bottom : y1;
    const float z0 = f->iz[0] + (0.5f - f->x[0]) * zx - f->y[0] * zy, wide = (float)r->w;
    for (int y = from; y < to; y++) {
        const float yc = (float)y + 0.5f;
        float lo = 0, hi = wide;
        for (int i = 0; i < n[0]; i++) { const float x = at[0][i] + by[0][i] * yc; lo = x > lo ? x : lo; }
        for (int i = 0; i < n[1]; i++) { const float x = at[1][i] + by[1][i] * yc; hi = x < hi ? x : hi; }
        if (!(hi > lo) || yc < lo_y || yc > hi_y) continue;
        const int x0 = (int)ceilf(lo), x1 = (int)ceilf(hi);
        if (x1 <= x0) continue;
        const size_t o = (size_t)(y - y0) * (size_t)r->w + (size_t)x0;
        const float z = z0 + (float)x0 * zx + yc * zy;
        if (f->shadow) darken(px + o, depth + o, x1 - x0, z, zx, (uint32_t)f->shadow);
        else fill(px + o, depth + o, x1 - x0, z, zx, f->rgb);
    }
}

/* How far the farthest pixel is in each column of a strip, FAR_COL pixels wide: what lies beyond all of its columns is
 * hidden, and need not be drawn. The nearest come first (project), so a look now and then finds most of it */
#define FAR_COL 32
#define FAR_COLS (WIDTH_MAX / FAR_COL + 1)
static void farthest(const float *depth, int w, int rows, float *far) {
    for (int b = 0; b * FAR_COL < w; b++) {
        const int n = w - b * FAR_COL < FAR_COL ? w - b * FAR_COL : FAR_COL;
        float least = 1e9f;
        for (int y = 0; y < rows; y++) {
            const float *d = depth + (size_t)y * (size_t)w + b * FAR_COL;
            int x = 0;
#ifdef __aarch64__
            float32x4_t m = vdupq_n_f32(least);
            for (; x + 4 <= n; x += 4) m = vminq_f32(m, vld1q_f32(d + x));
            least = vminvq_f32(m);
#endif
            for (; x < n; x++) least = d[x] < least ? d[x] : least;
            if (least < 1e-9f) break;                   /* open to the backdrop */
        }
        far[b] = least;
    }
}

static int hidden(const flat_t *f, const float *far) {
    for (int b = f->left / FAR_COL; b <= f->right / FAR_COL; b++) if (f->near > far[b]) return 0;
    return 1;
}

/* A row of pixels as luma, and as one pair of chroma each */
static void split_plain(const uint32_t *restrict in, uint8_t *restrict luma, uint8_t *restrict chroma, int n) {
    for (int x = 0; x < n; x++) {
        const int r = (int)(in[x] >> 16 & 255), g = (int)(in[x] >> 8 & 255), b = (int)(in[x] & 255);
        luma[x] = (uint8_t)(16 + ((47 * r + 157 * g + 16 * b + 128) >> 8));
        chroma[2 * x] = (uint8_t)(128 + ((-26 * r - 87 * g + 112 * b + 128) >> 8));
        chroma[2 * x + 1] = (uint8_t)(128 + ((112 * r - 102 * g - 10 * b + 128) >> 8));
    }
}

static void split_row(const uint32_t *restrict in, uint8_t *restrict luma, uint8_t *restrict chroma, int n) {
    int x = 0;
#ifdef __aarch64__
    for (; x + 8 <= n; x += 8) {
        const uint8x8x4_t p = vld4_u8((const uint8_t *)(in + x));
        const uint16x8_t l = vmlal_u8(vmlal_u8(vmull_u8(p.val[2], vdup_n_u8(47)), p.val[1], vdup_n_u8(157)), p.val[0], vdup_n_u8(16));
        const int16x8_t r = vreinterpretq_s16_u16(vmovl_u8(p.val[2])), g = vreinterpretq_s16_u16(vmovl_u8(p.val[1])), b = vreinterpretq_s16_u16(vmovl_u8(p.val[0]));
        const int16x8_t u = vmlaq_n_s16(vmlaq_n_s16(vmulq_n_s16(b, 112), g, -87), r, -26), v = vmlaq_n_s16(vmlaq_n_s16(vmulq_n_s16(r, 112), g, -102), b, -10);
        const uint8x8x2_t uv = { { veor_u8(vreinterpret_u8_s8(vrshrn_n_s16(u, 8)), vdup_n_u8(128)), veor_u8(vreinterpret_u8_s8(vrshrn_n_s16(v, 8)), vdup_n_u8(128)) } };
        vst1_u8(luma + x, vadd_u8(vrshrn_n_u16(l, 8), vdup_n_u8(16)));
        vst2_u8(chroma + 2 * x, uv);
    }
#endif
    split_plain(in + x, luma + x, chroma + 2 * x, n - x);
}

#define HALF(a, b) (uint8_t)(((a) + (b) + 1) >> 1)
#define THIRD(a, b) (uint8_t)((171 * (a) + 85 * (b) + 128) >> 8)     /* a third of the way to b */

#ifdef __aarch64__
static inline uint8x16_t third(uint8x16_t a, uint8x16_t b) {
    const uint8x8_t most = vdup_n_u8(171), rest = vdup_n_u8(85);
    return vcombine_u8(vrshrn_n_u16(vmlal_u8(vmull_u8(vget_low_u8(a), most), vget_low_u8(b), rest), 8),
                       vrshrn_n_u16(vmlal_u8(vmull_u8(vget_high_u8(a), most), vget_high_u8(b), rest), 8));
}
#endif

static void thirds(uint8_t *restrict out, const uint8_t *restrict a, const uint8_t *restrict b, int n) {
    int x = 0;
#ifdef __aarch64__
    for (; x + 16 <= n; x += 16) vst1q_u8(out + x, third(vld1q_u8(a + x), vld1q_u8(b + x)));
#endif
    for (; x < n; x++) out[x] = THIRD(a[x], b[x]);
}

/* pairs of chroma, from two to three */
static void tint_row(const uint8_t *restrict in, uint8_t *restrict out, int pairs) {
    int x = 0;
#ifdef __aarch64__
    for (; x + 16 <= pairs; x += 16) {
        const uint16x8x2_t p = vld2q_u16((const uint16_t *)(const void *)(in + 2 * x));
        const uint16x8_t m = vreinterpretq_u16_u8(vrhaddq_u8(vreinterpretq_u8_u16(p.val[0]), vreinterpretq_u8_u16(p.val[1])));
        vst3q_u16((uint16_t *)(void *)(out + 3 * x), ((uint16x8x3_t){ { p.val[0], m, p.val[1] } }));
    }
#endif
    for (; x < pairs; x += 2) {
        const uint8_t *restrict p = in + 2 * x;
        uint8_t *restrict q = out + 3 * x;
        q[0] = p[0]; q[1] = p[1]; q[2] = HALF(p[0], p[2]); q[3] = HALF(p[1], p[3]); q[4] = p[2]; q[5] = p[3];
    }
}

static void halves(uint8_t *restrict out, const uint8_t *restrict a, const uint8_t *restrict b, int n) {
    int x = 0;
#ifdef __aarch64__
    for (; x + 16 <= n; x += 16) vst1q_u8(out + x, vrhaddq_u8(vld1q_u8(a + x), vld1q_u8(b + x)));
#endif
    for (; x < n; x++) out[x] = HALF(a[x], b[x]);
}

static void widen(const render_t *r, const uint8_t *restrict in, uint8_t *restrict out) {
    const int last = r->w - 1;
    int x = 0;
#ifdef __aarch64__
    if (r->scale == 2) for (; x + 16 <= last; x += 16) {
        const uint8x16_t a = vld1q_u8(in + x);
        vst2q_u8(out + 2 * x, ((uint8x16x2_t){ { a, vrhaddq_u8(a, vld1q_u8(in + x + 1)) } }));
    }
#endif
    if (r->scale == 2) for (; x < last; x++) { out[2 * x] = in[x]; out[2 * x + 1] = HALF(in[x], in[x + 1]); }
#ifdef __aarch64__
    if (r->scale == 3) for (; x + 16 <= last; x += 16) {
        const uint8x16_t a = vld1q_u8(in + x), b = vld1q_u8(in + x + 1);
        vst3q_u8(out + 3 * x, ((uint8x16x3_t){ { a, third(a, b), third(b, a) } }));
    }
#endif
    if (r->scale == 3) for (; x < last; x++) { out[3 * x] = in[x]; out[3 * x + 1] = THIRD(in[x], in[x + 1]); out[3 * x + 2] = THIRD(in[x + 1], in[x]); }
    for (int k = 0; k < r->scale; k++) out[last * r->scale + k] = in[last];
}

/* rows are made here and copied whole: the frame's memory may be uncached */
static void put_luma(const render_t *r, int y, const uint8_t *row) {
    uint8_t under[RENDER_W];
    if (r->out.over && overlay_on(r->out.over, y)) {
        memcpy(under, row, RENDER_W);
        overlay_luma(r->out.over, y, under);
        row = under;
    }
    memcpy(r->out.luma + (size_t)y * (size_t)r->out.stride, row, RENDER_W);
}

static void put_chroma(const render_t *r, int y, const uint8_t *row) {
    uint8_t under[RENDER_W];
    if (r->out.over && overlay_on(r->out.over, 2 * y)) {
        memcpy(under, row, RENDER_W);
        overlay_chroma(r->out.over, y, under);
        row = under;
    }
    memcpy(r->out.chroma + (size_t)y * (size_t)r->out.stride, row, RENDER_W);
}

/* The rows y0 to y1 of the small picture; y0 is even */
static void enlarge(const render_t *r, const uint32_t *px, int y0, int y1) {
    uint8_t small[WIDTH_MAX], color[2][2 * WIDTH_MAX], wide[2][RENDER_W], row[RENDER_W];
    split_row(px, small, color[0], r->w);
    widen(r, small, wide[0]);
    for (int y = y0; y < y1; y++) {
        const int k = (y - y0) & 1;
        const uint8_t *restrict a = wide[k];
        uint8_t *restrict b = wide[!k];
        /* the row below, the strip's last from the next strip, which draws it once more */
        if (y + 1 < r->h) {
            split_row(px + (size_t)(y + 1 - y0) * (size_t)r->w, small, color[!k], r->w);
            widen(r, small, b);
        } else memcpy(b, a, RENDER_W);
        if (r->scale == 2) {
            put_luma(r, 2 * y, a);
            halves(row, a, b, RENDER_W);
            put_luma(r, 2 * y + 1, row);
            put_chroma(r, y, color[k]);                 /* two by two pixels each: just as many as the small picture has */
            continue;
        }
        put_luma(r, 3 * y, a);
        thirds(row, a, b, RENDER_W);
        put_luma(r, 3 * y + 1, row);
        thirds(row, b, a, RENDER_W);
        put_luma(r, 3 * y + 2, row);
        /* three rows of chroma from two of the small picture, and as many pairs across */
        uint8_t tint[RENDER_W];
        tint_row(color[k], tint, r->w);
        const int at = y / 2 * 3 + (y & 1 ? 2 : 0);
        put_chroma(r, at, tint);
        if (!(y & 1)) put_chroma(r, at + 1, tint);
    }
}

static void draw_strips(render_t *r, uint32_t *px, float *depth) {
    knots_t knots;
    for (int s; (s = atomic_fetch_add(&r->strip, 1)) < r->strips;) {
        const int y0 = s * STRIP, y1 = y0 + STRIP < r->h ? y0 + STRIP : r->h;
        const int end = y1 < r->h ? y1 + 1 : y1;           /* a row more, to smooth into */
        memset(depth, 0, (size_t)(end - y0) * (size_t)r->w * sizeof *depth);
        for (int k = r->slope_in.from[s]; k < r->slope_in.from[s + 1]; k++) sink(&r->slope[r->slope_in.at[k]], y0, end, r->w, depth);
        rows_between(depth, end - y0, r->w);
        tie(r, depth, end - y0, &knots);
        const int first = r->flat_in.from[s], last = r->flat_in.from[s + 1];
        float far[FAR_COLS] = { 0 };
        int solids = 0, shadows = 0;
        for (int k = first; k < last; k++) {
            const flat_t *f = &r->flat[r->flat_in.at[k]];
            if (f->shadow) { shadows++; continue; }
            if (hidden(f, far)) continue;
            if (++solids % 48 == 0) farthest(depth, r->w, end - y0, far);
            triangle(r, f, y0, end, px, depth);
        }
        backdrops(r, px, depth, &knots, !solids, y0, end);
        for (int k = first; k < last && shadows; k++) {
            const flat_t *f = &r->flat[r->flat_in.at[k]];
            if (f->shadow) { triangle(r, f, y0, end, px, depth); shadows--; }
        }
        enlarge(r, px, y0, y1);
    }
}

/* ---- threads ---- */

static int strip_buffers(uint32_t **px, float **depth) {
    *px = malloc((STRIP + 1) * WIDTH_MAX * sizeof **px);
    *depth = malloc((STRIP + 1) * WIDTH_MAX * sizeof **depth);
    return *px && *depth ? 0 : -1;
}

static void *work(void *arg) {
    render_t *r = arg;
    uint32_t *px;
    float *depth;
    const int ok = strip_buffers(&px, &depth) == 0;     /* without them the others draw its share */
    unsigned seen = 0;
    pthread_mutex_lock(&r->mu);
    for (;;) {
        while (!r->quit && r->frame == seen) pthread_cond_wait(&r->go, &r->mu);
        if (r->quit) break;
        seen = r->frame;
        pthread_mutex_unlock(&r->mu);
        if (ok) draw_strips(r, px, depth);
        pthread_mutex_lock(&r->mu);
        if (!--r->busy) pthread_cond_signal(&r->done);
    }
    pthread_mutex_unlock(&r->mu);
    free(px);
    free(depth);
    return NULL;
}

int render_world(render_t *r, const world_t *w) {
    if (ground_track(&r->ground, w)) return -1;
    r->land = w->land;
    for (int b = 0; b < PATCHES * PATCHES; b++) {
        const int i0 = b % PATCHES * PATCH, j0 = b / PATCHES * PATCH;
        float lo = 1e9f, hi = -1e9f;
        for (int j = 0; j <= PATCH; j++)
            for (int i = 0; i <= PATCH; i++) {
                const float z = w->land ? w->land[(j0 + j) * LAND_SIDE + i0 + i] : 0;
                lo = fminf(lo, z);
                hi = fmaxf(hi, z);
            }
        const float half = 0.5f * PATCH * LAND_M;
        r->block[b] = (ball_t){ v3_of(LAND_X + (float)i0 * LAND_M + half, LAND_Y + (float)j0 * LAND_M + half, (lo + hi) / 2), sqrtf(2 * half * half + (hi - lo) * (hi - lo) / 4) };
    }
    r->theme = w->theme;
    r->night = w->night;
    return 0;
}

render_t *render_new(int threads) {
    render_t *r = calloc(1, sizeof *r);
    if (!r) return NULL;
    r->slope = malloc(SLOPES * sizeof *r->slope);
    if (!r->slope || strip_buffers(&r->px, &r->depth) || ground_make(&r->ground)) { free(r->slope); free(r->px); free(r->depth); free(r); return NULL; }
    pthread_mutex_init(&r->mu, NULL);
    pthread_cond_init(&r->go, NULL);
    pthread_cond_init(&r->done, NULL);
    if (threads > THREADS_MAX) threads = THREADS_MAX;
    while (r->threads < threads - 1 && !pthread_create(&r->thread[r->threads], NULL, work, r)) r->threads++;
    return r;
}

void render_free(render_t *r) {
    if (!r) return;
    pthread_mutex_lock(&r->mu);
    r->quit = 1;
    pthread_cond_broadcast(&r->go);
    pthread_mutex_unlock(&r->mu);
    for (int i = 0; i < r->threads; i++) pthread_join(r->thread[i], NULL);
    ground_free(&r->ground);
    free(r->flat);
    free(r->slope);
    free(r->slope_in.at);
    free(r->flat_in.at);
    free(r->near);
    free(r->px);
    free(r->depth);
    free(r);
}

void render_frame(render_t *r, const world_t *w, const camera_t *cam, int next, const tri_t *more, int mores,
                  const target_t *out, int scale) {
    r->cam = *cam;
    r->out = *out;
    r->scale = scale;
    r->w = RENDER_W / scale;
    r->h = RENDER_H / scale;
    r->focal = (float)r->w * 0.5f / tanf(cam->hfov * 0.5f);
    r->strips = (r->h + STRIP - 1) / STRIP;
    if (project(r, w, next, more, mores)) return;
    atomic_store(&r->strip, 0);
    pthread_mutex_lock(&r->mu);
    r->busy = r->threads;
    r->frame++;
    pthread_cond_broadcast(&r->go);
    pthread_mutex_unlock(&r->mu);
    draw_strips(r, r->px, r->depth);
    pthread_mutex_lock(&r->mu);
    while (r->busy) pthread_cond_wait(&r->done, &r->mu);
    pthread_mutex_unlock(&r->mu);
}
