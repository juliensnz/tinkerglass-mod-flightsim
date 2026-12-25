// SPDX-License-Identifier: GPL-3.0-or-later
/* Stands before Betaflight's own platform.h: what its Makefile would pass, and the target (target.h). */
#pragma once
#include <strings.h>

#define SITL                    /* the target closest to this one */
#define SIMULATOR_BUILD
#define TARGET_FLASH_SIZE 2048
#define __FORKNAME__ "betaflight"
#define __TARGET__ "SITL"
#define __MCU_NAME__ "SIMULATOR"
#define __REVISION__ "2026.12.2"
#define __FC_VERSION__ "2026.12.2"
#define FC_VERSION_PATCH_LEVEL 2

#ifndef __APPLE__               /* port/pg/pg.h; here for pg.c, which does not see that */
#define __pg_registry_start __start_pg_registry
#define __pg_registry_end __stop_pg_registry
#define __pg_resetdata_start __start_pg_resetdata
#define __pg_resetdata_end __stop_pg_resetdata
#endif

#define NOINLINE __attribute__((noinline))
#include "target/common_pre.h"
#include "platform/platform.h"
#include "target.h"
#include "target/common_post.h"
#include "target/common_defaults_post.h"
