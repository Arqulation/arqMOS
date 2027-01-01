/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef ARQ_MOS_CREATIVISION_H
#define ARQ_MOS_CREATIVISION_H

#include "m6502.h"
#include "sn76489.h"
#include "tms9918.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// The VTech CreatiVision: a 6502 at 2 MHz, a TMS9929A (TMS9918A in Japan's) with 16 KiB of video RAM,
// an SN76489A written through a 6821 PIA, whose other port scans the two joysticks and the keyboard on
// them, 1 KiB of RAM, a 2 KiB BIOS and cartridges of up to 18 KiB.

enum { CRV_BIOS_SIZE = 0x800, CRV_ROM_MAX = 0x4800 };
// The picture: the 256 by 192 display with eight dots of border around it
enum { CRV_BORDER = 8, CRV_WIDTH = 256 + 2 * CRV_BORDER, CRV_HEIGHT = 192 + 2 * CRV_BORDER };
#define CRV_CLOCK 2000000.0
#define CRV_VDP_CLOCK 10738635.0
// A sample is three of the sound chip's steps, which come every 16 cycles
enum { CRV_SAMPLE_CYCLES = 48 };
#define CRV_SOUND_RATE (CRV_CLOCK / CRV_SAMPLE_CYCLES)
#define CRV_FPS(pal) (CRV_VDP_CLOCK / (684.0 * ((pal) ? TMS9918_LINES_PAL : TMS9918_LINES_NTSC)))

// The four rows the PIA scans (CRV_ROW_*), each eight lines of port B; a key joins two lines of its
// row (or, for the buttons, pulls one). crvKeys gives each key's row and lines.
enum { CRV_ROW_JOY1, CRV_ROW_KEYS1, CRV_ROW_JOY2, CRV_ROW_KEYS2, CRV_ROWS };

// A key as the rows see it: the row, the first line (whose byte it's in) and the line it's joined to
struct CrvKey {
	uint8_t row, line, bit;
};
// The joysticks and buttons, the keyboard's keys, and the console's Reset key (an NMI as it goes down)
enum {
	CRV_P1_UP, CRV_P1_DOWN, CRV_P1_LEFT, CRV_P1_RIGHT, CRV_P1_BUTTON1, CRV_P1_BUTTON2,
	CRV_P2_UP, CRV_P2_DOWN, CRV_P2_LEFT, CRV_P2_RIGHT, CRV_P2_BUTTON1, CRV_P2_BUTTON2,
	CRV_KEY_1, CRV_KEY_2, CRV_KEY_3, CRV_KEY_4, CRV_KEY_5, CRV_KEY_6, CRV_KEY_7, CRV_KEY_8, CRV_KEY_9, CRV_KEY_0,
	CRV_KEY_A, CRV_KEY_B, CRV_KEY_C, CRV_KEY_D, CRV_KEY_E, CRV_KEY_F, CRV_KEY_G, CRV_KEY_H, CRV_KEY_I,
	CRV_KEY_J, CRV_KEY_K, CRV_KEY_L, CRV_KEY_M, CRV_KEY_N, CRV_KEY_O, CRV_KEY_P, CRV_KEY_Q, CRV_KEY_R,
	CRV_KEY_S, CRV_KEY_T, CRV_KEY_U, CRV_KEY_V, CRV_KEY_W, CRV_KEY_X, CRV_KEY_Y, CRV_KEY_Z,
	CRV_KEY_LEFT, CRV_KEY_SPACE, CRV_KEY_RETURN, CRV_KEY_COLON, CRV_KEY_SEMICOLON, CRV_KEY_COMMA,
	CRV_KEY_PERIOD, CRV_KEY_SLASH,
	CRV_RESET,
	CRV_INPUTS
};
extern const struct CrvKey crvKeys[CRV_RESET];

