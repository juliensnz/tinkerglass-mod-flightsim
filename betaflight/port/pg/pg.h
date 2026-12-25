// SPDX-License-Identifier: GPL-3.0-or-later
/* Betaflight finds its groups of settings by a linker script. A section whose name is a C name needs none: the linker
 * itself says where it begins and ends (port/platform.h). On a Mac Betaflight does just that already. */
#include_next "pg/pg.h"

#undef PG_REGISTER_ATTRIBUTES
#undef PG_RESETDATA_ATTRIBUTES
#ifdef __clang__
#define FS_TABLE no_sanitize("address")         /* which would put gaps between a table's entries; gcc leaves sections alone */
#else
#define FS_TABLE used
#endif
#ifdef __APPLE__
#define PG_REGISTER_ATTRIBUTES __attribute__((section("__DATA,__pg_registry"), used, FS_TABLE, aligned(8)))
#define PG_RESETDATA_ATTRIBUTES __attribute__((section("__DATA,__pg_resetdata"), used, FS_TABLE, aligned(2)))
#else
#if defined(__has_attribute) && defined(__clang__)
#define FS_KEEP retain, FS_TABLE                /* through --gc-sections */
#else
#define FS_KEEP FS_TABLE
#endif
#define PG_REGISTER_ATTRIBUTES __attribute__((section("pg_registry"), used, FS_KEEP, aligned(8)))
#define PG_RESETDATA_ATTRIBUTES __attribute__((section("pg_resetdata"), used, FS_KEEP, aligned(2)))
#endif
