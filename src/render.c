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
#define THREADS_MAX 8
#define NEAR 0.06f
#define FOG 0.0065f             /* 1/m */


typedef struct { float x[3], y[3], iz[3]; uint32_t rgb; int top, bottom, left, right, shadow; float near; } flat_t;
                                /* on the screen; iz: 1/depth; shadow: how much light it leaves, of 256, or 0: none */

typedef struct { float far; int group; } near_t;

struct render {
    ground_t ground;
    theme_t theme;
    flat_t *flat;
    int flats, cap;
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
    const float clear = clear_at(len(to));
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

static int project(render_t *r, const world_t *w, int next, const tri_t *more, int mores) {
    const int all = w->tris + mores;
    if (r->cap < 2 * all) {                         /* a triangle cut at the near plane becomes two */
        flat_t *n = realloc(r->flat, (size_t)(2 * all) * sizeof *n);
        if (!n) return -1;
        r->flat = n;
        r->cap = 2 * all;
    }
    if (r->cap_near < w->groups) {
        near_t *n = realloc(r->near, (size_t)w->groups * sizeof *n);
        if (!n) return -1;
        r->near = n;
        r->cap_near = w->groups;
    }
    r->flats = 0;
    /* the view's sides, as planes through the camera */
    const float half = (float)r->w * 0.5f / r->focal, up = (float)r->h * 0.5f / r->focal;
    const float kx = 1 / sqrtf(1 + half * half), kz = 1 / sqrtf(1 + up * up);
    near_t *near = r->near;
    int nears = 0;
    for (int g = 0; g < w->groups; g++) {
        const group_t *o = &w->group[g];
        const v3 d = sub(o->c, r->cam.p);
        const float x = fabsf(dot(d, r->cam.m.r)), y = dot(d, r->cam.m.f), z = fabsf(dot(d, r->cam.m.u));
        if (y < -o->r || (x - y * half) * kx > o->r || (z - y * up) * kz > o->r || dot(d, d) > (o->seen + o->r) * (o->seen + o->r)) continue;
        if (o->first >= w->shadows) near[nears++] = (near_t){ o->r > 150 ? 1e9f : dot(d, d), g };   /* the hills are around everything */
        else for (int i = o->first; i < o->first + o->count; i++) put_seen(r, &w->tri[i], next);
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
    return 0;
}

/* ---- one strip ---- */

#define FAR 3000.0f             /* where the ground ends: all haze long before, and still fine as an int */

static uint32_t between(uint32_t a, uint32_t b) { return (a & b) + ((a ^ b) >> 1 & 0x7f7f7f7f); }

/* Pixels are looked up between two loops that the compiler can vectorize: where, then what, then its colour */
static void sky(const render_t *r, uint32_t *restrict px, int from, int to, v3 d, v3 dx) {
    int32_t at[WIDTH_MAX];
    float cloud[WIDTH_MAX];
    const v3 haze = r->theme.haze, zenith = r->theme.zenith;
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
        const float grey = (cloud[x] > 165 ? cloud[x] - 165 : 0) * 0.55f;       /* where they are thick */
        sun = sun < 0 ? 0 : sun;
        sun *= sun; sun *= sun; sun *= sun; sun *= sun;                         /* ^16: a wide glow */
        float disc = sun; disc *= disc; disc *= disc; disc *= disc; disc *= disc; disc *= disc;
        const float glow = sun * 0.33f + disc * 0.9f;                           /* ^512: the sun itself */
        float R = haze.x + (zenith.x - haze.x) * t, G = haze.y + (zenith.y - haze.y) * t, B = haze.z + (zenith.z - haze.z) * t;
        R += (252 - grey - R) * c; G += (252 - grey - G) * c; B += (253 - grey * 0.8f - B) * c;
        R += 255 * glow; G += 238 * glow; B += 190 * glow;
        R = R > 255 ? 255 : R; G = G > 255 ? 255 : G; B = B > 255 ? 255 : B;
        px[x] = 0xff000000u | (uint32_t)(int)R << 16 | (uint32_t)(int)G << 8 | (uint32_t)(int)B;
    }
}

/* Where each pixel's ray meets the ground: grass in patches that fade to their mean before they get smaller than the
 * pixels, and the trodden track */
static void lawn(const render_t *r, uint32_t *restrict px, int from, int to, v3 d, v3 dx) {
    int32_t at[2][WIDTH_MAX];
    float far[WIDTH_MAX], patch[WIDTH_MAX], bare[WIDTH_MAX];
    const v3 cam = r->cam.p, haze = r->theme.haze, grass = r->theme.grass, soil = r->theme.dirt;
    const float height = cam.z > 0.02f ? cam.z : 0.02f;
    if (from >= to) return;
    for (int x = from; x < to; x++) {
        const float k = (float)x;
        const float vx = d.x + k * dx.x, vy = d.y + k * dx.y, down = -(d.z + k * dx.z);
        const float reach = height / (down > 1e-6f ? down : 1e-6f), t = reach < FAR ? reach : FAR;
        const float gx = cam.x + t * vx, gy = cam.y + t * vy;
        far[x] = t * (1.0f + 0.35f * (vx * vx + vy * vy));      /* near enough for shading */
        /* the offsets: an int cuts off downwards only above 0 */
        const int cx = (int)(gx * 6 + 262144.0f), cy = (int)(gy * 6 + 262144.0f);
        at[0][x] = (cy & (CLOUD - 1)) * CLOUD + (cx & (CLOUD - 1));
        float tx = (gx - TRACK_X) * (1 / TRACK_M), ty = (gy - TRACK_Y) * (1 / TRACK_M);
        tx = tx < 0 ? 0 : tx > TRACK - 1 ? TRACK - 1 : tx;
        ty = ty < 0 ? 0 : ty > TRACK - 1 ? TRACK - 1 : ty;
        const int ix = (int)tx, iy = (int)ty, near = iy * TRACK + ix, small = TRACK_FAR + (iy >> 2) * (TRACK / 4) + (ix >> 2);
        at[1][x] = far[x] < 30 ? near : small;
    }
    for (int x = from; x < to; x++) {
        patch[x] = r->ground.cloud[at[0][x]];
        bare[x] = r->ground.track[at[1][x]];
    }
    for (int x = from; x < to; x++) {
        const float f = far[x], m = 1 - f * 0.008f, wide = (patch[x] - 124) * (m > 0 ? m : 0);
        float dirt = bare[x] * (1 / 255.0f) + wide * 0.004f * (bare[x] > 0 ? 1.0f : 0.0f);
        dirt = dirt < 0 ? 0 : dirt > 1 ? 1 : dirt;
        dirt *= 0.85f;
        const float shade = 1 + wide * 0.0030f, dry = wide * 0.22f;    /* patches: also yellower */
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

/* Where along n steps from d the horizon is crossed, or n */
static int horizon(v3 d, v3 dx, int n) {
    return (d.z < 0) != (d.z + (float)(n - 1) * dx.z < 0) ? (int)clampf(ceilf(-d.z / dx.z), 0, (float)n) : n;
}

/* Sky and ground of a row: soft all over, so every fourth pixel will do, and the means in between */
static void backdrop(const render_t *r, int y, uint32_t *restrict px) {
    uint32_t some[WIDTH_MAX / 4 + 1];
    const int n = r->w / 4;
    v3 dx;
    const v3 d = rays(r, y, &dx), four = mul(dx, 4);
    const int cut = horizon(d, four, n + 1);
    if (d.z < 0) {
        lawn(r, some, 0, cut, d, four);
        sky(r, some, cut, n + 1, d, four);
    } else {
        sky(r, some, 0, cut, d, four);
        lawn(r, some, cut, n + 1, d, four);
    }
    for (int i = 0; i < n; i++) {
        const uint32_t a = some[i], b = some[i + 1], m = between(a, b);
        px[4 * i] = a; px[4 * i + 1] = between(a, m); px[4 * i + 2] = m; px[4 * i + 3] = between(m, b);
    }
}

/* The blades of grass and grains of earth close by, two pixels wide */
#define GRIT_FAR 9.0f
static void grain(const render_t *r, int y, uint32_t *restrict px) {
    int32_t at[WIDTH_MAX / 2], much[WIDTH_MAX / 2];
    v3 dx;
    const v3 d = rays(r, y, &dx), cam = r->cam.p;
    const float height = cam.z > 0.02f ? cam.z : 0.02f, least = height / GRIT_FAR;     /* how far down a ray must look */
    int from = 0, to = r->w / 2;
    dx = mul(dx, 2);
    const float edge = fabsf(dx.z) > 1e-9f ? (-least - d.z) / dx.z : 0;
    if (dx.z < -1e-9f) from = (int)clampf(ceilf(edge), 0, (float)to);
    else if (dx.z > 1e-9f) to = (int)clampf(floorf(edge), 0, (float)to);
    else if (-d.z < least) return;
    if (from >= to) return;
    for (int x = from; x < to; x++) {
        const float k = (float)x, down = -(d.z + k * dx.z), t = height / (down > least ? down : least);
        const int gx = (int)((cam.x + t * (d.x + k * dx.x)) * 28 + 262144.0f), gy = (int)((cam.y + t * (d.y + k * dx.y)) * 28 + 262144.0f);
        at[x] = (gy & (GRIT - 1)) * GRIT + (gx & (GRIT - 1));
        much[x] = (int)((1 - t * (1 / GRIT_FAR)) * 52);
    }
    for (int x = from; x < to; x++) {
        const int by = ((int)r->ground.grit[at[x]] - 127) * much[x] >> 8;
        at[x] = by * 0x010101;
    }
    /* all three channels at once: near ground lies between 26 and 229 in each, and by is at most 26 either way */
    for (int x = from; x < to; x++) {
        px[2 * x] += (uint32_t)at[x];
        px[2 * x + 1] += (uint32_t)at[x];
    }
}

/* The rows y0 to y1 of the backdrop: every fourth, and the means in between. At the horizon both are haze, so a row
 * of ground may well be the neighbour of one of sky */
static void backdrops(const render_t *r, uint32_t *px, int y0, int y1) {
    const size_t w = (size_t)r->w;
    for (int y = y0; y < y1; y += 4) backdrop(r, y, px + (size_t)(y - y0) * w);
    for (int y = y0; y < y1; y += 4) {
        uint32_t *restrict one = px + (size_t)(y + 1 - y0) * w, *restrict two = one + w, *restrict three = two + w;
        const uint32_t *above = one - w, *below = three + w;
        if (y + 4 < y1) for (size_t x = 0; x < w; x++) {
            const uint32_t a = above[x], b = below[x], m = between(a, b);
            one[x] = between(a, m);
            two[x] = m;
            three[x] = between(m, b);
        } else for (int k = y + 1; k < y1; k++) backdrop(r, k, px + (size_t)(k - y0) * w);       /* the picture's last */
    }
    for (int y = y0; y < y1; y++) grain(r, y, px + (size_t)(y - y0) * w);
}

/* Sixteen pixels at a time: passed over where all that is there already is nearer, and only written where all of it is
 * farther. By hand, as the compiler's loop spends most of its time waiting for its own results on these cores */
static void fill(uint32_t *restrict px, float *restrict depth, int n, float iz, float step, uint32_t rgb) {
    int i = 0;
#ifdef __aarch64__
    static const float ramp[4] = { 0, 1, 2, 3 };
    const float32x4_t first = vfmaq_n_f32(vdupq_n_f32(iz), vld1q_f32(ramp), step);
    const uint32x4_t color = vdupq_n_u32(rgb);
    for (; i + 16 <= n; i += 16) {
        const float32x4_t z0 = vaddq_f32(first, vdupq_n_f32((float)i * step)), z1 = vaddq_f32(z0, vdupq_n_f32(4 * step));
        const float32x4_t z2 = vaddq_f32(z0, vdupq_n_f32(8 * step)), z3 = vaddq_f32(z0, vdupq_n_f32(12 * step));
        const float32x4_t d0 = vld1q_f32(depth + i), d1 = vld1q_f32(depth + i + 4), d2 = vld1q_f32(depth + i + 8), d3 = vld1q_f32(depth + i + 12);
        const uint32x4_t m0 = vcgtq_f32(z0, d0), m1 = vcgtq_f32(z1, d1), m2 = vcgtq_f32(z2, d2), m3 = vcgtq_f32(z3, d3);
        /* a byte for each pixel */
        const uint8x16_t m = vcombine_u8(vmovn_u16(vcombine_u16(vmovn_u32(m0), vmovn_u32(m1))), vmovn_u16(vcombine_u16(vmovn_u32(m2), vmovn_u32(m3))));
        const uint64_t lo = vgetq_lane_u64(vreinterpretq_u64_u8(m), 0), hi = vgetq_lane_u64(vreinterpretq_u64_u8(m), 1);
        if (!(lo | hi)) continue;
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
        if (z > depth[i]) { px[i] = rgb; depth[i] = z; }
    }
}

/* The ground where nothing darkened it yet: the depth, which only objects need, says so */
static void darken(uint32_t *restrict px, float *restrict depth, int n, uint32_t light) {
    int i = 0;
#ifdef __aarch64__
    const uint8x8_t much = vdup_n_u8((uint8_t)light);   /* shadows leave less than all of it: under 256 */
    const uint32x4_t opaque = vdupq_n_u32(0xff000000u);
    const float32x4_t taken = vdupq_n_f32(1e-12f);
    for (; i + 8 <= n; i += 8) {
        const float32x4_t d0 = vld1q_f32(depth + i), d1 = vld1q_f32(depth + i + 4);
        const uint32x4_t m0 = vceqzq_f32(d0), m1 = vceqzq_f32(d1);
        if (!vgetq_lane_u64(vreinterpretq_u64_u16(vcombine_u16(vmovn_u32(m0), vmovn_u32(m1))), 0) &&
            !vgetq_lane_u64(vreinterpretq_u64_u16(vcombine_u16(vmovn_u32(m0), vmovn_u32(m1))), 1)) continue;
        const uint8x16_t c0 = vld1q_u8((const uint8_t *)(px + i)), c1 = vld1q_u8((const uint8_t *)(px + i + 4));
        const uint8x16_t k0 = vcombine_u8(vshrn_n_u16(vmull_u8(vget_low_u8(c0), much), 8), vshrn_n_u16(vmull_u8(vget_high_u8(c0), much), 8));
        const uint8x16_t k1 = vcombine_u8(vshrn_n_u16(vmull_u8(vget_low_u8(c1), much), 8), vshrn_n_u16(vmull_u8(vget_high_u8(c1), much), 8));
        vst1q_u32(px + i, vbslq_u32(m0, vorrq_u32(vreinterpretq_u32_u8(k0), opaque), vreinterpretq_u32_u8(c0)));
        vst1q_u32(px + i + 4, vbslq_u32(m1, vorrq_u32(vreinterpretq_u32_u8(k1), opaque), vreinterpretq_u32_u8(c1)));
        vst1q_f32(depth + i, vbslq_f32(m0, taken, d0));
        vst1q_f32(depth + i + 4, vbslq_f32(m1, taken, d1));
    }
#endif
    for (; i < n; i++) {
        const uint32_t c = px[i];
        if (depth[i] != 0) continue;
        px[i] = 0xff000000u | ((c & 0xff00ff) * light >> 8 & 0xff00ff) | ((c & 0xff00) * light >> 8 & 0xff00);
        depth[i] = 1e-12f;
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
        if (f->shadow) darken(px + o, depth + o, x1 - x0, (uint32_t)f->shadow);
        else fill(px + o, depth + o, x1 - x0, z0 + (float)x0 * zx + yc * zy, zx, f->rgb);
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
    for (int s; (s = atomic_fetch_add(&r->strip, 1)) < r->strips;) {
        const int y0 = s * STRIP, y1 = y0 + STRIP < r->h ? y0 + STRIP : r->h;
        const int end = y1 < r->h ? y1 + 1 : y1;           /* a row more, to smooth into */
        memset(depth, 0, (size_t)(end - y0) * (size_t)r->w * sizeof *depth);
        backdrops(r, px, y0, end);
        float far[FAR_COLS] = { 0 };
        int solids = 0;
        for (int i = 0; i < r->flats; i++) {
            const flat_t *f = &r->flat[i];
            if (f->top >= end || f->bottom <= y0) continue;
            if (!f->shadow) {
                if (hidden(f, far)) continue;
                if (++solids % 24 == 0) farthest(depth, r->w, end - y0, far);
            }
            triangle(r, f, y0, end, px, depth);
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

void render_world(render_t *r, const world_t *w) {
    ground_track(&r->ground, w);
    r->theme = w->theme;
}

render_t *render_new(int threads) {
    render_t *r = calloc(1, sizeof *r);
    if (!r) return NULL;
    if (strip_buffers(&r->px, &r->depth) || ground_make(&r->ground)) { free(r->px); free(r->depth); free(r); return NULL; }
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
