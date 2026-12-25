// SPDX-License-Identifier: AGPL-3.0-or-later
/* World: x east, y north, z up, metres. Body: x right, y forward, z up. */
#ifndef FS_VEC_H
#define FS_VEC_H
#include <math.h>

#define FS_PI 3.14159265f
#define FS_RAD(deg) ((deg) * (FS_PI / 180.0f))

typedef struct { float x, y, z; } v3;
typedef struct { v3 r, f, u; } m3;      /* a body's right, forward and up in the world */

static inline v3 v3_of(float x, float y, float z) { return (v3){ x, y, z }; }
static inline v3 add(v3 a, v3 b) { return v3_of(a.x + b.x, a.y + b.y, a.z + b.z); }
static inline v3 sub(v3 a, v3 b) { return v3_of(a.x - b.x, a.y - b.y, a.z - b.z); }
static inline v3 mul(v3 a, float k) { return v3_of(a.x * k, a.y * k, a.z * k); }
static inline v3 mad(v3 a, v3 b, float k) { return add(a, mul(b, k)); }
static inline float dot(v3 a, v3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static inline v3 cross(v3 a, v3 b) {
    return v3_of(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x);
}
static inline float len(v3 a) { return sqrtf(dot(a, a)); }
static inline v3 unit(v3 a) { const float l = len(a); return l > 1e-9f ? mul(a, 1 / l) : v3_of(0, 0, 1); }
static inline float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }
/* level, facing yaw (radians, counterclockwise from north) */
static inline m3 m3_yaw(float yaw) {
    const float s = sinf(yaw), c = cosf(yaw);
    return (m3){ v3_of(c, s, 0), v3_of(-s, c, 0), v3_of(0, 0, 1) };
}
#endif
