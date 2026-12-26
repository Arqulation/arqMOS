/* Copyright (c) 2026 Magnominus
 * SPDX-License-Identifier: GPL-2.0-or-later */

// What arqMOS adds to the shared app (app-hooks.h has what each hook is for).

#include "app-hooks.h"
#include "rc_consoles.h"

#include <string.h>

// A Gamate cartridge begins with its header's "COPYRIGHT BIT CORPORATION" (at byte 5), and a
// CreatiVision one is under 16 KiB or 18 KiB, sizes no Supervision game has (its smallest are 16 KiB):
// RetroAchievements has no console for either. A disk is an Apple II's: a .woz by its header, the rest by
// their sizes, which no cartridge has. Any other game here is a Supervision's.
static uint32_t cheevosConsole(const uint8_t* data, size_t size) {
	if ((size >= 4 && (!memcmp(data, "WOZ1", 4) || !memcmp(data, "WOZ2", 4) || !memcmp(data, "2IMG", 4))) || size == 143360 || size == 232960 ||
		size == 116480 || size == 819200) {
		return RC_CONSOLE_APPLE_II;
	}
	// (A BBC Micro's or Electron's disk: it has no console either)
	if ((size >= 0x700 && !memcmp(data + 0x201, "Hugo", 4)) || (size >= 4 && !memcmp(data, "FSD", 3)) || size == 102400 || size == 204800 || size == 409600) {
		return RC_CONSOLE_UNKNOWN;
	}
	// (Nor do its or the Electron's tapes and cartridges: a .uef, packed or not, and Acorn's header for a ROM)
	if (size >= 0x1000 && (!memcmp(data, "UEF File!", 10) || (data[0] == 0x1F && data[1] == 0x8B) || !memcmp(data + data[7], "\0(C)", 4))) {
		return RC_CONSOLE_UNKNOWN;
	}
	bool const gamate = size >= 30 && !memcmp(data + 5, "COPYRIGHT BIT CORPORATION", 25);
	// (Nor for a GameKing, whose cartridges have their maker's name)
	if (size >= 0x8000 && !memcmp(data + 0x1A, "GZ Daidaixing", 13)) {
		return RC_CONSOLE_UNKNOWN;
	}
	bool const creativision = size < 0x4000 || size == 0x4800;
	return gamate || creativision ? RC_CONSOLE_UNKNOWN : RC_CONSOLE_SUPERVISION;
}

const struct AppHooks appHooks = {
	.cheevosConsole = cheevosConsole,
};
