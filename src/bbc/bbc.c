/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "bbc.h"

#include <stdio.h>
#include <string.h>

static uint8_t bbcRead(struct Bbc* m, uint16_t a);
static void bbcWrite(struct Bbc* m, uint16_t a, uint8_t v);

#define M6502_NAME(x) bbcCpu##x
#define M6502_BUS struct Bbc
#define M6502_RD(m, a) bbcRead(m, a)
#define M6502_WR(m, a, v) bbcWrite(m, a, v)
#define M6502_NMI_HELD 1
#include "m6502.inc"

#define SN76489_NAME(x) bbcPsg##x
#define SN76489_TI 1
#include "sn76489.inc"

enum { LATCH_SOUND = 0x01, LATCH_SCAN = 0x08 };

static uint8_t systemAIn(struct Bbc* m);
static uint8_t systemBIn(struct Bbc* m);
static void systemAOut(struct Bbc* m, uint8_t v);
static void systemBOut(struct Bbc* m, uint8_t v);

#define M6522_NAME(x) bbcSystem##x
#define M6522_BUS struct Bbc
#define M6522_PORT_A_IN(m) systemAIn(m)
#define M6522_PORT_B_IN(m) systemBIn(m)
#define M6522_PORT_A_OUT(m, v, at) systemAOut(m, v)
#define M6522_PORT_B_OUT(m, v, at) systemBOut(m, v)
#include "m6522.inc"
#undef M6522_NAME
#undef M6522_BUS
#undef M6522_PORT_A_IN
#undef M6522_PORT_B_IN
#undef M6522_PORT_A_OUT
#undef M6522_PORT_B_OUT

#define M6522_NAME(x) bbcUser##x
#define M6522_BUS struct Bbc
#include "m6522.inc"

// The VIAs run in one go, up to the next thing they do or are asked

static void viaSync(struct Bbc* m) {
	int const cycles = m->viaSpan - m->viaDue;
	if (cycles) {
		bbcSystemRun(m, &m->system, cycles);
		bbcUserRun(m, &m->user, cycles);
	}
	// Whatever changes now is seen on the 1 MHz clock's next cycle, unless viaPlan says sooner
	m->viaSpan = m->viaDue = 1;
}

static bool serialIrq(const struct BbcSerial* s) {
	return (s->control & 0x80 && (s->full || s->lost || s->carrierSeen)) || ((s->control & 0x60) == 0x20 && !s->sending);
}

static void interrupts(struct Bbc* m) {
	m->cpu.irq = bbcSystemIrq(&m->system) | bbcUserIrq(&m->user) << 1 | serialIrq(&m->serial) << 2;
}

static void viaPlan(struct Bbc* m) {
	int const a = bbcSystemNextEvent(&m->system), b = bbcUserNextEvent(&m->user);
	m->viaSpan = m->viaDue = a < b ? a < 0x10000 ? a : 0x10000 : b < 0x10000 ? b : 0x10000;
	interrupts(m);
}

static void soundSync(struct Bbc* m);

// The keyboard and the sound chip share the system VIA's port A

static uint8_t systemAIn(struct Bbc* m) {
	// With the scan stopped, the port's low bits choose a key and bit 7 says whether it's down
	if (!(m->latch & LATCH_SCAN)) {
		uint8_t const out = bbcSystemOutA(&m->system);
		return 0x7F | (m->keys[out & 15] >> (out >> 4 & 7) & 1) << 7;
	}
	return 0xFF;
}

static uint8_t systemBIn(struct Bbc* m) {
	return 0xCF | (~m->fire & 3) << 4;
}

static void keyLine(struct Bbc* m) {
	// Any key of the column, but for the first row's (Shift, Ctrl and the start-up links), raises CA2
	uint8_t const column = m->latch & LATCH_SCAN ? m->keyColumn : bbcSystemOutA(&m->system) & 15;
	uint8_t const level = !!(m->keys[column] & 0xFE);
	if (level != m->keyLevel) {
		m->keyLevel = level;
		bbcSystemInCa2(m, &m->system, level);
	}
}

