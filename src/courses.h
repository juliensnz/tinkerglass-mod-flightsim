// SPDX-License-Identifier: AGPL-3.0-or-later
/* The races. All start at (0, 0) facing north, are written as if on level
 * ground (world.c lays hills under them), and lie within what ground.h's track covers. A gate's yaw is the way it
 * is flown, counterclockwise from north: 90 west, 180 south, 270 east. The tests have the autopilot fly each of them. */
#ifndef FS_COURSES_H
#define FS_COURSES_H
#include "world.h"

#define DEG(d) FS_RAD((float)(d))
#define GATE(x, y, z, deg) { { x, y, z }, DEG(deg), GATE_W, GATE_H, 0, 0 }
#define SMALL(x, y, z, deg) { { x, y, z }, DEG(deg), 2.3f, 1.9f, 0, 0 }
#define ROOF(x, y, z, deg, floor) { { x, y, z }, DEG(deg), GATE_W, GATE_H, floor, 0 }
#define NARROW(x, y, z, deg) { { x, y, z }, DEG(deg), 2.0f, 1.7f, 0, 0 }
#define TIGHT(x, y, z, deg) { { x, y, z }, DEG(deg), 1.7f, 1.6f, 0, 0 }
/* walls on both sides of a tight gate flown north or south, or east or west: only its opening is left */
#define SLIT_NS(x, y, rgb) { { { (x) - 3.55f, y, 1.9f }, { 2.4f, 0.5f, 1.9f }, 0 }, rgb, BLOCK }, { { { (x) + 3.55f, y, 1.9f }, { 2.4f, 0.5f, 1.9f }, 0 }, rgb, BLOCK }
#define SLIT_EW(x, y, rgb) { { { x, (y) - 3.55f, 1.9f }, { 0.5f, 2.4f, 1.9f }, 0 }, rgb, BLOCK }, { { { x, (y) + 3.55f, 1.9f }, { 0.5f, 2.4f, 1.9f }, 0 }, rgb, BLOCK }
#define SMALLROOF(x, y, z, deg, floor) { { x, y, z }, DEG(deg), 2.3f, 1.9f, floor, 0 }
#define DIVE(x, y, z, deg) { { x, y, z }, DEG(deg), 3.6f, 3.6f, 0, 1 }     /* down through it, then out towards deg */

typedef struct { box_t b; uint32_t rgb; int kind; } thing_t;
enum { HOUSE, BLOCK, POLE };    /* with windows; plain; in stripes */

typedef struct {
    const char *name, *level, *file;
    const gate_t *gate; int gates;
    const thing_t *thing; int things;
    const mover_t *mover; int movers;
    int trees;
    int sprint, cliffs;         /* from end to end; rocks on both sides of the way */
    float hills;                /* how high: 1 is some 10 m from the lowest to the highest */
    float medal[3];             /* gold, silver, bronze: seconds; about 0.5, 0.62 and 0.8 of the autopilot's lap */
    theme_t theme;
} course_t;

static const gate_t MEADOW[] = {
    GATE(0, 15, 1.9f, 0), GATE(0, 40, 1.9f, 0),
    { { -14, 58, 2.6f }, FS_PI / 2, GATE_W, GATE_H, 0, 0 }, { { -40, 58, 4.6f }, FS_PI / 2, GATE_W, GATE_H, 0, 0 },
    { { -55, 40, 1.9f }, FS_PI, GATE_W, GATE_H, 0, 0 }, { { -55, 12, 1.9f }, FS_PI, GATE_W, GATE_H, 0, 0 },
    { { -42, -9, 3.2f }, 3 * FS_PI / 2, GATE_W, GATE_H, 0, 0 }, { { -16, -12, 1.9f }, 3 * FS_PI / 2, GATE_W, GATE_H, 0, 0 },
};
static const thing_t MEADOW_THINGS[] = {
    { { { -28, 26, 4 }, { 5, 7, 4 }, 0.3f }, 0xc48a6c, HOUSE },
    { { { -26, 40, 2 }, { 3, 3, 2 }, 0.8f }, 0x9db4c8, HOUSE },
    { { { 30, 30, 6 }, { 6, 9, 6 }, 0 }, 0xcfc3b0, HOUSE },
    { { { -84, 20, 5 }, { 6, 12, 5 }, 0.1f }, 0xb59c7e, HOUSE },
    { { { -30, 88, 7 }, { 14, 6, 7 }, 0 }, 0xa3adb8, HOUSE },
};

