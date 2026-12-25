// SPDX-License-Identifier: GPL-3.0-or-later
/* The "microcontroller": none of its parts. From Betaflight's src/platform/SIMULATOR. */
#pragma once
#define ENABLE_SIMULATOR 1
#define IOCFG_OUT_PP 0
#define IOCFG_OUT_OD 0
#define IOCFG_AF_PP 0
#define IOCFG_AF_OD 0
#define IOCFG_IPD 0
#define IOCFG_IPU 0
#define IOCFG_IN_FLOATING 0
#define SPIDEV_COUNT 0
#define I2CDEV_COUNT 0
#define SERIAL_TRAIT_PIN_CONFIG 0
#define GYRO_COUNT 1
typedef void *ADC_TypeDef;