static void systemAOut(struct Bbc* m, uint8_t v) {
	(void) v;
	if (!(m->latch & LATCH_SCAN)) {
		keyLine(m);
	}
}

static void systemBOut(struct Bbc* m, uint8_t v) {
	uint8_t const bit = 1 << (v & 7), before = m->latch;
	m->latch = v & 8 ? m->latch | bit : m->latch & ~bit;
	if (before & ~m->latch & LATCH_SOUND) {
		soundSync(m);
		bbcPsgWrite(&m->psg, bbcSystemOutA(&m->system));
	}
}

// The picture

static void ulaColour(struct Bbc* m, unsigned n) {
	uint8_t const v = m->palette[n];
	m->colours[n] = (v & 8 && m->control & 1 ? v : v ^ 7) & 7;
}

static void ulaWrite(struct Bbc* m, uint16_t a, uint8_t v) {
	if (a & 1) {
		m->palette[v >> 4] = v & 15;
		ulaColour(m, v >> 4);
		return;
	}
	m->control = v;
	for (unsigned n = 0; n < 16; n++) {
		ulaColour(m, n);
	}
}

// One line of a teletext character, as 12 dots, the leftmost in bit 11. line counts half lines, 0 to 19.
static uint16_t textGlyph(const uint8_t* font, unsigned code, int line) {
	if (code < 0x20 || line < 0 || line > 19) {
		return 0;
	}
	unsigned const bits = font[(code - 0x20) * 10 + (line >> 1)];
	uint16_t wide = 0;
	for (unsigned b = 0; b < 5; b++) {
		wide |= (bits >> b & 1) * 3 << 2 * b;
	}
	return wide;
}

static uint16_t textMosaic(unsigned code, unsigned line, bool separated) {
	// Six blocks, two across and three down, 6, 8 and 6 half lines high
	unsigned const block = line < 6 ? 0 : line < 14 ? 1 : 2, bits = (code & 0x1F) | (code & 0x40) >> 1;
	unsigned const pair = bits >> block * 2;
	uint16_t dots = (pair & 1 ? 0xFC0 : 0) | (pair & 2 ? 0x03F : 0);
	if (separated) {
		bool const gap = line == 4 || line == 5 || line == 12 || line == 13 || line >= 18;
		dots = gap ? 0 : dots & 0x3CF;
	}
	return dots;
}

static void textLineStart(struct BbcTeletext* t) {
	t->colour = 7;
	t->back = t->graphics = t->separated = t->flash = t->doubled = t->hold = t->heldSeparated = 0;
	t->held = 0x20;
}

// The next character of a teletext line, drawn as both of its half lines
static void textDraw(struct Bbc* m, uint8_t code, bool cursor, uint8_t* top, uint8_t* bottom) {
	struct BbcTeletext* t = &m->text;
	code &= 0x7F;
	uint8_t colour = t->colour;
	bool const doubled = t->doubled, flash = t->flash, graphics = t->graphics;
	bool hold = t->hold, separated = t->separated, mosaic = graphics && code & 0x20;
	if (code < 0x20) {
		// What a code turns on starts with the next character, but for these, which start at once
		switch (code) {
		case 0x09: t->flash = 0; break;
		case 0x0C: t->doubled = 0; break;
		case 0x18: colour = t->back; t->colour = t->back; break;
		case 0x19: t->separated = 0; break;
		case 0x1A: t->separated = 1; break;
		case 0x1C: t->back = 0; break;
		case 0x1D: t->back = t->colour; break;
		case 0x1E: t->hold = 1; hold = true; break;
		case 0x08: t->flash = 1; break;
		case 0x0D: t->doubled = 1; t->anyDoubled = 1; break;
		case 0x1F: t->hold = 0; break;
		default:
			if ((code & 0x0F) >= 1 && (code & 0x0F) <= 7) {
				t->colour = code & 7;
				t->graphics = code >> 4;
			}
		}
		if (graphics && hold && t->doubled == doubled) {
			code = t->held;
			separated = t->heldSeparated;
			mosaic = code != 0x20;
		} else {
			code = 0x20;
			t->held = 0x20;
			mosaic = false;
		}
	} else if (mosaic) {
		t->held = code;
		t->heldSeparated = separated;
	} else if (!graphics) {
		t->held = 0x20;
	}
	if ((flash && (t->frames & 0x30) == 0) || (t->lower && !doubled)) {
		code = 0x20;
		mosaic = false;
	}
	for (int half = 0; half < 2; half++) {
		int line = t->line * 2 + half;
		if (doubled) {
			line = line / 2 + (t->lower ? 10 : 0);
		}
		uint16_t dots;
		if (mosaic) {
			dots = textMosaic(code, line, separated);
		} else {
			// The chip rounds off the letters' diagonals with the line above or below
			uint16_t const a = textGlyph(m->roms.font, code, line), b = textGlyph(m->roms.font, code, line & 1 ? line + 1 : line - 1);
			dots = a | (a >> 1 & b & ~(b >> 1)) | (a << 1 & b & ~(b << 1));
		}
		uint8_t* const out = half ? bottom : top;
		for (unsigned i = 0; i < 16; i++) {
			uint8_t const c = dots >> (11 - i * 3 / 4) & 1 ? colour : t->back;
			out[i] = cursor ? c ^ 7 : c;
		}
	}
}