// All of the machine a state holds.
struct CrvMachine {
	struct M6502 cpu;
	uint8_t ram[0x400];
	struct Tms9918 vdp;
	struct Sn76489 psg;
	// The PIA: each port's output and direction registers and control register, the CB1 flag, and the
	// sound chip's READY on CB1
	uint8_t ora, ddra, cra, orb, ddrb, crb, irqB1, ready;
	// Frames run, for the turbo buttons (in what was padding, 0 in older states)
	uint16_t turboFrames;
	// Cycles until the sound chip has taken the byte written to it (READY low meanwhile)
	int32_t busy;
	// The keys held, a byte of lines for each row and line (set before each frame), and the Reset key
	uint8_t keys[CRV_ROWS][8];
	uint8_t resetHeld;
	// The last byte on the data bus, which an address nothing answers gives back
	uint8_t bus;
	// The VDP behind the CPU, in 1/2000000ths of its clock (a CPU cycle is 10738635 of them)
	int64_t vdpBehind;
	// Cycles towards the next sound step, and the steps being summed
	int32_t soundCycles, sum, summed;
	uint8_t frameDone;
	// Whether the noise's register has been written since power-on (MAME's chip, for Sound Chip Clicks,
	// starts with a noise period of 0 and keeps it until then)
	uint8_t noiseSet;
};

_Static_assert(sizeof(struct CrvMachine) == 17632, "states of older versions load");

struct Creativision {
	struct CrvMachine m;
	uint8_t bios[CRV_BIOS_SIZE];
	uint8_t rom[CRV_ROM_MAX];
	uint32_t romSize;
	bool pal;
	// Sound channels left out (1, 2, 4 the tones, 8 the noise)
	uint8_t muted;
	// The cartridge as the CPU sees it from $4000 to $BFFF
	uint8_t view[0x8000];
	// What the VDP draws on: its lines with their border (the last a spare row for lines not shown)
	uint8_t canvas[(CRV_HEIGHT + 1) * TMS9918_DOTS];
	int64_t vdpDue;  // how far behind the VDP may be before it has to run
	// The frame's picture (each dot a colour, 0 to 15) and sound (stereo pairs)
	uint8_t picture[CRV_WIDTH * CRV_HEIGHT];
	int16_t sound[2 * 1024];
	int soundFrames;
	// Last, so the fields before keep their places. The sound chip as MAME has it (the option Sound Chip
	// Clicks): a data byte written while a volume register is latched sets the volume, and a channel is
	// silent while its wave is low. Otherwise the chip ignores the byte, as ares's does, and a channel's
	// wave swings either side of zero.
	bool mameSound;
	// Whether the cartridge is a BASIC, by the title each of them has
	bool basic;
};

// A cartridge as one image (MAME's cartridge layout, the chips in order); the BIOS and the cartridge
// are copied. False if they can't be used.
bool crvLoad(struct Creativision* crv, const uint8_t* bios, const uint8_t* rom, size_t size, bool pal);
// Power off and on again
void crvReset(struct Creativision* crv);
// Runs a frame with these inputs held
void crvRunFrame(struct Creativision* crv, const bool held[CRV_INPUTS]);
size_t crvStateSize(void);
void crvSave(const struct Creativision* crv, void* out);
bool crvLoadState(struct Creativision* crv, const void* in, size_t size);
// Where the line being typed into BASIC ends, in rows of the picture; 0 for none (every other cartridge)
unsigned crvTypedLine(const struct Creativision* crv);
// 0x00rrggbb
uint32_t crvColor(unsigned index);

// Whether a file of this size is a whole cartridge (MAME's layouts: 4, 6, 8, 10, 12, 16 or 18 KiB)
bool crvIsCartSize(size_t size);
// The cartridges dumped as several chips (MAME's software list's): each chip's CRC, where it goes, its
// size and the whole cartridge's size; a cartridge's chips come together, its first with their count.
struct CrvChip {
	uint32_t crc;
	uint16_t offset, size, cartSize;
	uint8_t count;  // on a cartridge's first chip, how many it has; 0 on the rest
};
extern const struct CrvChip crvChipList[];
extern const size_t crvChipCount;

#endif