/* a figure of eight: left round one side, under the bridge, right round the other, and back over it */
#define PYLON(x, y) { { { x, y, 3.5f }, { 0.25f, 0.25f, 3.5f }, 0 }, 0xd8352a, POLE }
#define BRIDGE(x, y) { { { x, y, 2.3f }, { 0.4f, 0.4f, 2.3f }, 0 }, 0x8d8f92, BLOCK }
static const gate_t CROSSOVER[] = {
    GATE(0, 15, 1.9f, 0), GATE(1, 38, 2.4f, 10), SMALL(-14, 53, 2.4f, 90),
    GATE(-35, 32, 1.9f, 135), SMALL(-56, 11, 2.0f, 100), SMALL(-76, 22, 3.0f, 10), SMALL(-84, 42, 2.0f, 20),
    GATE(-72, 60, 4.0f, 280), SMALL(-54, 50, 5.6f, 235), ROOF(-35, 32, 6.7f, 225, 5), SMALL(-20, 10, 2.6f, 200), SMALL(-9, -9, 1.9f, 270),
};
static const thing_t CROSSOVER_THINGS[] = {
    { { { -35, 32, 4.8f }, { 4.9f, 4.9f, 0.2f }, 0 }, 0xa6a39c, BLOCK },
    BRIDGE(-30.6f, 32), BRIDGE(-39.4f, 32), BRIDGE(-35, 36.4f), BRIDGE(-35, 27.6f),
    PYLON(-14, 36), PYLON(-60, 30),
    { { { 28, 42, 4 }, { 6, 12, 4 }, 0 }, 0xbf8f70, HOUSE },
    { { { -36, 76, 4 }, { 10, 5, 4 }, 0.2f }, 0x9fb0be, HOUSE },
    { { { -36, -8, 3 }, { 7, 5, 3 }, -0.2f }, 0xc9b48e, HOUSE },
};

/* through the streets, a corner at every crossing, left and right in turn */
#define TOWER(x, y, h, rgb) { { { x, y, h }, { 9, 9, h }, 0 }, rgb, HOUSE }
static const gate_t DOWNTOWN[] = {
    GATE(0, 13, 1.9f, 0), GATE(0, 29, 2.2f, 0), GATE(-15, 43, 2.2f, 90), GATE(-30, 58, 2.2f, 0),
    GATE(-15, 73, 3.5f, 270), GATE(0, 88, 5.0f, 0), GATE(-15, 103, 5.0f, 90), SMALL(-45, 103, 2.0f, 90),
    TIGHT(-60, 88, 1.8f, 180), GATE(-60, 58, 6.0f, 180), SMALL(-75, 43, 2.0f, 90), TIGHT(-90, 28, 1.8f, 180),
    SMALL(-75, 13, 3.0f, 270), GATE(-45, 13, 1.9f, 270), TIGHT(-30, 28, 1.8f, 0), GATE(-15, 43, 6.4f, 270),
    GATE(0, 29, 6.4f, 180), SMALL(15, 13, 1.9f, 270), TIGHT(30, 28, 1.8f, 0), SMALL(30, 58, 3.0f, 0),
    SMALL(15, 73, 3.0f, 90), SMALL(0, 58, 2.0f, 180), GATE(15, 43, 1.9f, 270),
};
static const thing_t DOWNTOWN_THINGS[] = {
    TOWER(15, 28, 8, 0xb08a74), TOWER(-15, 28, 6, 0x9aa9b8), TOWER(-45, 28, 11, 0xc3b59c), TOWER(-75, 28, 7, 0xa98f80),
    TOWER(15, 58, 12, 0x8e9aa8), TOWER(-15, 58, 9, 0xbfa88c), TOWER(-45, 58, 7, 0x9c8577), TOWER(-75, 58, 13, 0x8fa0b2),
    TOWER(15, 88, 7, 0xc2b8a8), TOWER(-15, 88, 11, 0xa3806c), TOWER(-45, 88, 9, 0x94a3b0), TOWER(-75, 88, 6, 0xb9a48a),
    TOWER(-105, 43, 10, 0xa89a8c),
    SLIT_NS(-60, 88, 0x7d6a5c), SLIT_NS(-90, 28, 0x6c7884), SLIT_NS(-30, 28, 0x8a7a5e), SLIT_NS(30, 28, 0x6c7884),
};

