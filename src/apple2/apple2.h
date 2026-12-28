/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef ARQ_MOS_APPLE2_H
#define ARQ_MOS_APPLE2_H

#include "a2disk.h"
#include "m6502.h"
#include "m6522.h"
#include "ay8910.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// The Apple II Plus: a 6502 at 1.02 MHz, 48 KiB of RAM with a 16 KiB language card in slot 0, a
// 40-column text and bitmap picture made of 14.3 MHz dots, a speaker the CPU flips, two paddles or a
// joystick, and a Disk II controller with two drives in slot 6. And the enhanced IIe: a 65C02, 128 KiB
// with the extended 80-column card, 80 columns and double resolution. A 3.5-inch disk goes in a drive on a card in
// slot 5 instead of the Disk II. In slot 4 is a Mockingboard, six voices of music in stereo, and in slot 2 the
// AppleMouse II's card.

// The first Apple II is the II Plus but for its ROMs: Integer BASIC in place of Applesoft, with the Autostart ROM
// many had put in it
enum A2Model { A2_II_PLUS, A2_IIE, A2_II };

enum { A2_ROM_SIZE = 0x4000, A2_CHARS_SIZE = 0x1000, A2_PROM_SIZE = 0x100 };
enum { A2_LINE_CYCLES = 65, A2_LINES = 262, A2_WIDTH = 560, A2_HEIGHT = 192 };
// The 65th cycle of a line is two of the crystal's clocks longer than the other 64
#define A2_CRYSTAL 14318181.8
#define A2_CPU_CLOCK (A2_CRYSTAL * A2_LINE_CYCLES / (14 * A2_LINE_CYCLES + 2))
#define A2_FPS (A2_CPU_CLOCK / (A2_LINE_CYCLES * A2_LINES))
enum { A2_SAMPLE_CYCLES = 21 };
#define A2_SOUND_RATE (A2_CPU_CLOCK / A2_SAMPLE_CYCLES)

struct A2Roms {
	uint8_t system[A2_ROM_SIZE];   // $C000 to $FFFF; the II Plus's starts at $D000, the II's at $E000
	uint8_t chars[A2_CHARS_SIZE];  // the II Plus's is the first 2 KiB
	uint8_t boot[A2_PROM_SIZE];    // the disk controller's, at $C600
	uint8_t boot13[A2_PROM_SIZE];  // and the one before it, for 13-sector disks
	uint8_t logic[A2_PROM_SIZE];   // its state sequencer's
};

// The keys that aren't characters, as A2Input has them (the arrows, Return, Esc, Tab and Delete are ASCII's)
enum { A2_KEY_LEFT = 8, A2_KEY_TAB = 9, A2_KEY_DOWN = 10, A2_KEY_UP = 11, A2_KEY_RETURN = 13, A2_KEY_RIGHT = 21, A2_KEY_ESC = 27, A2_KEY_DELETE = 127 };

// What the player holds: the paddles from 0 to 255, the three buttons, and the keyboard, a bit for each key
// by the ASCII code it has without Shift (a letter's small one)
struct A2Input {
	uint8_t paddle[4];
	bool button[3];
	uint8_t keys[16];
	bool shift, control;
	bool caps;        // the Caps Lock key, which turns it on and off; it's on at power on
	int mouseX, mouseY;                // how far the mouse moved, right and down
	bool mouseButton;
};

// A half of the Mockingboard: a 6522 whose ports work an AY-3-8910
struct A2Voices {
	struct M6522 via;
	struct Ay8910 psg;
	uint8_t bus;                       // the lines from port B to the PSG, as last given
	uint8_t away;                      // the last address was for some other chip: over 15
	int32_t sum;                       // its levels since the last sample, added up
};

struct A2Drive {
	uint8_t quarter;      // the head's quarter track
	uint32_t at;          // the next bit to pass it
	uint8_t recent;       // the last bits read, for the noise a long run of 0s turns into
};

