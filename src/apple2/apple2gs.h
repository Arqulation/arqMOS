/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef ARQ_MOS_APPLE2GS_H
#define ARQ_MOS_APPLE2GS_H

#include "apple2.h"
#include "gsdisk.h"
#include "w65816.h"

// The Apple IIGS (ROM 03): a 65C816 at 2.8 MHz with fast memory of its own, beside a whole Apple IIe at 1 MHz
// that has the video, and that the CPU waits for when it goes there. Super Hi-Res pictures of 320 or 640 by 200
// with 16 palettes of 16 colours out of 4096, and Ensoniq's 32 voices with 64 KiB of memory for their waves.

enum { GS_ROM_SIZE = 0x40000, GS_CHARS_SIZE = 0x1000, GS_BANKS = 32 };
enum { GS_WIDTH = 640, GS_HEIGHT = 200, GS_LINE_CLOCKS = 912, GS_VOICES = 32 };
// Sound comes out three times a line
enum { GS_SAMPLE_CLOCKS = GS_LINE_CLOCKS / 3, GS_FRAME_SAMPLES = 3 * A2_LINES };
#define GS_SOUND_RATE (A2_CRYSTAL / GS_SAMPLE_CLOCKS)
#define GS_FPS (A2_CRYSTAL / (GS_LINE_CLOCKS * A2_LINES))

struct GsVoice {
	uint16_t freq;
	uint8_t volume, data, pointer, control, size;
	bool irq;
	uint32_t at;
};

// A 3.5-inch drive
struct GsDrive {
	uint8_t track, outward, spinning, changed;
	uint32_t at;                   // the next bit to pass its head
};

// All of the machine a state holds, but the disks
struct GsMachine {
	struct W65816 cpu;
	uint32_t clock;                // of the 14.3 MHz crystal, since the line began
	uint32_t refresh;              // when the fast memory is next busy with itself
	uint32_t line, frames;
	uint8_t irq;                   // what asks for an interrupt, a bit each
	// The IIe's switches
	bool store80, auxRead, auxWrite, auxZero, internal, slot3, columns80, altChars;
	bool text, mixed, page2, hires, dhires;
	bool cardRead, cardWrite, cardPrewrite, cardBank2;
	// The IIGS's own registers
	uint8_t shadow, speed, newVideo, textColor, border, monochrome, language, slotRoms, diskReg;
	uint8_t vgcInt, intEnable, intFlag, state;
	uint8_t clockData, clockControl, clockStep, clockCommand, clockAddress;
	uint8_t battery[256];
	uint32_t seconds;
	uint8_t serial[2];             // which of its registers the serial chip is to give next, for each port
	// The keyboard and mouse's controller
	uint8_t key, keyDown, keyLast, keyMods, adbStatus, adbMode, adbConfig[3];
	uint8_t adbCommand, adbNeeds, adbGot, adbIn[8];
	uint8_t adbOut[8], adbOutCount, adbOutAt;
	uint8_t adbMemory[256];
	uint16_t keyRepeat;
	uint8_t keysHeld[16], capsOff, capsHeld;
	int32_t mouseMoves[2];
	uint8_t mouseX, mouseY, mouseDown;
	bool mouseFull, mouseSecond;
	// Paddles, and the speaker
	uint32_t paddleUntil[4];       // the frame's clocks when each paddle's timer ends
	uint8_t button[3], paddle[4];
	int32_t soundRest[2];          // the level the sound is heard about, times 1024
	uint8_t speaker;
	// The sound chip and the way to it
	uint8_t soundControl, soundRead;
	uint16_t soundAddress;
	struct GsVoice voices[GS_VOICES];
	uint8_t voicesOn, voicesIrq;
	uint32_t soundAt, voicesAt;    // how far into the line the sound is done, and clocks until the voices' next step
	int32_t voicesLevel[2], soundSum[2];
	uint32_t soundGot;             // clocks in soundSum
	// The disk controller: its switches (the drives' lines are the low four), its mode, and the byte being read or written
	uint8_t diskLines, diskSwitches, diskMode, diskActive, diskShift, diskData, diskHand, diskBits, diskWriting, diskZeros;
	uint32_t diskOff;              // lines until it lets go of the drive
	uint32_t diskAt, diskPart;     // how far into the line it is, and into a bit, in elevenths of a clock
	uint32_t diskGone;             // clocks until a byte that's been read goes, 0 for not
	uint32_t random;
	struct GsDrive drives[2];
	uint8_t slow[2][0x10000];      // banks $E0 and $E1
	uint8_t waves[0x10000];
	uint8_t ram[GS_BANKS][0x10000];
};

struct Apple2Gs {
	struct GsMachine m;
	uint8_t rom[GS_ROM_SIZE];      // banks $FC to $FF
	bool rom01;                    // the earlier machine, whose ROM is only $FE and $FF ($FF in the rest)
	uint8_t chars[GS_CHARS_SIZE];
	struct GsDisk* disks[2];       // what's in the drives, NULL for nothing; the caller's
	// Where the CPU reads and writes each page of banks 0 and 1, NULL for what takes more than that
	const uint8_t* readPage[2][256];
	uint8_t* writePage[2][256];
	uint32_t picture[GS_HEIGHT][GS_WIDTH];     // 0x00rrggbb
	int width, height;             // of the picture just drawn: 640 by 200 or 560 by 192
	bool super;                    // this frame is Super Hi-Res
	bool frameDone;
	int16_t sound[2 * GS_FRAME_SAMPLES];
	int soundFrames;
};

// Power on, with the ROMs in place
void gsPower(struct Apple2Gs* gs);
void gsResetKey(struct Apple2Gs* gs);
// Puts a disk in a drive, or takes it out (NULL)
void gsInsert(struct Apple2Gs* gs, unsigned drive, struct GsDisk* disk);
void gsRunFrame(struct Apple2Gs* gs, const struct A2Input* input);
size_t gsStateSize(void);
void gsSave(const struct Apple2Gs* gs, void* out);
bool gsLoadState(struct Apple2Gs* gs, const void* in, size_t size);

#endif
