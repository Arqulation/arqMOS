/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once

#include <stdbool.h>
#include <stdint.h>

// The Gamate's AY-3-8910: three square channels, noise and an envelope. arqNES's Sunsoft 5B (the same
// chip in a NES cart), moved here with the Gamate: clocked by the caller, counted in 16s, a tone flips
// every period, noise shifts every two, and the envelope's 32 steps (a YM2149's) take one each. The
// Gamate mixes the channels' levels itself (gamate.c).
struct Ay8910 {
	uint8_t address, regs[16];
	uint16_t toneTimer[3];
	bool toneOut[3];
	uint8_t noiseTimer;
	uint32_t noiseShift;
	uint32_t envelopeTimer;
	// The envelope: the step in its 32-step ramp, whether it's holding, and whether this ramp runs the
	// other way (the alternating shapes turn at each ramp's end)
	uint8_t envelopeStep;
	bool envelopeHolding;
	uint8_t divider;
	bool envelopeFlip;
};

// A write to the register address selects
void ay8910Write(struct Ay8910*, uint8_t value);
// One clock
void ay8910Cycle(struct Ay8910*);
// After a save state is put back: what it says brought into the range the chip gives it (no change to
// a state the chip saved itself)
void ay8910Loaded(struct Ay8910*);