/* between cliffs, up over a ledge, under an arch and down a shaft */
static const gate_t CANYON[] = {
    GATE(0, 15, 1.9f, 0), GATE(0, 36, 2.4f, 0), GATE(10, 56, 4.5f, 330), GATE(14, 78, 7.0f, 10), SMALL(2, 98, 4.0f, 60),
    SMALL(-20, 104, 2.0f, 95), GATE(-42, 94, 3.5f, 135), SMALL(-52, 72, 1.9f, 175), SMALL(-60, 50, 4.5f, 150),
    GATE(-80, 38, 8.5f, 100), DIVE(-98, 26, 8.5f, 180), SMALL(-96, 2, 1.9f, 190), SMALL(-82, -18, 2.6f, 250), GATE(-58, -22, 5.0f, 270),
    SMALL(-34, -34, 2.0f, 250), SMALL(-10, -36, 3.5f, 280), GATE(16, -30, 7.0f, 290), SMALL(38, -14, 2.0f, 330), TIGHT(46, 12, 1.8f, 0), GATE(42, 40, 1.9f, 20),
};
static const thing_t CANYON_THINGS[] = {
    { { { -50, 82, 7.2f }, { 12, 2.6f, 1.4f }, -0.2f }, 0xa9714c, BLOCK },
    { { { 0, 27, 7.0f }, { 11, 2.2f, 1.2f }, 0.1f }, 0xb27a52, BLOCK },
    SLIT_NS(46, 12, 0xa9714c),
};

/* a snake: up, down, up and down again, small gates left and right of each lane, and hairpins both ways */
static const gate_t SLALOM[] = {
    GATE(0, 15, 1.9f, 0),
    NARROW(4, 28, 1.6f, 0), NARROW(-4, 40, 1.6f, 0), NARROW(4, 52, 1.6f, 0), NARROW(-4, 64, 1.6f, 0),
    GATE(-11, 79, 3.4f, 90),
    NARROW(-26, 64, 1.6f, 180), NARROW(-18, 52, 1.6f, 180), NARROW(-26, 40, 1.6f, 180), NARROW(-18, 28, 1.6f, 180),
    GATE(-33, 13, 3.4f, 90),
    NARROW(-40, 28, 1.6f, 0), NARROW(-48, 40, 1.6f, 0), NARROW(-40, 52, 1.6f, 0), NARROW(-48, 64, 1.6f, 0),
    GATE(-55, 79, 3.4f, 90),
    NARROW(-70, 64, 1.6f, 180), NARROW(-62, 52, 1.6f, 180), NARROW(-70, 40, 1.6f, 180), NARROW(-62, 28, 1.6f, 180),
    GATE(-77, 13, 3.4f, 90),
    NARROW(-84, 28, 1.6f, 0), NARROW(-92, 40, 1.6f, 0), NARROW(-84, 52, 1.6f, 0), NARROW(-92, 64, 1.6f, 0),
    GATE(-88, 86, 1.9f, 0),
};
static const thing_t SLALOM_THINGS[] = {
    PYLON(0, 28), PYLON(0, 40), PYLON(0, 52), PYLON(0, 64),
    PYLON(-22, 64), PYLON(-22, 52), PYLON(-22, 40), PYLON(-22, 28),
    PYLON(-44, 28), PYLON(-44, 40), PYLON(-44, 52), PYLON(-44, 64),
    PYLON(-66, 64), PYLON(-66, 52), PYLON(-66, 40), PYLON(-66, 28),
    PYLON(-88, 28), PYLON(-88, 40), PYLON(-88, 52), PYLON(-88, 64),
    PYLON(-11, 66), PYLON(-33, 26), PYLON(-55, 66), PYLON(-77, 26),
    { { { 30, 44, 4 }, { 6, 16, 4 }, 0 }, 0xb7846a, HOUSE },
    { { { -36, 100, 4 }, { 18, 6, 4 }, 0 }, 0xc9b48e, HOUSE },
};

