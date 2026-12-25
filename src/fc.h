// SPDX-License-Identifier: AGPL-3.0-or-later
/* Betaflight as the flight controller: its own filters, rates, PIDs and mixer, called step by step. There is one of
 * it, as in a quad. This file knows nothing of Betaflight; betaflight/fc.c is the other side. */
#ifndef FS_FC_H
#define FS_FC_H

#define FC_HZ 2000

typedef struct { float roll, pitch, yaw, throttle; } fc_sticks_t;       /* -1..1: right, forward, right; throttle 0..1 */

/* Betaflight's defaults, with these rates (deg/s at full stick; expo 0..1, as in sim.h) and angle or acro mode */
void fc_start(float rate_max, float expo, int angle);
/* As if just switched on: no memory of the flight before */
void fc_reset(void);
/* A new frame from the radio */
void fc_sticks(const fc_sticks_t *s);
/* 1/FC_HZ further. gyro: deg/s, right side down, nose down, counterclockwise. att: the body's axes in the world, as
 * rows (forward, left, up) of (north, west, up); needed in angle mode only. motor: rear right, front right, rear left,
 * front left; 0..1 */
void fc_step(const float gyro[3], const float att[3][3], int armed, float motor[4]);
#endif
