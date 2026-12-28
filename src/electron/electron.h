/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef ARQ_MOS_ELECTRON_H
#define ARQ_MOS_ELECTRON_H

#include "acorn/acorntape.h"
#include "m6502.h"
#include "wd179x.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// The Acorn Electron: a 6502 at 2 MHz, 32 KiB of RAM that it only reaches at half that, and one chip of Acorn's, the ULA,
// for all the rest: the picture, a square wave, the cassette, the keyboard and the interrupts. The Plus 1 that plugs into it
// has two cartridge slots, each two banks of ROM, and an ADC0844 for two joysticks; the Plus 3 has a WD1770 for disks.

enum { ELK_BANK = 0x4000 };
// The picture, the same shape as the BBC Micro's: 16 MHz dots and half lines, each a colour, 0 to 7
enum { ELK_WIDTH = 704, ELK_HEIGHT = 544 };
enum { ELK_CLOCK = 2000000, ELK_SAMPLE_RATE = 50000, ELK_MAX_SAMPLES = 1200 };
enum { ELK_KEY_COLUMNS = 14 };

struct ElectronRoms {
	uint8_t os[ELK_BANK];
	uint8_t banks[16][ELK_BANK];    // (0 to 3 are the Plus 1's cartridges, 4 the Plus 3's, 8 and 9 the keyboard, 10 and 11 BASIC, 12 the Plus 1's own)
};

struct Electron {
	struct ElectronRoms roms;
	// From here on, a save state
	struct M6502 cpu;
	uint8_t ram[0x8000];
	uint64_t cycles;                // of 2 MHz
	uint8_t bank;                   // what's at 8000: the ULA's, for the keyboard and BASIC, or else what's plugged in has its own
	uint8_t ulaBank, outerBank;
	// The ULA
	uint8_t status, enabled;        // interrupts: 1 any, 2 power on, 4 end of display, 8 clock, 10 received, 20 sent, 40 tone
	uint8_t control;                // FE07: 1-2 what the cassette's part does, 3-5 the mode, 6 the motor, 7 Caps Lock's light
	uint8_t palette[8], colours[16];
	uint16_t start;                 // of the screen
	uint16_t row;                   // the address of the line's first byte
	uint8_t rowLine;                // of the character row
	uint8_t x;                      // cycles along the line, of 128
	uint8_t drawn;                  // bytes of it, of 80
	uint8_t odd;                    // this field has 313 lines
	uint16_t y;
	// The sound's divider, and how it stands
	uint8_t divider, high;
	uint32_t toggle;                // cycles until it turns
	int32_t soundSum;
	uint32_t soundCount;
	uint64_t soundAt;               // the cycle that the sound has got to
	// The cassette
	uint8_t data, shift, bit, ones;
	uint32_t sending;               // cycles until the byte being sent has gone
	struct AcornTape tapeAt;
	// The Plus 1's converter: what it last made, and the cycle that's ready at (~0 once it has been read)
	uint8_t converted;
	uint64_t convertedAt;
	// The Plus 3's, and the cycle it has been run to
	struct Wd179x fdc;
	uint64_t fdcAt;
	uint8_t diskRam[0x1000];        // at B000 in the disk ROM's bank, where some have it
	// Not in a state: what's held now, and the frame being made
	uint8_t keys[ELK_KEY_COLUMNS];  // a column each, bits 0 to 3, 1 while down
	struct ArqTape* tape;
	uint8_t tapeSpeed;              // how many times as fast as it was the tape runs
	bool plus1;                     // it's plugged in
	bool plus3;                     // and so is this
	bool plus3Ram;                  // with that RAM
	struct Wd179xDrives drives;
	uint8_t sticks[4];              // two joysticks' axes, across and up, high to the left and up
	uint8_t fire;                   // their buttons, bits 0 and 1
	bool frameDone;
	unsigned samples;
	int16_t sound[ELK_MAX_SAMPLES];
	uint8_t picture[ELK_HEIGHT][ELK_WIDTH];
	// The dots of each byte shown, while the palette and the mode stay as they are
	bool tilesStale;
	bool tileMade[256];
	uint8_t tiles[256][16];
};

void electronPower(struct Electron* m);
// The Break key: the processor, but not the memory
void electronBreak(struct Electron* m);
// Puts a tape in at its start, or takes it out (NULL)
void electronInsertTape(struct Electron* m, struct ArqTape* tape);
void electronRunFrame(struct Electron* m);
size_t electronStateSize(void);
void electronSave(const struct Electron* m, void* out);
bool electronLoadState(struct Electron* m, const void* in, size_t size);

#endif