/* up round a tower to the right, a gate on each side, over its roof, straight down, and back the other way */
static const gate_t TOWERS[] = {
    GATE(0, 15, 1.9f, 0),
    SMALL(-20, 30, 3, 90), SMALL(-35, 45, 6, 0), SMALL(-20, 60, 9, 270), SMALL(-5, 45, 12, 180),
    SMALL(-20, 30, 15, 90), SMALL(-35, 45, 18, 0), ROOF(-20, 45, 21.9f, 270, 20),
    DIVE(12, 45, 12, 270), SMALL(38, 57, 6, 270), SMALL(53, 72, 8, 0), SMALL(38, 87, 10, 90), SMALL(23, 72, 12, 180),
    SMALL(38, 57, 14, 270), SMALL(53, 72, 16, 0), ROOF(38, 72, 18.0f, 90, 16), DIVE(8, 78, 9, 180),
    SMALL(25, 32, 2.0f, 200), SMALL(22, 4, 1.9f, 140),
};
static const thing_t TOWERS_THINGS[] = {
    { { { -20, 45, 10 }, { 7, 7, 10 }, 0 }, 0xb5a18c, HOUSE },
    { { { -72, 40, 13 }, { 7, 9, 13 }, 0.3f }, 0x8f9db0, HOUSE },
    { { { 38, 72, 8 }, { 6, 6, 8 }, 0 }, 0xc0b6a4, HOUSE },
    { { { -30, 96, 11 }, { 12, 6, 11 }, 0 }, 0x9a8f8a, HOUSE },
    { { { -50, -14, 6 }, { 10, 6, 6 }, 0 }, 0xb8a790, HOUSE },
};

/* through a tunnel, right about and over it, past a wall that slides across a gate, an arm that turns behind one, a
 * door that rises and falls */
#define CRATE(x, y, z, hx, hy, hz, rgb) { { { x, y, z }, { hx, hy, hz }, 0 }, rgb, BLOCK }
static const gate_t FOUNDRY[] = {
    GATE(0, 15, 1.9f, 0), TIGHT(0, 48, 1.6f, 0), GATE(16, 63, 2.2f, 270), SMALL(33, 50, 2.0f, 180), GATE(18, 34, 5.0f, 90),
    SMALLROOF(0, 34, 5.6f, 90, 3.9f), GATE(-24, 46, 2.2f, 0), SMALL(-40, 64, 2.0f, 90), DIVE(-62, 56, 7.5f, 180),
    SMALL(-60, 34, 1.8f, 180), TIGHT(-68, 14, 1.7f, 180), SMALL(-60, -8, 2.0f, 250), GATE(-40, -10, 1.9f, 270),
    GATE(-18, -16, 2.0f, 270), TIGHT(4, -26, 1.7f, 270), SMALL(20, -12, 2.0f, 0),
};
static const thing_t FOUNDRY_THINGS[] = {
    CRATE(-3, 28, 1.7f, 0.9f, 5.8f, 1.7f, 0x3f6f8f), CRATE(-3, 40, 1.7f, 0.9f, 5.8f, 1.7f, 0xa8502f),
    CRATE(3, 28, 1.7f, 0.9f, 5.8f, 1.7f, 0xb98a2e), CRATE(3, 40, 1.7f, 0.9f, 5.8f, 1.7f, 0x4e7a52),
    CRATE(0, 26, 3.65f, 3.9f, 1.2f, 0.25f, 0x77797c), CRATE(0, 34, 3.65f, 3.9f, 2.6f, 0.25f, 0x77797c),
    CRATE(0, 42, 3.65f, 3.9f, 1.2f, 0.25f, 0x77797c),
    CRATE(-26, 62, 1.3f, 3, 1.2f, 1.3f, 0xa8502f), CRATE(24, 72, 1.3f, 3, 1.2f, 1.3f, 0xb98a2e), CRATE(24, 72, 3.9f, 3, 1.2f, 1.3f, 0x3f6f8f),
    CRATE(-70, 40, 1.3f, 1.2f, 3, 1.3f, 0xb98a2e), CRATE(-30, 8, 1.3f, 3, 1.2f, 1.3f, 0x4e7a52),
    { { { -42, 38, 6 }, { 6, 8, 6 }, 0 }, 0x8c7466, HOUSE },
    { { { 52, 44, 5 }, { 7, 18, 5 }, 0 }, 0x9b8878, HOUSE },
    { { { -98, 40, 7 }, { 8, 18, 7 }, 0 }, 0x7f7a78, HOUSE },
    { { { -30, 98, 6 }, { 20, 7, 6 }, 0 }, 0x94806c, HOUSE },
    { { { 14, 96, 14 }, { 1.3f, 1.3f, 14 }, 0 }, 0xc4584a, POLE }, { { { 20, 96, 14 }, { 1.3f, 1.3f, 14 }, 0 }, 0xc4584a, POLE },
    SLIT_NS(-68, 14, 0x3f6f8f), SLIT_EW(4, -26, 0xa8502f),
};
static const mover_t FOUNDRY_MOVERS[] = {
    { { { 14.8f, 63, 2.2f }, { 1.1f, 0.2f, 1.7f }, FS_PI / 2 }, { 0, 3.2f, 0 }, 4.0f, 0 },         /* across the gate */
    { { { -18.5f, 49.5f, 2.2f }, { 6.3f, 0.2f, 0.2f }, 0 }, { 0, 0, 0 }, 6.0f, 1 },                /* round its post */
    { { { -41.2f, -10, 2.0f }, { 1.5f, 0.2f, 1.0f }, FS_PI / 2 }, { 0, 0, 2.6f }, 3.6f, 0 },       /* up and down, into the ground */
    { { { -19.2f, -16, 2.0f }, { 0.9f, 0.2f, 1.7f }, FS_PI / 2 }, { 0, 3.0f, 0 }, 3.0f, 0 },       /* and a quicker wall */
};