static inline uint16_t screenAddress(const struct Bbc* m) {
	uint16_t const ma = m->crtc.ma;
	if (ma & 0x2000) {
		return (ma & 0x3FF) | 0x3C00 | (ma & 0x800) << 3;
	}
	// Past the end of memory, the screen goes on from its start, which IC32 says
	static const uint8_t wraps[4] = { 8, 12, 6, 11 };
	unsigned const page = (ma >> 8) + (ma & 0x1000 ? wraps[m->latch >> 4 & 3] : 0);
	return (ma & 0xFF) << 3 | (page & 15) << 11 | (m->crtc.line & 7);
}

// The teletext chip's picture comes three characters after the 6845 asks for it, the ULA's with it
enum { FIRST_X = 208, FIRST_Y = 25, TEXT_DELAY = 48 };

static inline __attribute__((always_inline)) void videoStep(struct Bbc* m, unsigned width) {
	struct Mc6845* c = &m->crtc;
	mc6845Step(c);
	if (c->hsync && !m->hsync) {
		m->x = 0;
		m->y++;
		if (m->shown) {
			struct BbcTeletext* t = &m->text;
			m->shown = 0;
			if (++t->line == 10) {
				t->line = 0;
				t->lower = t->anyDoubled && !t->lower;
				t->anyDoubled = 0;
			}
		}
		textLineStart(&m->text);
	}
	m->hsync = c->hsync;
	if (c->vsync != m->vsync) {
		m->vsync = c->vsync;
		viaSync(m);
		bbcSystemInCa1(m, &m->system, c->vsync);
		// (A television doesn't follow syncs that come far too often)
		if (c->vsync && m->cycles - m->frameFrom > BBC_CLOCK / 100) {
			m->y = 0;
			m->text.line = m->text.lower = m->text.anyDoubled = 0;
			m->text.frames++;
			m->frameDone = true;
		}
	}
	bool const text = m->control & 2;
	unsigned const x = m->x - FIRST_X + (text ? TEXT_DELAY : 0), y = m->y - FIRST_Y;
	m->x += width;
	if (c->cursor && c->regs[8] >> 6 != 3) {
		m->cursor = (m->control >> 7 & 1) | (m->control >> 5 & 2) | (m->control >> 5 & 1) * 12;
		if (text) {
			m->cursor = !!m->cursor;
		}
	}
	bool const cursor = m->cursor & 1;
	m->cursor >>= 1;
	bool const on = c->de && (c->regs[8] >> 4 & 3) != 3;
	if (on) {
		m->shown = 1;
	}
	if (x > BBC_WIDTH - 16u || y >= BBC_HEIGHT / 2) {
		if (on && text) {
			uint8_t none[16];
			textDraw(m, m->ram[screenAddress(m)], false, none, none);
		}
		return;
	}
	uint8_t* const top = m->picture[y * 2] + x;
	uint8_t* const bottom = m->picture[y * 2 + 1] + x;
	if (!on || (!text && c->line & 8)) {
		memset(top, cursor ? 7 : 0, width);
		memset(bottom, cursor ? 7 : 0, width);
	} else if (text) {
		textDraw(m, m->ram[screenAddress(m)], cursor, top, bottom);
	} else {
		unsigned const data = m->ram[screenAddress(m)], flip = cursor ? 7 : 0;
		// The byte shifts left once a dot, 1s coming in, and bits 7, 5, 3 and 1 choose the colour
		unsigned const dots = width >> (3 - (m->control >> 2 & 3));
		unsigned bits = data << 16 | 0xFFFF;
		for (unsigned i = 0; i < dots; i++, bits <<= 1) {
			unsigned const n = (bits >> 20 & 8) | (bits >> 19 & 4) | (bits >> 18 & 2) | (bits >> 17 & 1);
			uint8_t const colour = m->colours[n] ^ flip;
			switch (m->control >> 2 & 3) {
			case 3: top[i] = colour; break;
			case 2: memset(top + i * 2, colour, 2); break;
			case 1: memset(top + i * 4, colour, 4); break;
			case 0: memset(top + i * 8, colour, 8); break;
			}
		}
		memcpy(bottom, top, width);
	}
}

