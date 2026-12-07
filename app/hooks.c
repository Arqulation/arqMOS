/* Copyright (c) 2026 Magnominus
 * SPDX-License-Identifier: GPL-2.0-or-later */

// What arqMOS adds to the shared app (app-hooks.h has what each hook is for).

#include "app-hooks.h"
#include "rc_consoles.h"

#include <string.h>

// A Gamate cartridge begins with its header's "COPYRIGHT BIT CORPORATION" (at byte 5), and a
// CreatiVision one is under 16 KiB or 18 KiB, sizes no Supervision game has (its smallest are 16 KiB):
// RetroAchievements has no console for either. Any other game here is a Supervision's.
static uint32_t cheevosConsole(const uint8_t* data, size_t size) {
	bool const gamate = size >= 30 && !memcmp(data + 5, "COPYRIGHT BIT CORPORATION", 25);
	bool const creativision = size < 0x4000 || size == 0x4800;
	return gamate || creativision ? RC_CONSOLE_UNKNOWN : RC_CONSOLE_SUPERVISION;
}

const struct AppHooks appHooks = {
	.cheevosConsole = cheevosConsole,
};
