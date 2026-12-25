/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "acorntape.h"

#include <stdio.h>
#include <string.h>

// Where a tape's BASIC program ends, from the block that begins it: 0 if it isn't a whole one
static uint32_t basicEnds(const struct ArqTape* tape, uint32_t block) {
	uint32_t at = 0, line = 0, next = 0;
	for (; block < tape->count; block++) {
		const struct ArqTapeBlock* const b = &tape->blocks[block];
		const uint8_t* const p = tape->file + b->at;
		if (b->kind != ARQ_TAPE_FRAMED || b->size < 34 || p[0] != 0x2A) {
			continue;
		}
		unsigned n = 1;
		while (n < 12 && p[n]) {
			n++;
		}
		uint32_t const size = p[n + 11] | p[n + 12] << 8;
		for (uint32_t i = 0; i < size && n + 20 + i < b->size; i++, at++) {
			// Each line is 0D, its number and its length. After the last, the number begins FF
			uint8_t const v = p[n + 20 + i];
			if (at == line && v != 0x0D) {
				return 0;
			}
			if (at == line + 1 && (v & 0x80)) {
				return at + 1;
			}
			if (at == line + 3) {
				if (v < 4) {
					return 0;
				}
				next = line + v;
			}
			if (at + 1 == next) {
				line = next;
			}
		}
		if (p[n + 13] & 0x80) {
			return 0;  // the file's last block
		}
	}
	return 0;
}

void acornTapeCommand(const struct ArqTape* tape, char command[ACORN_TAPE_COMMAND]) {
	strcpy(command, "CH.\"\"\r");
	for (uint32_t i = 0; tape && i < tape->count; i++) {
		const struct ArqTapeBlock* const b = &tape->blocks[i];
		const uint8_t* const p = tape->file + b->at;
		if (b->kind != ARQ_TAPE_FRAMED || b->size < 34 || p[0] != 0x2A) {
			continue;
		}
		// A name of up to ten letters and a 0, where it loads and where it starts
		unsigned n = 1;
		bool plain = true;
		while (n < 12 && p[n]) {
			plain &= (p[n] >= '0' && p[n] <= '9') || (p[n] >= 'A' && p[n] <= 'Z');
			n++;
		}
		// (then its block's number and length, a flag, where the next file is, and a checksum)
		uint32_t const loads = p[n + 1] | p[n + 2] << 8, starts = p[n + 5] | p[n + 6] << 8;
		uint8_t const first = p[n + 20], second = p[n + 21];
		// A BASIC program begins so, and says it starts in BASIC's ROM or at some page. Machine code may hide behind one
		bool const hides = starts > loads && starts < 0x8000 && ((starts | loads) & 0xFF) && starts - loads >= basicEnds(tape, i);
		bool const locked = p[n + 13] & 1;  // only to be run
		if (first != 0x0D || second >= 0x80 || hides || locked) {
			strcpy(command, !starts || starts == 0xFFFF ? "*E.\"\"\r" : "*RUN\r");
		} else if (plain && n > 1 && n < 12) {
			// By name, as some look for it where it was typed
			snprintf(command, ACORN_TAPE_COMMAND, "CH.\"%.*s\"\r", (int) n - 1, (const char*) p + 1);
		}
		return;
	}
}