// Time: one cycle of 2 MHz

static void soundStep(struct Bbc* m) {
	// Each step of attenuation is 2 dB
	static const uint16_t levels[16] = { 6000, 4766, 3786, 3007, 2389, 1897, 1507, 1197, 951, 755, 600, 477, 379, 301, 239, 0 };
	uint8_t out[4];
	bbcPsgClock(&m->psg, out);
	m->soundSum += levels[out[0]] + levels[out[1]] + levels[out[2]] + levels[out[3]];
	if (++m->soundCount == BBC_CLOCK / 8 / BBC_SAMPLE_RATE) {
		if (m->samples < BBC_MAX_SAMPLES) {
			m->sound[m->samples++] = (int16_t) (m->soundSum / m->soundCount);
		}
		m->soundSum = m->soundCount = 0;
	}
}

// The sound chip runs in one go too, a step every eight cycles
static void soundSync(struct Bbc* m) {
	for (; m->soundAt + 8 <= m->cycles; m->soundAt += 8) {
		soundStep(m);
	}
}

// The cassette: each pulse's length tells the ULA whether it's part of a 0, a wave of 1200 Hz, or of a 1, two of 2400;
// and the 6850 makes bytes of the bits

enum { ULA_MOTOR = 0x80, ULA_RS423 = 0x40 };
// A slow wave's two pulses, or a fast pair's four, are 2917 clocks: the least for a 0 and the most for a 1; the longest
// pulse there is on a tape; and the 1s that make a carrier tone
enum { ZERO_LEAST = 2500, ONE_MOST = 3320, PULSE_MOST = 2200, CARRIER_ONES = 100 };
enum { AHEAD_MOST = 600 * BBC_CLOCK, HEADER_BYTES = 32 };

static void serialBit(struct Bbc* m, unsigned bit) {
	struct BbcSerial* const s = &m->serial;
	// (Each bit of the tape's is 16 of the 6850's clocks)
	unsigned const slowed = (s->control & 3) == 2 ? 4 : 1, format = s->control >> 2 & 7;
	if ((s->control & 3) == 3) {
		s->bit = 0;
		return;
	}
	if (!s->bit) {
		if (!bit) {
			s->bit = 1;
			s->wait = slowed == 1 ? 1 : slowed + slowed / 2;
			s->shift = s->odd = 0;
		}
		return;
	}
	if (--s->wait) {
		return;
	}
	s->wait = (uint8_t) slowed;
	unsigned const bits = format < 4 ? 7 : 8, at = s->bit++ - 1u;
	bool const parity = format < 4 || format > 5;
	if (at < bits) {
		s->shift |= (uint16_t) (bit << at);
		s->odd ^= bit;
	} else if (parity && at == bits) {
		s->odd ^= bit;
	} else {
		s->bit = 0;
		if (s->full) {
			s->lost = 1;
		} else {
			s->data = (uint8_t) s->shift;
			s->full = 1;
			s->frame = !bit;
			s->parity = parity && s->odd != (format & 1);
		}
		interrupts(m);
	}
}

