/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "ay8910.h"

#include <string.h>

void ay8910Write(struct Ay8910* a, uint8_t value) {
	// A register select with its high nibble set disables writes, as on the YM2149F
	if (a->address & 0xF0) {
		return;
	}
	a->regs[a->address & 15] = value;
	if ((a->address & 15) == 13) {
		a->envelopeStep = 0;
		a->envelopeHolding = false;
		a->envelopeFlip = false;
		a->envelopeTimer = 0;
	}
}

void ay8910Cycle(struct Ay8910* a) {
	if (++a->divider < 16) {
		return;
	}
	a->divider = 0;
	for (int i = 0; i < 3; i++) {
		uint16_t period = a->regs[i * 2] | ((a->regs[i * 2 + 1] & 15) << 8);
		if (++a->toneTimer[i] >= (period ? period : 1)) {
			a->toneTimer[i] = 0;
			a->toneOut[i] = !a->toneOut[i];
		}
	}
	uint8_t noisePeriod = a->regs[6] & 0x1F;
	if (++a->noiseTimer >= (noisePeriod ? noisePeriod : 1) * 2) {
		a->noiseTimer = 0;
		uint32_t bit = (a->noiseShift ^ (a->noiseShift >> 3)) & 1;
		a->noiseShift = (a->noiseShift >> 1) | (bit << 16);
	}
	uint32_t envelopePeriod = a->regs[11] | (a->regs[12] << 8);
	if (!a->envelopeHolding && ++a->envelopeTimer >= (envelopePeriod ? envelopePeriod : 1)) {
		a->envelopeTimer = 0;
		if (++a->envelopeStep >= 32) {
			// A ramp ends: hold (shapes $00-$07 and those with hold set), or start the next ramp, the
			// other way for the alternating shapes
			uint8_t shape = a->regs[13];
			if (!(shape & 8) || (shape & 1)) {
				a->envelopeHolding = true;
				a->envelopeStep = 31;
			} else {
				a->envelopeStep = 0;
				a->envelopeFlip ^= (shape & 2) != 0;
			}
		}
	}
}

// The counters within what they count to (a tone's period is 12 bits, the noise's 5 bits counted
// twice, the envelope's 16 bits), the noise's 17 bits, the envelope's step one of its 32, and the
// bools read as bytes and made 0 or 1, since a crafted state's 2 to 255 isn't a bool
void __attribute__((cold)) ay8910Loaded(struct Ay8910* a) {
	bool* const flags[] = { &a->toneOut[0], &a->toneOut[1], &a->toneOut[2], &a->envelopeHolding, &a->envelopeFlip };
	_Static_assert(sizeof(bool) == 1, "a bool is a byte");
	for (unsigned n = 0; n < sizeof(flags) / sizeof(flags[0]); n++) {
		unsigned char b;
		memcpy(&b, flags[n], 1);
		*flags[n] = b != 0;
	}
	for (int i = 0; i < 3; i++) {
		a->toneTimer[i] &= 0xfff;
	}
	a->noiseTimer &= 63;
	a->noiseShift &= 0x1ffff;
	a->envelopeTimer &= 0xffff;
	a->envelopeStep &= 31;
	a->divider &= 15;
}
