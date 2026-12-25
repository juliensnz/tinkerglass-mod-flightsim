// SPDX-License-Identifier: GPL-3.0-or-later
/* What Betaflight's scheduler, core.c and drivers do around its filters, PIDs and mixer, as far as a sim needs it. */
#include <math.h>
#include <string.h>

#include "platform.h"
#include "build/debug.h"
#include "common/maths.h"
#include "config/config.h"
#include "config/feature.h"
#include "drivers/accgyro/accgyro_virtual.h"
#include "drivers/accgyro/gyro_sync.h"
#include "drivers/motor.h"
#include "fc/controlrate_profile.h"
#include "fc/core.h"
#include "fc/rc.h"
#include "fc/rc_controls.h"
#include "fc/rc_modes.h"
#include "fc/runtime_config.h"
#include "flight/autopilot.h"
#include "flight/failsafe.h"
#include "flight/imu.h"
#include "flight/mixer.h"
#include "flight/mixer_init.h"
#include "flight/pid.h"
#include "flight/pid_init.h"
#include "io/beeper.h"
#include "pg/autopilot.h"
#include "pg/motor.h"
#include "pg/pg.h"
#include "pg/pg_ids.h"
#include "pg/rx.h"
#include "rx/rx.h"
#include "scheduler/scheduler.h"
#include "sensors/acceleration.h"
#include "sensors/battery.h"
#include "sensors/gyro.h"
#include "sensors/gyro_init.h"
#include "sensors/sensors.h"

#include "../src/fc.h"

/* ---- what the parts left out would have been to those that are here ---- */

float rcCommand[4];
float rcData[MAX_SUPPORTED_RC_CHANNEL_COUNT];
rxRuntimeState_t rxRuntimeState;
acc_t acc;
int16_t debug[DEBUG16_VALUE_COUNT];
uint8_t debugMode;
uint8_t detectedSensors[SENSOR_INDEX_COUNT];
uint8_t detectedGyros[GYRO_COUNT];
pidProfile_t *currentPidProfile;
const batteryProfile_t *currentBatteryProfile;

/* all zero, as most of them are by default; no flight changes them */
systemConfig_t systemConfig_System;
autopilotConfig_t autopilotConfig_System;
flight3DConfig_t flight3DConfig_System;
accelerometerConfig_t accelerometerConfig_System;
rcControlsConfig_t rcControlsConfig_System;

static uint32_t now;            /* us */
static int raised;              /* the throttle was, since it is armed */

uint32_t micros(void) { return now; }
uint32_t millis(void) { return now / 1000; }
void delay(uint32_t ms) { UNUSED(ms); }
void beeper(beeperMode_e mode) { UNUSED(mode); }
void beeperConfirmationBeeps(uint8_t n) { UNUSED(n); }
void parseRcChannels(const char *map, rxConfig_t *c) { UNUSED(map); UNUSED(c); }
void writeEEPROM(void) {}
void disarm(flightLogDisarmReason_e reason) { UNUSED(reason); }
void schedulerResetTaskStatistics(taskId_e id) { UNUSED(id); }
void schedulerIgnoreTaskStateTime(void) {}
uint32_t fnv_update(uint32_t hash, const void *data, uint32_t length) { UNUSED(data); UNUSED(length); return hash; }     /* for its EEPROM */
const mixer_t mixers[MIXER_CUSTOM_TRI + 1];      /* only whether they have servos: none does */
uint16_t getAverageSystemLoadPercent(void) { return 0; }
uint16_t getBatterySagCellVoltage(void) { return 420; }
static const lowVoltageCutoff_t no_cutoff = { .enabled = false, .percentage = 100 };
const lowVoltageCutoff_t *getLowVoltageCutoff(void) { return &no_cutoff; }
uint16_t gyroSetSampleRate(gyroDev_t *gyro) { UNUSED(gyro); return VIRTUAL_GYRO_SAMPLE_RATE_HZ; }
bool wasThrottleRaised(void) { return raised; }
bool failsafeIsActive(void) { return false; }
bool isRxReceivingSignal(void) { return true; }
bool isAirmodeEnabled(void) { return featureIsEnabled(FEATURE_AIRMODE); }
bool isCrashFlipModeActive(void) { return false; }
bool isLaunchControlActive(void) { return false; }
bool IS_RC_MODE_ACTIVE(boxId_e box) { UNUSED(box); return false; }
bool autopilotYawControlActive(void) { return false; }
float autopilotGetYawRate(void) { return 0; }
bool autopilotIsLanding(void) { return false; }
bool isBelowLandingAltitude(void) { return false; }
void motorWriteAll(float *values) { UNUSED(values); }

/* The motors take 0..1 here, and turn from motorIdle on while it is armed */
void motorInitEndpoints(const motorConfig_t *c, float limit, float *low, float *high, float *off, float *high3d, float *low3d)
{
    *off = 0;
    *low = c->motorIdle * 0.0001f;
    *high = *low + (1 - *low) * limit;
    *high3d = *low3d = 0;
}

