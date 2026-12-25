// SPDX-License-Identifier: AGPL-3.0-or-later
#include "sketch.h"

void sketch_facet(sketch_t *s, v3 a, v3 b, v3 c, uint32_t rgb, float light) {
    if (s->n >= s->cap) return;
    v3 n = cross(sub(b, a), sub(c, a));
    if (dot(n, sub(a, s->cam)) > 0) n = mul(n, -1);
    s->out[s->n++] = (tri_t){ { a, b, c }, n, v3_of(light, light, light), rgb, NO_GATE };
}

void sketch_mark(sketch_t *s, v3 over, float r, uint32_t rgb) {
    const float wide = 0.012f * len(sub(over, s->cam)) + 0.05f;
    const v3 foot = mad(over, s->look.u, r + wide), up = mad(foot, s->look.u, 1.8f * wide);
    sketch_facet(s, foot, mad(up, s->look.r, wide), mad(up, s->look.r, -wide), rgb, 1.2f);
}

void sketch_arrow(sketch_t *s, v3 to) {
    const m3 *look = &s->look;
    if (dot(unit(sub(to, s->cam)), look->f) >= 0.72f) return;
    const v3 at = add(s->cam, add(mul(look->f, 1.2f), mul(look->u, -0.52f))), way = unit(sub(to, at));
    const v3 side = unit(cross(way, fabsf(dot(way, look->u)) < 0.95f ? look->u : look->f)), top = cross(side, way);
    const v3 tip = mad(at, way, 0.16f), back = mad(at, way, -0.10f), notch = mad(at, way, -0.04f);
    for (int k = -1; k <= 1; k += 2) {
        sketch_facet(s, tip, mad(back, side, 0.09f * (float)k), notch, k < 0 ? 0xffc030 : 0xe89a18, 1.2f);
        sketch_facet(s, tip, mad(back, top, 0.05f * (float)k), notch, 0xc87808, 1.2f);
    }
}
