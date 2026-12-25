/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef ARQ_MOS_ROMS_H
#define ARQ_MOS_ROMS_H

// The computers' ROMs: MAME's files, known by their contents, loose in the system folder or in MAME's sets there (or in
// its mame/bios folder)

#include "libretro.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// sets are the archives to look in, up to a NULL
bool romsRead(retro_environment_t environment, const char* const* sets, const char* name, uint32_t crc, uint8_t* out, size_t size);

#endif
