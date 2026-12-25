// SPDX-License-Identifier: AGPL-3.0-or-later
/* A 5" freestyle quad on six cells: 700 g, motors of 1950 rpm/V, propellers of 5.1x4.9. The numbers are what such a
 * quad is known for (some 1.5 kg of thrust and 30000 rpm a motor, hovering at a quarter of the throttle), not measured
 * on one. */
#include <string.h>

#include "fc.h"
#include "quad.h"

#define ARM 0.078f              /* m: of each motor from the middle, along both axes */
#define ROLL_I 0.0026f          /* kg m^2 */
#define PITCH_I 0.0032f
#define YAW_I 0.0050f
#define VOLTS 24.4f             /* the battery's, without load */
#define BATTERY_R 0.014f        /* ohm */
#define KT 0.0049f              /* Nm/A, and V s/rad: 1950 rpm/V */
#define MOTOR_R 0.19f           /* with the controller's and iron's losses */
#define ROTOR_I 5.0e-6f         /* kg m^2: a bell and a propeller */
#define LIFT 1.6e-6f            /* N s^2: thrust = LIFT * w^2, standing still */
#define PULL 2.05e-8f           /* Nm s^2: what it takes to turn the propeller so fast */
#define PITCH_SPEED 0.0235f     /* m/rad: moving along its axis that fast it lifts no more */
#define SIDE_DRAG 2.2e-5f       /* N s^2/(m rad): the propellers' drag across their axes */
#define FRONT 0.0060f           /* kg/m: half the air's density * area * drag coefficient, seen from the front */
#define SIDE 0.0080f
#define TOP 0.0170f

static const struct { float x, y, turn; } MOTOR[4] = {      /* turn: +1 is counterclockwise from above */
    { ARM, -ARM, -1 }, { ARM, ARM, 1 }, { -ARM, -ARM, 1 }, { -ARM, ARM, -1 },
};

void quad_init(float rate_max, float expo, int angle) { fc_start(rate_max * (180 / FS_PI), expo, angle); }

void quad_reset(rotors_t *q) {
    memset(q, 0, sizeof *q);
    q->seed = 1;
    q->volts = VOLTS;
    q->held_t = 1;
    fc_reset();
}

static float random1(rotors_t *q) {                           /* -1..1 */
    q->seed = q->seed * 1103515245u + 12345u;
    return (float)(q->seed >> 16 & 0x7fff) / 16383.5f - 1;
}

/* The radio's frames come to the sim once a picture: a change is a new one, and without any there still are some */
static void listen(rotors_t *q, const float sticks[4], float dt) {
    q->held_t += dt;
    if (!memcmp(q->held, sticks, sizeof q->held) && q->held_t < 0.0195f) return;
    memcpy(q->held, sticks, sizeof q->held);
    q->held_t = 0;
    fc_sticks(&(fc_sticks_t){ sticks[0], sticks[1], sticks[2], sticks[3] });
}

v3 quad_step(rotors_t *q, const m3 *m, v3 v, v3 *w, const float sticks[4], int armed, float dt) {
    const int n = (int)(dt * FC_HZ + 0.5f);
    const float h = dt / (float)n;
    const v3 air = v3_of(dot(v, m->r), dot(v, m->f), dot(v, m->u));      /* its speed along its own axes */
    listen(q, sticks, dt);

    /* Sinking into the air it pushed down itself it shakes; moving sideways it leaves that behind */
    const float sinks = clampf((-air.z - 1.5f) / 4, 0, 1) * clampf(1 - (hypotf(air.x, air.y) - 4) / 8, 0, 1);
    q->gust += (sinks - q->gust) * dt / 0.08f;

    const float att[3][3] = { { m->f.y, -m->f.x, m->f.z }, { -m->r.y, m->r.x, -m->r.z }, { m->u.y, -m->u.x, m->u.z } };
    v3 force = v3_of(0, 0, 0);
    for (int k = 0; k < n; k++) {
        const float gyro[3] = { w->y * (180 / FS_PI), -w->x * (180 / FS_PI), w->z * (180 / FS_PI) };
        float drive[4], amps = 0, lift = 0, all = 0, spin = 0;
        v3 torque = v3_of(0, 0, 0);
        fc_step(gyro, att, armed, drive);
        for (int i = 0; i < 4; i++) {
            const float x = MOTOR[i].x, y = MOTOR[i].y, turn = MOTOR[i].turn, rev = q->w[i];
            const float up = air.z + w->x * y - w->y * x;               /* this propeller's own way along its axis */
            const float bite = clampf(1 - up / (rev * PITCH_SPEED + 1), 0, 1.35f);
            q->wash[i] += (random1(q) - q->wash[i]) * h / 0.012f;
            const float t = LIFT * rev * rev * bite * (1 + 2.2f * q->gust * q->wash[i]);
            const float drag = PULL * rev * rev * (0.35f + 0.65f * bite);
            const float a = armed ? (drive[i] * q->volts - KT * rev) / MOTOR_R : 0;
            const float pull = KT * a - drag - (rev > 0 ? 2e-4f : 0);
            const float next = fmaxf(0, rev + pull / ROTOR_I * h);
            amps += drive[i] * a;
            lift += t;
            all += rev;
            spin += turn * rev;
            torque.x += t * y;
            torque.y -= t * x;
            torque.z -= turn * (drag + ROTOR_I * (next - rev) / h);     /* it pushes itself round the other way */
            q->w[i] = next;
        }
        q->volts += (VOLTS - BATTERY_R * fmaxf(0, amps) - q->volts) * h / 0.01f;
        /* the turning propellers are a gyroscope when they do not cancel out */
        const float gyroscope = ROTOR_I * spin;
        torque.x -= w->y * gyroscope;
        torque.y += w->x * gyroscope;
        const v3 l = v3_of(PITCH_I * w->x, ROLL_I * w->y, YAW_I * w->z), turned = cross(*w, l);
        w->x += (torque.x - turned.x - 6e-4f * w->x) / PITCH_I * h;
        w->y += (torque.y - turned.y - 6e-4f * w->y) / ROLL_I * h;
        w->z += (torque.z - turned.z - 6e-4f * w->z) / YAW_I * h;
        force = add(force, v3_of(-SIDE_DRAG * all * air.x, -SIDE_DRAG * all * air.y, lift));
        q->thrust = lift;
    }
    force = mul(force, 1 / (float)n);
    const float speed = len(air);
    force = sub(force, v3_of(SIDE * speed * air.x, FRONT * speed * air.y, TOP * speed * air.z));
    return mul(add(add(mul(m->r, force.x), mul(m->f, force.y)), mul(m->u, force.z)), 1 / QUAD_MASS);
}