#define COUNT(a) a, (int)(sizeof a / sizeof a[0])
static const course_t COURSES[] = {
    { "Meadow", "Easy", "best.lap", COUNT(MEADOW), COUNT(MEADOW_THINGS), NULL, 0, 70, 0, 0, 1.0f, { 13.5f, 16, 21 }, THEME_DAY },
    { "Crossover", "Medium", "best-crossover.lap", COUNT(CROSSOVER), COUNT(CROSSOVER_THINGS), NULL, 0, 60, 0, 0, 1.0f, { 20, 25, 33 },
      { { 212, 222, 226 }, { 66, 132, 190 }, { 92, 142, 84 }, { 168, 140, 104 }, { 0.62f, 0.58f, 0.46f }, { 0.52f, 0.57f, 0.65f } } },
    { "Downtown", "Medium", "best-downtown.lap", COUNT(DOWNTOWN), COUNT(DOWNTOWN_THINGS), NULL, 0, 10, 1, 0, 0.9f, { 37, 45, 58 },
      { { 206, 210, 216 }, { 92, 126, 170 }, { 118, 122, 112 }, { 82, 84, 90 }, { 0.62f, 0.57f, 0.46f }, { 0.50f, 0.54f, 0.62f } } },
    { "Canyon", "Medium", "best-canyon.lap", COUNT(CANYON), COUNT(CANYON_THINGS), NULL, 0, 12, 1, 1, 1.2f, { 31, 39, 50 },
      { { 236, 208, 176 }, { 70, 124, 178 }, { 196, 142, 92 }, { 158, 104, 68 }, { 0.76f, 0.58f, 0.36f }, { 0.52f, 0.48f, 0.52f } } },
    { "Slalom", "Hard", "best-slalom.lap", COUNT(SLALOM), COUNT(SLALOM_THINGS), NULL, 0, 70, 1, 0, 0.9f, { 32, 39, 50 },
      { { 214, 214, 206 }, { 72, 122, 184 }, { 150, 138, 62 }, { 150, 112, 78 }, { 0.70f, 0.56f, 0.36f }, { 0.50f, 0.53f, 0.60f } } },
    { "Towers", "Hard", "best-towers.lap", COUNT(TOWERS), COUNT(TOWERS_THINGS), NULL, 0, 45, 0, 0, 0.8f, { 36, 44, 56 },
      { { 236, 186, 150 }, { 70, 84, 150 }, { 92, 112, 66 }, { 140, 108, 88 }, { 0.80f, 0.46f, 0.24f }, { 0.48f, 0.46f, 0.60f } } },
    { "Foundry", "Extreme", "best-foundry.lap", COUNT(FOUNDRY), COUNT(FOUNDRY_THINGS), COUNT(FOUNDRY_MOVERS), 16, 0, 0, 0.7f, { 30, 36, 46 },
      { { 222, 200, 172 }, { 104, 134, 170 }, { 176, 146, 98 }, { 118, 100, 84 }, { 0.72f, 0.56f, 0.38f }, { 0.52f, 0.50f, 0.52f } } },
};
#undef COUNT
#endif
