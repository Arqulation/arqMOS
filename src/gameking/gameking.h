/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once

#include "../w65c02.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// TimeTop's GameKing (48x32) and GameKing 3 (160x160, colour): a Sitronix ST2204, which is a 65C02 with 10 KiB of
// RAM, a 512 KiB ROM (the BIOS and its built-in games), banking, timers, DMA, an LCD controller and a DAC, and a
// cartridge of up to 1 MiB. After MAME's st2204, st2xxx (AJR, BSD-3-Clause) and gameking (Peter Trauner,
// AJR; GPL-2.0-or-later) drivers.

enum {
	GK_WIDTH = 48, GK_HEIGHT = 32, GK3_WIDTH = 160, GK3_HEIGHT = 160,
	GK_CLOCK = 6000000, GK3_CLOCK = 8000000,
	GK_BIOS_SIZE = 0x80000, GK_CART_MOST = 0x100000,
};
#define GK_FPS 60.0
// The sound comes out at the clock / 128.
enum { GK_SOUND_DIVIDER = 128 };

// Buttons (set when pressed), as the ports have them.
enum { GK_SELECT = 1, GK_START = 2, GK_A = 4, GK_B = 8, GK_UP = 16, GK_DOWN = 32, GK_LEFT = 64, GK_RIGHT = 128 };

// All of the machine a state holds.
struct GkMachine {
	uint64_t now;
	// When each happens next, 0 for never: timers 0 and 1, the DAC's or PSG's reload, the LCD's frame
	uint64_t timer[2], psgNext, lcdNext;
	// The base timers count the 32768 Hz crystal from when each was enabled
	uint64_t baseStart[5];
	uint32_t baseCount[5];
	// The prescaler: its count when stopped, and when it was started
	uint64_t prescalerStarted;
	uint32_t prescalerBase;
	uint32_t lcdPeriod;
	int32_t dacSum, dacCycles;
	uint16_t pc;
	uint8_t a, x, y, s, p;
	uint8_t waiting, stopped, serving;
	uint16_t irr, prr, drr, dmr, ireq, iena, dms, dmd, lssa, psg[2];
	uint8_t portOut[7], portControl[7], portSelect[7], portFunction[2], pmcr;
	uint8_t baseEnable, baseStatus, prs, tmode[2], tcount[2], tload[2];
	uint8_t psgc, vol, dac, dcnth, sys, misc;
	uint8_t lcd[12];
	uint8_t serial[0x18];
	uint8_t buttons, level;
	uint8_t ram[0x2800];
	// The GameKing 3's
	uint8_t work[0x8000];
};

struct GameKing {
	struct GkMachine m;
	struct W65c02 cpu;
	bool three;
	uint32_t clock;
	uint8_t* rom;
	uint32_t romSize;
	uint8_t bios[GK_BIOS_SIZE];
	uint64_t next;
	// The picture as the LCD has it, 0 lightest: one shade a pixel (the GameKing 3's 160x80 of them)
	uint8_t picture[160 * 80];
	int16_t sound[2048];
	int soundFrames;
	void (*trace)(struct GameKing* gk, bool write, uint32_t address, uint8_t data);
};

bool gkLoad(struct GameKing* gk, bool three, const uint8_t* bios, const uint8_t* rom, size_t size);
// A cartridge's console by its header: 1 the GameKing's, 3 the GameKing 3's, 0 neither's.
int gkCartridge(const uint8_t* rom, size_t size);
// The GameKing 3's picture through its LCD's colour filter, RGB565, 160x160.
void gkColors(const struct GameKing* gk, uint16_t* out);
void gkUnload(struct GameKing* gk);
void gkReset(struct GameKing* gk);
void gkRunFrame(struct GameKing* gk, uint8_t buttons);
size_t gkStateSize(void);
void gkSave(const struct GameKing* gk, void* out);
bool gkLoadState(struct GameKing* gk, const void* in, size_t size);