static void tapePulse(struct Bbc* m, uint32_t length) {
	struct BbcSerial* const s = &m->serial;
	uint16_t* const l = s->lengths;
	if (length > PULSE_MOST) {
		s->ones = s->carrier = 0;
		memset(l, 0, sizeof(s->lengths));
		return;
	}
	l[3] = l[2], l[2] = l[1], l[1] = l[0], l[0] = (uint16_t) length;
	bool const zero = l[1] && l[0] + l[1] >= ZERO_LEAST;
	// (On a fast tape three of a 1's pulses and one of a 0's are no longer than a slow tape's 1)
	if (!zero && !(l[3] && l[0] + l[1] + l[2] + l[3] <= ONE_MOST && 2u * l[0] < 0u + l[1] + l[2] + l[3])) {
		return;
	}
	memset(l, 0, sizeof(s->lengths));
	if (zero) {
		s->ones = s->carrier = 0;
	} else if (s->ones < CARRIER_ONES && ++s->ones == CARRIER_ONES) {
		s->carrier = 1;
		s->carrierSeen = 1;
		interrupts(m);
	}
	serialBit(m, !zero);
}

static void serialRun(struct Bbc* m, unsigned cycles) {
	struct BbcSerial* const s = &m->serial;
	if (s->sending) {
		s->sending = s->sending > cycles ? s->sending - cycles : 0;
		if (!s->sending) {
			interrupts(m);
		}
	}
	if (!m->tape || (s->ula & (ULA_MOTOR | ULA_RS423)) != ULA_MOTOR) {
		return;
	}
	// A fast tape waits for the last byte to be read, until a real one would be there too: no byte is lost that wouldn't
	// have been
	unsigned speed = m->tapeSpeed ? m->tapeSpeed : 1;
	if (speed > 1 && s->at.block < m->tape->count) {
		// Programs take a block's first bytes one by one, in the time that a real tape gives them, and need some of the
		// tone before to be ready
		bool const bytes = m->tape->blocks[s->at.block].kind == ARQ_TAPE_FRAMED;
		speed = !bytes ? (speed + 1) / 2 : s->at.byte < HEADER_BYTES ? 1 : speed;
	}
	if (m->tapeSpeed > 1 && s->full && s->ahead) {
		s->ahead -= s->ahead < cycles ? s->ahead : cycles;
		return;
	}
	s->left -= (int32_t) (cycles * 7 / 4 * speed);
	s->ahead += s->ahead < AHEAD_MOST ? cycles * (speed - 1) : 0;
	while (s->left <= 0) {
		uint32_t clocks = 0;
		uint8_t level;
		if (arqTapeNext(m->tape, &s->at, false, &clocks, &level) != ARQ_TAPE_PULSE) {
			s->left = ARQ_TAPE_HZ / 100;
			return;
		}
		s->left += (int32_t) (clocks < INT32_MAX / 2 ? clocks : INT32_MAX / 2);
		tapePulse(m, clocks);
	}
}

static uint8_t serialRead(struct Bbc* m, unsigned a) {
	struct BbcSerial* const s = &m->serial;
	if (!(a & 1)) {
		s->statusRead = s->carrierSeen;
		return s->full | !s->sending << 1 | (s->carrier | s->carrierSeen) << 2 | s->frame << 4 | s->lost << 5 | s->parity << 6 | serialIrq(s) << 7;
	}
	if (s->statusRead) {
		s->carrierSeen = s->statusRead = 0;
	}
	s->full = s->lost = 0;
	interrupts(m);
	return s->data;
}

