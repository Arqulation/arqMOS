/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef ARQ_MOS_BBC_H
#define ARQ_MOS_BBC_H

#define MC6845_INTERLACE 1
#include "acorn/acorntape.h"
#include "i8271.h"
#include "m6502.h"
#include "m6522.h"
#include "mc6845.h"
#include "sn76489.h"
#include "wd179x.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// The BBC Micro Model B: a 6502 at 2 MHz that waits for the 1 MHz side's chips, 32 KiB of RAM, sixteen 16 KiB
// sideways ROM slots, a 6845 and Acorn's video ULA (or the SAA5050 teletext chip in Mode 7) for the picture, two
// 6522s, an SN76489 for the sound, a uPD7002 for the joysticks, a 6850 and Acorn's serial ULA for
// the cassettes (what's saved to one is lost), and Acorn's disk upgrade, an Intel 8271.
//
// And the Master 128: a 65C02, 128 KiB of RAM with a second screen's and four sideways banks', a clock whose chip keeps the
// settings, and a WD1770 for the disks.

enum { BBC_BANK = 0x4000, BBC_FONT_SIZE = 960 };
// The picture, in the ULA's 16 MHz dots and half lines. Each dot is a colour, 0 to 7: red 1, green 2, blue 4
enum { BBC_WIDTH = 704, BBC_HEIGHT = 544 };
enum { BBC_CLOCK = 2000000, BBC_SAMPLE_RATE = 50000, BBC_MAX_SAMPLES = 1200 };

struct BbcRoms {
	uint8_t os[BBC_BANK];
	uint8_t banks[16][BBC_BANK];
	uint8_t ram[16];                // the slot holds RAM
	uint8_t font[BBC_FONT_SIZE];    // the SAA5050's
};

struct Bbc {
	struct BbcRoms roms;
	// From here on, a save state
	struct M6502 cpu;
	struct M6522 system, user;
	struct Mc6845 crtc;
	struct Sn76489 psg;
	uint8_t ram[0x8000];
	uint64_t cycles;                // of 2 MHz
	uint8_t bank;                   // the sideways slot chosen
	uint8_t latch;                  // IC32: bit 0 the sound chip's write, 3 the keyboard's scan, 4 and 5 the screen's wrap
	uint8_t keyColumn, keyLevel;    // the keyboard's own scan, and whether it has found a key (CA2)
	uint64_t viaAt;                 // the 1 MHz cycle the VIAs have got to
	int32_t viaSpan;                // and how many more they may be left for
	// The video ULA
	uint8_t control, palette[16], colours[16];
	uint8_t cursor;                 // the cursor's four characters still to come
	// The beam: dots since the last horizontal sync, lines since the vertical
	uint16_t x, y;
	uint8_t hsync, vsync, shown;
	// The SAA5050, along a line and down the frame
	struct BbcTeletext {
		uint8_t colour, back, graphics, separated, flash, doubled, hold, held, heldSeparated;
		uint8_t line, lower, anyDoubled, frames;
	} text;
	struct BbcSerial {
		// The serial ULA: its register, the 1s in a row, and the tape
		uint8_t ula, ones, carrier;
		struct AcornTape tape;
		// The 6850
		uint8_t control, data, full, lost, frame, parity, carrierSeen, statusRead;
		uint8_t bit, wait, odd;     // the bit of a byte it's at (0 for none), and the tape's bits until the next
		uint16_t shift;
		uint32_t sending;           // cycles until it can take another byte to send
	} serial;
	struct I8271 fdc;
	uint8_t fdcNmi;                 // its interrupt as the processor last had it
	// The uPD7002: the channel, the result, and the cycle it's ready at (0 for none coming)
	uint8_t adcControl;
	uint16_t adcValue;
	uint64_t adcAt;
	uint32_t soundSum, soundCount;
	uint64_t soundAt;               // the cycle the sound chip has got to
	// Only in a Master's states
	struct BbcMaster {
		uint8_t sideways[4][BBC_BANK];  // banks 4 to 7
		uint8_t more[0x8000];           // Andy, at 8000 in the memory map (0000 here), Hazel, at C000 (1000), and Lynne (3000)
		uint8_t select, access;         // FE30 and FE34
		uint8_t data;                   // over main memory from 3000 to 7FFF, as this instruction's data have it, is Lynne
		uint8_t drive;                  // FE24
		// The MC146818: the clock's registers and the settings, the one chosen, and the cycle of the next second
		uint8_t clock[64], clockAt, clockLines;
		uint64_t secondAt;
		struct Wd179x fdc;
	} master;
	// Not in a state: what's held now, and the frame being made
	uint8_t keys[16];               // a column each, bit n for row n, 1 while down
	uint16_t sticks[4];             // 0 to 0xFFFF; left and up are high
	uint8_t fire;                   // bits 0 and 1
	struct I8271Drives drives;
	bool isMaster;
	struct Wd179xDrives masterDrives;
	struct ArqTape* tape;
	uint8_t tapeSpeed;              // how many times as fast as it was the tape runs
	uint8_t keyHeld;                // some key that the scan finds is down
	uint64_t frameFrom;
	bool frameDone;
	// Each part runs in one go, up to its next event or to when something it depends on changes. The cycle each has got to (the
	// scan's is of 1 MHz), all of them this one between frames; the cycles of the next events, and the first of them
	uint64_t videoAt, diskAt, keyAt;
	uint64_t videoNext, keyNext, next;
	bool early;                     // this cycle isn't one of the VIAs' yet
	bool crtcWritten;               // the 6845's next step may do anything
	uint8_t overText;               // the next characters may be over the end of the teletext chip's, which come later
	uint16_t shownFrom, shownSize;  // the memory that the picture may show before videoNext
	// What the ULA makes of each byte, while the palette and the mode stay as they are, and the SAA5050's characters, rounded off
	bool tilesStale;
	bool tileMade[256];
	uint8_t tiles[256][16];
	uint16_t glyphs[96][20];
	unsigned samples;
	int16_t sound[BBC_MAX_SAMPLES];
	uint8_t picture[BBC_HEIGHT][BBC_WIDTH];
};

// isMaster, the ROMs and the disks are set before. A Master's settings, master.clock, outlast it
void bbcPower(struct Bbc* m);
// Puts a tape in at its start, or takes it out (NULL)
void bbcInsertTape(struct Bbc* m, struct ArqTape* tape);
// The Break key: the processor and the user port, but not the memory
void bbcBreak(struct Bbc* m);
void bbcRunFrame(struct Bbc* m);
size_t bbcStateSize(const struct Bbc* m);
void bbcSave(const struct Bbc* m, void* out);
// Put the disks back first
bool bbcLoadState(struct Bbc* m, const void* in, size_t size);

#endif