// All of the machine a state holds, but the disks
struct A2Machine {
	struct M6502 cpu;
	uint8_t ram[2][0x10000];       // main and the IIe's auxiliary; the first $D000 bank is at $C000
	uint32_t line, column;         // the beam: column 0 is the first byte shown
	uint32_t frames;
	uint8_t text, mixed, page2, hires;
	uint8_t bus;                   // the byte the video last fetched, which an address nothing answers reads
	uint8_t key;                   // the last key, bit 7 until it's read
	uint8_t keysHeld[16];          // those held in the last frame, as A2Input has them
	uint8_t capsOff, capsHeld;
	uint8_t keyDown;               // any is held
	uint8_t keyLast;               // the last pressed, and frames until it repeats
	uint16_t keyRepeat;
	// The IIe's switches
	uint8_t store80, auxRead, auxWrite, auxZero, internal, slot3, internalC8, columns80, altChars, dhires;
	uint8_t cardRead, cardWrite, cardPrewrite, cardBank1;
	uint8_t speaker;
	int32_t soundCycles, soundSum, soundLevel[2];
	uint32_t paddleTime[4];        // cycles left of each paddle's timer
	uint32_t paddleValue[4];
	uint8_t button[3];
	// The disk controller
	struct A2Drive drives[2];
	uint8_t phases, drive, motor, q6, q7, shift, sequence, latch;
	uint8_t flux;                  // the write line has turned over in this bit
	uint32_t motorOff;             // cycles until the drive stops after it's turned off, 0 when it isn't stopping
	uint32_t bitTime;              // how far into a bit the head is, in 125 ns units
	uint32_t random;
	// The 3.5-inch drive's: what its last call returned, and frames since it wrote until it's done
	uint8_t blockA, blockX, blockY, blockBusy;
	// The Mockingboard: cycles since its chips were last run, those until one of them may interrupt, and those towards
	// the PSGs' next step; and the steps since the last sample
	struct A2Voices voices[2];
	uint32_t voicesRan, voicesNext, voicesClock, voicesSteps;
	// The mouse: where it is and may go, across then down; its mode; what it interrupts for now, as ServeMouse has
	// it; whether it moved and the button was down at the last ReadMouse; and the button now
	int32_t mouse[2], mouseLow[2], mouseHigh[2];
	int32_t mouseMoves[2];
	uint8_t mouseMode, mouseCalls, mouseMoved, mouseWasDown, mouseDown, mouseAnswer, mouseLetter;
	uint8_t driveMarks[A2_MARKS];              // what the 3.5-inch drive looks for before a sector, which a program can change
};

struct Apple2 {
	struct A2Machine m;
	enum A2Model model;
	// Where the CPU reads and writes each page of memory; NULL for $C000 to $CFFF, and for a write to ROM
	const uint8_t* readPage[256];
	uint8_t* writePage[256];
	struct A2Roms roms;
	bool blockCard;                            // slot 5 has the 3.5-inch drive's card, as there was one of its disks at power on
	bool voicesCard, mouseCard;                // the cards in slots 4 and 2
	bool mono;                                 // the Mockingboard's halves on both sides
	struct A2Disk* disks[2];                   // what's in the drives, NULL for nothing; the caller's
	uint8_t dots[A2_WIDTH + 16];               // the line being drawn, a dot a byte
	bool lineDouble;                           // its dots start half a byte early, as 80 columns' do
	uint8_t picture[A2_WIDTH * A2_HEIGHT];     // each dot a colour, 0 to 15
	bool monochrome;                           // a monochrome screen: the dots themselves, colours 0 and 15
	// The video, the sound and the disk wait until something needs them: the cycles they're behind, those to the next thing
	// that may happen by itself, and the 128 bytes that the line being drawn is in. None is behind between frames
	uint32_t behind, event;
	uint32_t shown;
	bool lineColor;                            // the line has a colour burst
	bool frameDone;
	int16_t sound[2 * 2048];
	int soundFrames;
};

// Power on, as the model a2->model says, with the ROMs in place
void a2Power(struct Apple2* a2);
// The Reset key
void a2ResetKey(struct Apple2* a2);
void a2RunFrame(struct Apple2* a2, const struct A2Input* input);
// The key for a character, and whether Shift goes with it
uint8_t a2KeyFor(uint8_t ascii, bool* shift);
// Puts a disk in a drive, or takes it out (NULL)
void a2Insert(struct Apple2* a2, unsigned drive, struct A2Disk* disk);
// A state holds the machine; what's written on the disks is a2DiskChangesSave's. Load the disks' first.
size_t a2StateSize(void);
void a2Save(const struct Apple2* a2, void* out);
bool a2LoadState(struct Apple2* a2, const void* in, size_t size);
// 0x00rrggbb
uint32_t a2Color(unsigned index);

#endif
