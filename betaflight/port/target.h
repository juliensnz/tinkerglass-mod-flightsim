// SPDX-License-Identifier: GPL-3.0-or-later
/* A flight controller that only holds rates and angles: a virtual gyro, four motors, no ports. After Betaflight's
 * src/platform/SIMULATOR/target/SITL/target.h. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "common/utils.h"
#include "drivers/serial_uart_types.h"

#define TARGET_BOARD_IDENTIFIER "SITL"
#define SYSTEM_HSE_MHZ 0
#define DEFAULT_CPU_OVERCLOCK 1
#define DMA_RAM
#define DMA_RW_AXI
#define DMA_RAM_R
#define DMA_RAM_W
#define DMA_RAM_RW
#define DMA_DATA_ZERO_INIT
#define DMA_DATA
#define STATIC_DMA_DATA_AUTO
#define EEPROM_SIZE 32768
#define U_ID_0 0
#define U_ID_1 1
#define U_ID_2 2
#define USABLE_TIMER_CHANNEL_COUNT 0
#define DEFAULT_FEATURES 0
#define DEFAULT_RX_FEATURE 0
#define ENABLE_RX_UDP 0

#define USE_ACC
#define USE_VIRTUAL_ACC
#define USE_GYRO
#define USE_VIRTUAL_GYRO
#define VIRTUAL_GYRO_SCALE GYRO_SCALE_2000DPS
#define VIRTUAL_GYRO_SAMPLE_RATE_HZ 2000        /* two of its steps to one of the sim */
#define USE_PARAMETER_GROUPS
#define USE_PWM_OUTPUT
#define USE_QUAD_MIXER_ONLY
#define USE_SERIALRX                            /* only for its rx settings */

#undef USE_STACK_CHECK
#undef USE_GYRO_OVERFLOW_CHECK
#undef USE_YAW_SPIN_RECOVERY
#undef USE_GYRO_REGISTER_DUMP
#undef USE_LAUNCH_CONTROL
#undef USE_RUNAWAY_TAKEOFF
#undef USE_PERSISTENT_STATS
#undef USE_RCDEVICE
#undef USE_VCP
#undef USE_OSD
#undef USE_RX_MSP
#undef USE_RX_PPM
#undef USE_RX_PWM
#undef USE_LED_STRIP
#undef USE_RESOURCE_MGMT
#undef USE_CMS
#undef USE_VTX_COMMON
#undef USE_VTX_CONTROL
#undef USE_CAMERA_CONTROL

typedef enum { DISABLE = 0, ENABLE = !DISABLE } FunctionalState;
typedef enum { TEST_IRQ = 0 } IRQn_Type;
typedef struct { void *test; } DMA_TypeDef;
typedef struct { void *test; } DMA_Channel_TypeDef;
typedef struct { void *test; } DMA_InitTypeDef;
struct i2cResource_s;
struct spiResource_s;
struct quadSpiResource_s;
struct octoSpiResource_s;