static void serialWrite(struct Bbc* m, unsigned a, uint8_t v) {
	struct BbcSerial* const s = &m->serial;
	if (a & 1) {
		static const uint16_t rates[8] = { 1, 16, 4, 128, 2, 64, 8, 256 };
		s->sending = rates[s->ula & 7] * ((s->control & 3) == 2 ? 104u : 26u) * 10;
	} else {
		s->control = v;
		if ((v & 3) == 3) {
			s->full = s->lost = s->frame = s->parity = s->carrierSeen = s->statusRead = s->bit = 0;
			s->sending = 0;
		}
	}
	interrupts(m);
}

static void ulaSerial(struct Bbc* m, uint8_t v) {
	struct BbcSerial* const s = &m->serial;
	if ((s->ula ^ v) & ULA_MOTOR) {
		s->ones = s->carrier = 0;
		memset(s->lengths, 0, sizeof(s->lengths));
	}
	s->ula = v;
}

void bbcInsertTape(struct Bbc* m, struct ArqTape* tape) {
	m->tape = tape;
	m->serial.left = 0;
	m->serial.ahead = 0;
	arqTapeSeek(&m->serial.at, 0);
}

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

void bbcTapeCommand(const struct ArqTape* tape, char command[BBC_TAPE_COMMAND]) {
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
		if (first != 0x0D || second >= 0x80 || hides) {
			strcpy(command, !starts || starts == 0xFFFF ? "*E.\"\"\r" : "*RUN\r");
		} else if (plain && n > 1 && n < 12) {
			// By name, as some look for it where it was typed
			snprintf(command, BBC_TAPE_COMMAND, "CH.\"%.*s\"\r", (int) n - 1, (const char*) p + 1);
		}
		return;
	}
}

// The disk controller's interrupt is the processor's NMI, taken as it rises
static void diskLine(struct Bbc* m) {
	bool const irq = i8271Irq(&m->fdc);
	if (irq && !m->fdcNmi) {
		m->cpu.nmi = true;
	}
	m->fdcNmi = irq;
}

static inline void tick(struct Bbc* m) {
	m->cycles++;
	bool const slow = !(m->cycles & 1);
	if (m->control & 0x10) {
		videoStep(m, 8);
	} else if (slow) {
		videoStep(m, 16);
	}
	if (slow) {
		if (m->latch & LATCH_SCAN) {
			m->keyColumn = (m->keyColumn + 1) & 15;
			if (m->keyHeld | m->keyLevel) {
				uint8_t const level = !!(m->keys[m->keyColumn] & 0xFE);
				if (level != m->keyLevel) {
					viaSync(m);
					keyLine(m);
				}
			}
		}
		if (!--m->viaDue) {
			viaSync(m);
			viaPlan(m);
		}
	}
	if (!(m->cycles & 7)) {
		i8271Run(&m->fdc, &m->drives, 8 * (1000000000 / BBC_CLOCK));
		diskLine(m);
		serialRun(m, 8);
	}
	if (m->adcWait && !--m->adcWait) {
		m->adcValue = m->sticks[m->adcControl & 3] & 0xFFF0;
		viaSync(m);
		bbcSystemInCb1(m, &m->system, 0);
	}
}

// The bus

static inline bool slowPage(uint16_t a) {
	// The two pages for boxes on the 1 MHz bus, and in the third the 6845, serial, both VIAs and the converter
	return a >= 0xFC00 && (a < 0xFE00 || a < 0xFE20 || (a >= 0xFE40 && a < 0xFE80) || (a >= 0xFEC0 && a < 0xFEE0));
}

static inline void access(struct Bbc* m, uint16_t a) {
	if (a >= 0xFC00 && a < 0xFF00 && slowPage(a)) {
		// Held until a whole cycle of the slow clock has gone by
		if (m->cycles & 1) {
			tick(m);
		}
		tick(m);
	}
	tick(m);
}

