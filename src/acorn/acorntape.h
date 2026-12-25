/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef ARQ_MOS_ACORNTAPE_H
#define ARQ_MOS_ACORNTAPE_H

// Acorn's cassettes, for the BBC Micro and the Electron: a 0 is one wave of 1200 Hz and a 1 is two of 2400. Both
// machines have a chip that makes bits of the waves; what each makes of the bits is its own.

#include "tape.h"

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

struct AcornTape {
	uint16_t lengths[4];
	int32_t left;                   // of the pulse playing, in the tape's clocks
	uint32_t ahead;                 // cycles that a fast tape is ahead of a real one
	uint32_t held;              // cycles that the tape has waited in a tone
	struct ArqTapeAt at;
};

enum { ACORN_CLOCK = 2000000 };     // the machines' cycles
enum { ACORN_NONE = -1, ACORN_GAP = -2 };

// A pulse's length: the bit that it completes, or ACORN_NONE, or ACORN_GAP if it's no part of one
static inline int acornPulse(struct AcornTape* t, uint32_t length) {
	// A slow wave's two pulses, or a fast pair's four, are 2917 clocks: the least for a 0 and the most for a 1; and the
	// longest pulse there is on a tape
	enum { ZERO_LEAST = 2500, ONE_MOST = 3320, PULSE_MOST = 2200 };
	uint16_t* const l = t->lengths;
	if (length > PULSE_MOST) {
		memset(l, 0, sizeof(t->lengths));
		return ACORN_GAP;
	}
	l[3] = l[2], l[2] = l[1], l[1] = l[0], l[0] = (uint16_t) length;
	bool const zero = l[1] && l[0] + l[1] >= ZERO_LEAST;
	// (On a fast tape three of a 1's pulses and one of a 0's are no longer than a slow tape's 1)
	if (!zero && !(l[3] && l[0] + l[1] + l[2] + l[3] <= ONE_MOST && 2u * l[0] < 0u + l[1] + l[2] + l[3])) {
		return ACORN_NONE;
	}
	memset(l, 0, sizeof(t->lengths));
	return !zero;
}

// Runs the tape while its motor is on, speed times as fast as it was, and gives each bit or gap to bit().
// unread: the machine has a byte that the program hasn't taken yet; busy: the program isn't listening for a tone now
static inline __attribute__((always_inline)) void acornTapeRun(struct AcornTape* t, const struct ArqTape* tape, unsigned speed, unsigned cycles, bool unread, bool busy, void* machine, void (*bit)(void* machine, int bit)) {
	enum { AHEAD_MOST = 600 * ACORN_CLOCK, HELD_MOST = 3 * ACORN_CLOCK, HEADER_BYTES = 32 };
	speed = speed ? speed : 1;
	// A fast tape waits for the last byte to be read, until a real one would be there too: no byte is lost that wouldn't
	// have been
	if (speed > 1 && unread && t->ahead) {
		t->ahead -= t->ahead < cycles ? t->ahead : cycles;
		return;
	}
	if (speed > 1 && t->at.block < tape->count) {
		// Programs take a block's first bytes one by one, in the time that a real tape gives them, and need some of the
		// tone before to be ready
		bool const bytes = tape->blocks[t->at.block].kind == ARQ_TAPE_FRAMED;
		// A tone waits for a program that's busy, but not for long: some never say that they listen
		if (bytes) {
			t->held = 0;
		} else if (busy && t->ahead && t->held < HELD_MOST) {
			t->held += cycles;
			t->ahead -= t->ahead < cycles ? t->ahead : cycles;
			return;
		}
		speed = !bytes ? (speed + 1) / 2 : t->at.byte < HEADER_BYTES ? 1 : speed;
	}
	t->left -= (int32_t) (cycles * 7 / 4 * speed);
	t->ahead += t->ahead < AHEAD_MOST ? cycles * (speed - 1) : 0;
	while (t->left <= 0) {
		uint32_t clocks = 0;
		uint8_t level;
		if (arqTapeNext(tape, &t->at, false, &clocks, &level) != ARQ_TAPE_PULSE) {
			t->left = ARQ_TAPE_HZ / 100;
			return;
		}
		t->left += (int32_t) (clocks < INT32_MAX / 2 ? clocks : INT32_MAX / 2);
		int const v = acornPulse(t, clocks);
		if (v != ACORN_NONE) {
			bit(machine, v);
		}
	}
}

// Brings a loaded state's into range
static inline void acornTapeLoaded(struct AcornTape* t, const struct ArqTape* tape) {
	arqTapeLoaded(tape, &t->at);
	t->left = t->left < -100000 ? 0 : t->left;
}

// What to type to start a tape, by its first file
enum { ACORN_TAPE_COMMAND = 20 };
void acornTapeCommand(const struct ArqTape* tape, char command[ACORN_TAPE_COMMAND]);

#endif