/* ---- fc.h ---- */

/* The sim's own curve, rate * (1 - expo + expo * s^2), as near as Betaflight's "actual" rates come to it */
static void rates(controlRateConfig_t *c, float max, float expo)
{
    c->rates_type = RATES_TYPE_ACTUAL;
    for (int i = 0; i < 3; i++) {
        c->rcRates[i] = lrintf(max * (1 - expo) / 10);
        c->rates[i] = lrintf(max / 10);
        c->rcExpo[i] = 0;
    }
}

void fc_start(float rate_max, float expo, int angle)
{
    pgResetAll();
    currentPidProfile = pidProfilesMutable(0);
    loadControlRateProfile();
    rates(currentControlRateProfile, rate_max, expo);
    gyroInit();
    gyroSetTargetLooptime(1);
    flightModeFlags = 0;
    if (angle) ENABLE_FLIGHT_MODE(ANGLE_MODE);
    mixerInit(MIXER_QUADX);
    fc_reset();
}

void fc_sticks(const fc_sticks_t *s)
{
    rcData[ROLL] = s->roll;
    rcData[PITCH] = s->pitch;
    rcData[YAW] = s->yaw;
    /* mincheck, below which it is no throttle at all, is there for radios that do not quite reach the end */
    const float low = rcUsToNorm(rxConfig()->mincheck);
    rcData[THROTTLE] = s->throttle > 0 ? low + s->throttle * (1 - low) : -1;
    updateRcRefreshRate(now, true);
    updateRcCommands();
}

/* World to body as a quaternion, for Betaflight's own idea of where up is */
static void lies(const float m[3][3])
{
    const float f = m[0][0], l = m[1][1], u = m[2][2];
    float q[4] = { 1 + f + l + u, 1 + f - l - u, 1 - f + l - u, 1 - f - l + u };
    int k = 0;
    for (int i = 1; i < 4; i++) if (q[i] > q[k]) k = i;
    const float a = sqrtf(q[k]) / 2, d = 1 / (4 * a);
    const float yz = m[1][2] , zy = m[2][1], xz = m[0][2], zx = m[2][0], xy = m[0][1], yx = m[1][0];
    const float p[4][4] = {
        { a, (yz - zy) * d, (zx - xz) * d, (xy - yx) * d },
        { (yz - zy) * d, a, (xy + yx) * d, (zx + xz) * d },
        { (zx - xz) * d, (xy + yx) * d, a, (yz + zy) * d },
        { (xy - yx) * d, (zx + xz) * d, (yz + zy) * d, a },
    };
    imuSetAttitudeQuat(p[k][0], p[k][1], p[k][2], p[k][3]);
}

void fc_step(const float gyro[3], const float att[3][3], int armed, float out[4])
{
    now += 1000000 / FC_HZ;
    if (armed) ENABLE_ARMING_FLAG(ARMED);
    else { DISABLE_ARMING_FLAG(ARMED); raised = 0; }
    int16_t raw[3];
    for (int i = 0; i < 3; i++) raw[i] = lrintf(constrainf(gyro[i] / VIRTUAL_GYRO_SCALE, -32767, 32767));
    virtualGyroSet(virtualGyroDev, raw[0], raw[1], raw[2]);
    gyroUpdate();
    gyroFiltering(now);
    if (FLIGHT_MODE(ANGLE_MODE)) lies(att);

    /* processRx() of core.c: the integral waits for the take-off */
    const float throttle = (rcData[THROTTLE] + 1) / 2;
    if (armed && throttle * 100 >= rxConfig()->airModeActivateThreshold) raised = 1;
    const bool flies = armed && ((isAirmodeEnabled() && raised) || rcData[THROTTLE] >= rcUsToNorm(rxConfig()->mincheck));
    pidSetItermReset(!flies);
    pidStabilisationState(flies || currentPidProfile->pidAtMinThrottle ? PID_STABILISATION_ON : PID_STABILISATION_OFF);

    processRcCommand();
    pidController(currentPidProfile, now);
    mixTable(now);
    for (int i = 0; i < 4; i++) out[i] = armed ? constrainf(motor[i], 0, 1) : 0;
}

void fc_reset(void)
{
    raised = 0;
    gyroInitFilters();
    pidInit(currentPidProfile);
    initRcProcessing();
    mixerInitProfile();
    /* the smoothing of the sticks still has the last ones in it: a moment disarmed, lying still */
    static const float none[3], level[3][3] = { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 } };
    float out[4];
    for (int i = 0; i < FC_HZ / 5; i++) {
        if (i % 20 == 0) fc_sticks(&(fc_sticks_t){ 0 });
        fc_step(none, level, 0, out);
    }
    pidResetIterm();
}