static uint8_t ioRead(struct Bbc* m, uint16_t a) {
	if (a < 0xFE00) {
		return 0xFF;
	}
	switch (a >> 4 & 15) {
	case 0x0:
		if (a & 8) {
			return serialRead(m, a);
		}
		return a & 1 ? mc6845Read(&m->crtc) : 0;
	case 0x1:
		ulaSerial(m, 0xFE);
		return 0;
	case 0x4: case 0x5:
		return bbcSystemRead(m, &m->system, a & 15);
	case 0x6: case 0x7:
		return bbcUserRead(m, &m->user, a & 15);
	case 0x8: case 0x9: {
		uint8_t const v = a & 4 ? i8271ReadData(&m->fdc) : i8271Read(&m->fdc, a & 3);
		diskLine(m);
		return v;
	}
	case 0xC: case 0xD:
		switch (a & 3) {
		case 0:
			return (m->adcControl & 15) | (m->adcValue >> 10 & 0x30) | (m->adcWait ? 0x80 : 0x40);
		case 1:
			bbcSystemInCb1(m, &m->system, 1);
			return m->adcValue >> 8;
		case 2:
			return m->adcValue & 0xFF;
		}
		return 0xFF;
	}
	// (Bit 0 low also says that there's no second processor)
	return 0xFE;
}

static void ioWrite(struct Bbc* m, uint16_t a, uint8_t v) {
	if (a < 0xFE00) {
		return;
	}
	switch (a >> 4 & 15) {
	case 0x0:
		if (!(a & 8)) {
			if (a & 1) {
				mc6845Write(&m->crtc, v);
			} else {
				mc6845Address(&m->crtc, v);
			}
		} else {
			serialWrite(m, a, v);
		}
		break;
	case 0x1:
		ulaSerial(m, v);
		break;
	case 0x2:
		ulaWrite(m, a, v);
		break;
	case 0x3:
		m->bank = v & 15;
		break;
	case 0x4: case 0x5:
		bbcSystemWrite(m, &m->system, a & 15, v);
		break;
	case 0x6: case 0x7:
		bbcUserWrite(m, &m->user, a & 15, v);
		break;
	case 0x8: case 0x9:
		if (a & 4) {
			i8271WriteData(&m->fdc, v);
		} else {
			i8271Write(&m->fdc, &m->drives, a & 3, v);
		}
		diskLine(m);
		break;
	case 0xC: case 0xD:
		if (!(a & 3)) {
			m->adcControl = v;
			m->adcWait = (v & 8 ? 10 : 4) * (BBC_CLOCK / 1000);
			bbcSystemInCb1(m, &m->system, 1);
		}
		break;
	}
}

static uint8_t bbcRead(struct Bbc* m, uint16_t a) {
	access(m, a);
	if (a < 0x8000) {
		return m->ram[a];
	}
	if (a < 0xC000) {
		return m->roms.banks[m->bank][a & 0x3FFF];
	}
	if (a >= 0xFC00 && a < 0xFF00) {
		viaSync(m);
		uint8_t const v = ioRead(m, a);
		viaPlan(m);
		return v;
	}
	return m->roms.os[a & 0x3FFF];
}

static void bbcWrite(struct Bbc* m, uint16_t a, uint8_t v) {
	access(m, a);
	if (a < 0x8000) {
		m->ram[a] = v;
	} else if (a < 0xC000) {
		if (m->roms.ram[m->bank]) {
			m->roms.banks[m->bank][a & 0x3FFF] = v;
		}
	} else if (a >= 0xFC00 && a < 0xFF00) {
		viaSync(m);
		ioWrite(m, a, v);
		viaPlan(m);
	}
}

void bbcPower(struct Bbc* m) {
	size_t const from = offsetof(struct Bbc, cpu), to = offsetof(struct Bbc, keys);
	memset((uint8_t*) m + from, 0, to - from);
	memset(m->picture, 0, sizeof(m->picture));
	mc6845Power(&m->crtc, MC6845_HD6845S);
	bbcSystemPower(&m->system);
	bbcUserPower(&m->user);
	bbcPsgPower(&m->psg);
	i8271Reset(&m->fdc);
	m->latch = 0xFF;
	m->viaSpan = m->viaDue = 1;
	m->keyLevel = m->system.ca2;
	bbcBreak(m);
}

