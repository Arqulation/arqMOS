/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef ARQ_MOS_BBC_H
#define ARQ_MOS_BBC_H

#define MC6845_INTERLACE 1
#include "i8271.h"
#include "m6502.h"
#include "m6522.h"
#include "mc6845.h"
#include "sn76489.h"
#include "tape.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// The BBC Micro Model B: a 6502 at 2 MHz that waits for the 1 MHz side's chips, 32 KiB of RAM, sixteen 16 KiB
// sideways ROM slots, a 6845 and Acorn's video ULA (or the SAA5050 teletext chip in Mode 7) for the picture, two
// 6522s, an SN76489 for the sound, a uPD7002 for the joysticks, a 6850 and Acorn's serial ULA for
// the cassettes (what's saved to one is lost), and Acorn's disk upgrade, an Intel 8271.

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
	int32_t viaSpan, viaDue;        // the 1 MHz cycles the VIAs may be left for, and how many of them remain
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
		// The serial ULA: its register, and the tape's pulses as bits
		uint8_t ula, level, ones, carrier;
		uint16_t lengths[4];
		int32_t left;               // of the pulse playing, in the tape's clocks
		uint32_t ahead;             // cycles that a fast tape is ahead of a real one
		struct ArqTapeAt at;
		// The 6850
		uint8_t control, data, full, lost, frame, parity, carrierSeen, statusRead;
		uint8_t bit, wait, odd;     // the bit of a byte it's at (0 for none), and the tape's bits until the next
		uint16_t shift;
		uint32_t sending;           // cycles until it can take another byte to send
	} serial;
	struct I8271 fdc;
	uint8_t fdcNmi;                 // its interrupt as the processor last had it
	// The uPD7002: the channel, the result, and the 2 MHz cycles until it's ready
	uint8_t adcControl;
	uint16_t adcValue;
	uint32_t adcWait;
	uint32_t soundSum, soundCount;
	uint64_t soundAt;               // the cycle the sound chip has got to
	// Not in a state: what's held now, and the frame being made
	uint8_t keys[16];               // a column each, bit n for row n, 1 while down
	uint16_t sticks[4];             // 0 to 0xFFFF; left and up are high
	uint8_t fire;                   // bits 0 and 1
	struct I8271Drives drives;
	struct ArqTape* tape;
	uint8_t tapeSpeed;              // how many times as fast as it was the tape runs
	uint8_t keyHeld;                // some key that the scan finds is down
	uint64_t frameFrom;
	bool frameDone;
	unsigned samples;
	int16_t sound[BBC_MAX_SAMPLES];
	uint8_t picture[BBC_HEIGHT][BBC_WIDTH];
};

void bbcPower(struct Bbc* m);
// Puts a tape in at its start, or takes it out (NULL)
void bbcInsertTape(struct Bbc* m, struct ArqTape* tape);
// What to type to start a tape, by its first file
enum { BBC_TAPE_COMMAND = 20 };
void bbcTapeCommand(const struct ArqTape* tape, char command[BBC_TAPE_COMMAND]);
// The Break key: the processor and the user port, but not the memory
void bbcBreak(struct Bbc* m);
void bbcRunFrame(struct Bbc* m);
size_t bbcStateSize(void);
void bbcSave(const struct Bbc* m, void* out);
// Put the disks back first
bool bbcLoadState(struct Bbc* m, const void* in, size_t size);

#endif