void bbcBreak(struct Bbc* m) {
	// Only turning the power on resets the system VIA: the OS tells the two apart by its interrupt enables
	viaSync(m);
	i8271Reset(&m->fdc);
	bbcUserReset(m, &m->user);
	viaPlan(m);
	bbcCpuReset(m, &m->cpu);
}

void bbcRunFrame(struct Bbc* m) {
	m->samples = 0;
	m->frameDone = false;
	memset(m->picture, 0, sizeof(m->picture));
	m->keyHeld = 0;
	for (int i = 0; i < 16; i++) {
		m->keyHeld |= m->keys[i] & 0xFE;
	}
	m->frameFrom = m->cycles;
	uint64_t const latest = m->cycles + BBC_CLOCK / 40;
	while (!m->frameDone && m->cycles < latest) {
		bbcCpuStep(m, &m->cpu);
	}
	if (!m->frameDone) {
		m->y = 0;  // nor wait for one that doesn't come
	}
	soundSync(m);
}

// A save state: everything from the processor to the sound's place

enum { STATE_FROM = offsetof(struct Bbc, cpu), STATE_SIZE = offsetof(struct Bbc, keys) - offsetof(struct Bbc, cpu) };

size_t bbcStateSize(void) {
	return STATE_SIZE;
}

void bbcSave(const struct Bbc* m, void* out) {
	memcpy(out, (const uint8_t*) m + STATE_FROM, STATE_SIZE);
}

// A state from a file or a netplay host may hold anything: what's used as an index, a count or a switch is brought
// into range (no change to one this core saved)
bool bbcLoadState(struct Bbc* m, const void* in, size_t size) {
	if (size < STATE_SIZE) {
		return false;
	}
	memcpy((uint8_t*) m + STATE_FROM, in, STATE_SIZE);
	bbcCpuLoaded(&m->cpu);
	bbcSystemLoaded(&m->system);
	bbcUserLoaded(&m->user);
	bbcPsgLoaded(&m->psg);
	mc6845Loaded(&m->crtc);
	i8271Loaded(&m->fdc, &m->drives);
	m->bank &= 15;
	m->keyColumn &= 15;
	m->keyLevel = !!m->keyLevel;
	m->fdcNmi = !!m->fdcNmi;
	m->viaSpan = m->viaSpan < 1 ? 1 : m->viaSpan > 0x10000 ? 0x10000 : m->viaSpan;
	m->viaDue = m->viaDue < 1 ? 1 : m->viaDue > m->viaSpan ? m->viaSpan : m->viaDue;
	for (int i = 0; i < 16; i++) {
		m->palette[i] &= 15;
		m->colours[i] &= 7;
	}
	struct BbcTeletext* const t = &m->text;
	t->colour &= 7;
	t->back &= 7;
	t->held &= 0x7F;
	t->line %= 10;
	t->lower = !!t->lower;
	struct BbcSerial* const s = &m->serial;
	arqTapeLoaded(m->tape, &s->at);
	s->ones = s->ones < CARRIER_ONES ? s->ones : CARRIER_ONES;
	s->carrier = !!s->carrier;
	s->carrierSeen = !!s->carrierSeen;
	s->full = !!s->full;
	s->lost = !!s->lost;
	s->frame = !!s->frame;
	s->parity = !!s->parity;
	s->odd &= 1;
	s->bit = s->bit < 11 ? s->bit : 0;
	s->wait = s->wait < 1 ? !!s->bit : s->wait < 6 ? s->wait : 6;
	s->left = s->left < -100000 ? 0 : s->left;
	uint32_t const longest = 10 * (BBC_CLOCK / 1000);
	m->adcWait = m->adcWait < longest ? m->adcWait : longest;
	uint32_t const steps = BBC_CLOCK / 8 / BBC_SAMPLE_RATE;
	if (m->soundCount >= steps || m->soundSum > steps * 24000) {
		m->soundSum = m->soundCount = 0;
	}
	if (m->soundAt > m->cycles || m->cycles - m->soundAt > BBC_CLOCK) {
		m->soundAt = m->cycles & ~7ull;
	}
	return true;
}
