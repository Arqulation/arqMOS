/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "bbc.h"

#include <string.h>

static uint8_t bbcRead(struct Bbc* m, uint16_t a);
static inline uint8_t bbcFetch(struct Bbc* m, uint16_t a);
static void bbcWrite(struct Bbc* m, uint16_t a, uint8_t v);

#define M6502_NAME(x) bbcCpu##x
#define M6502_BUS struct Bbc
#define M6502_RD(m, a) bbcRead(m, a)
#define M6502_OPCODE(m, a) bbcFetch(m, a)
#define M6502_WR(m, a, v) bbcWrite(m, a, v)
#define M6502_NMI_HELD 1
#include "m6502.inc"
#undef M6502_NAME
#undef M6502_RD
#undef M6502_OPCODE
#undef M6502_WR
#undef M6502_CMOS

static uint8_t masterRead(struct Bbc* m, uint16_t a);
static inline uint8_t masterFetch(struct Bbc* m, uint16_t a);
static void masterWrite(struct Bbc* m, uint16_t a, uint8_t v);

#define M6502_NAME(x) masterCpu##x
#define M6502_RD(m, a) masterRead(m, a)
#define M6502_OPCODE(m, a) masterFetch(m, a)
#define M6502_WR(m, a, v) masterWrite(m, a, v)
#define M6502_CMOS 1
#include "m6502.inc"

#define SN76489_NAME(x) bbcPsg##x
#define SN76489_TI 1
#include "sn76489.inc"

enum { LATCH_SOUND = 0x01, LATCH_SCAN = 0x08 };
#define NEVER UINT64_MAX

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
	uint64_t const now = (m->cycles >> 1) - m->early;
	int const cycles = (int) (now - m->viaAt);
	if (cycles) {
		bbcSystemRun(m, &m->system, cycles);
		bbcUserRun(m, &m->user, cycles);
	}
	// Whatever changes now is seen on the 1 MHz clock's next cycle, unless viaPlan says sooner
	m->viaAt = now;
	m->viaSpan = 1;
}

static bool serialIrq(const struct BbcSerial* s) {
	return (s->control & 0x80 && (s->full || s->lost || s->carrierSeen)) || ((s->control & 0x60) == 0x20 && !s->sending);
}

static void interrupts(struct Bbc* m) {
	m->cpu.irq = bbcSystemIrq(&m->system) | bbcUserIrq(&m->user) << 1 | serialIrq(&m->serial) << 2 | (m->isMaster && m->master.access & 0x80) << 3;
}

static void viaPlan(struct Bbc* m) {
	int const a = bbcSystemNextEvent(&m->system), b = bbcUserNextEvent(&m->user);
	m->viaSpan = a < b ? a < 0x10000 ? a : 0x10000 : b < 0x10000 ? b : 0x10000;
	interrupts(m);
}

static void soundSync(struct Bbc* m);

// The Master's clock is on the system VIA too: port B's bits 6 and 7 choose it and say that port A is an address, and IC32's
// bits 1 and 2 that it's read, and when
enum { CLOCK_CHOSEN = 0x40, CLOCK_ADDRESS = 0x80, LATCH_READ = 0x02, LATCH_DATA = 0x04 };
enum { CLOCK_B = 11, CLOCK_D = 13, CLOCK_STOPPED = 0x80, CLOCK_BINARY = 0x04 };

static void clockLines(struct Bbc* m, uint8_t lines) {
	struct BbcMaster* const g = &m->master;
	g->clockLines = lines;
	if (!(lines & CLOCK_CHOSEN)) {
		return;
	}
	uint8_t const a = bbcSystemOutA(&m->system);
	if (lines & CLOCK_ADDRESS) {
		g->clockAt = a & 63;
	}
	if ((m->latch & (LATCH_DATA | LATCH_READ)) == LATCH_DATA && g->clockAt != CLOCK_D) {
		g->clock[g->clockAt] = a;
	}
}

static bool clockRead(const struct Bbc* m) {
	return m->isMaster && m->master.clockLines & CLOCK_CHOSEN && (m->latch & (LATCH_DATA | LATCH_READ)) == (LATCH_DATA | LATCH_READ);
}

// A second later, in the 24 hours that the OS has it count
static void clockSecond(struct BbcMaster* g) {
	static const uint8_t days[13] = { 31, 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
	bool const binary = g->clock[CLOCK_B] & CLOCK_BINARY;
	if (g->clock[CLOCK_B] & CLOCK_STOPPED) {
		return;
	}
	#define GET(i) (binary ? g->clock[i] : (g->clock[i] >> 4) * 10 + (g->clock[i] & 15))
	#define PUT(i, v) (g->clock[i] = (uint8_t) (binary ? (v) : (v) / 10 << 4 | (v) % 10))
	unsigned const month = GET(8) < 13 ? GET(8) : 0, longest = days[month] + (month == 2 && GET(9) % 4 == 0);
	// Seconds, minutes, hours, then the day of the week, the day, the month and the year
	static const struct { uint8_t at, from, to; } parts[] = { { 0, 0, 59 }, { 2, 0, 59 }, { 4, 0, 23 }, { 7, 1, 0 }, { 8, 1, 12 }, { 9, 0, 99 } };
	for (unsigned i = 0; i < sizeof(parts) / sizeof(*parts); i++) {
		unsigned const at = parts[i].at, now = (unsigned) GET(at), last = at == 7 ? longest : parts[i].to;
		if (at == 7) {
			PUT(6, GET(6) < 7 ? GET(6) + 1u : 1u);
		}
		if (now < last) {
			PUT(at, now + 1);
			break;
		}
		PUT(at, parts[i].from);
	}
	#undef GET
	#undef PUT
}

// The keyboard and the sound chip share the system VIA's port A

static uint8_t systemAIn(struct Bbc* m) {
	if (clockRead(m)) {
		return m->master.clock[m->master.clockAt] | (m->master.clockAt == CLOCK_D ? 0x80 : 0);
	}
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

// The scan goes on to the next column each cycle of 1 MHz
static void keySync(struct Bbc* m) {
	uint64_t const now = m->cycles >> 1;
	if (m->latch & LATCH_SCAN) {
		m->keyColumn = (m->keyColumn + (now - m->keyAt)) & 15;
	}
	m->keyAt = now;
}

// When it next finds a key, or none after one
static void keyPlan(struct Bbc* m) {
	m->keyNext = NEVER;
	if (m->latch & LATCH_SCAN && m->keyHeld | m->keyLevel) {
		for (unsigned i = 1; i <= 16; i++) {
			if (!!(m->keys[(m->keyColumn + i) & 15] & 0xFE) != m->keyLevel) {
				m->keyNext = (m->keyAt + i) << 1;
				break;
			}
		}
	}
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
	if (m->isMaster) {
		clockLines(m, m->master.clockLines);
	}
}

static void systemBOut(struct Bbc* m, uint8_t v) {
	uint8_t const bit = 1 << (v & 7), before = m->latch;
	keySync(m);
	m->latch = v & 8 ? m->latch | bit : m->latch & ~bit;
	if (before & ~m->latch & LATCH_SOUND) {
		soundSync(m);
		bbcPsgWrite(&m->psg, bbcSystemOutA(&m->system));
	}
	if (m->isMaster) {
		clockLines(m, v & (CLOCK_CHOSEN | CLOCK_ADDRESS));
	}
}

// The picture

// The teletext chip's picture comes three characters after the 6845 asks for it, the ULA's with it
enum { FIRST_X = 208, FIRST_Y = 25, TEXT_DELAY = 48 };

static void ulaColour(struct Bbc* m, unsigned n) {
	uint8_t const v = m->palette[n];
	m->colours[n] = (v & 8 && m->control & 1 ? v : v ^ 7) & 7;
}

static void ulaWrite(struct Bbc* m, uint16_t a, uint8_t v) {
	m->tilesStale = true;
	if (a & 1) {
		m->palette[v >> 4] = v & 15;
		ulaColour(m, v >> 4);
		return;
	}
	m->overText = m->control & ~v & 2 ? (TEXT_DELAY + 15) / 8 + 1 : m->overText;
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

// The chip rounds off the letters' diagonals with the line above or below
static void textGlyphs(struct Bbc* m) {
	for (unsigned code = 0x20; code < 0x80; code++) {
		for (int line = 0; line < 20; line++) {
			uint16_t const a = textGlyph(m->roms.font, code, line), b = textGlyph(m->roms.font, code, line & 1 ? line + 1 : line - 1);
			m->glyphs[code - 0x20][line] = a | (a >> 1 & b & ~(b >> 1)) | (a << 1 & b & ~(b << 1));
		}
	}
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
		unsigned const dots = mosaic ? textMosaic(code, line, separated) : m->glyphs[code - 0x20][line];
		// Twelve dots over sixteen of the ULA's
		uint8_t* const out = half ? bottom : top;
		uint8_t const ink = cursor ? colour ^ 7 : colour, paper = cursor ? t->back ^ 7 : t->back;
		for (unsigned i = 0; i < 16; i += 4) {
			unsigned const three = dots >> (9 - i / 4 * 3);
			out[i] = out[i + 1] = three & 4 ? ink : paper;
			out[i + 2] = three & 2 ? ink : paper;
			out[i + 3] = three & 1 ? ink : paper;
		}
	}
}

static inline uint16_t addressOf(const struct Bbc* m, unsigned ma) {
	if (ma & 0x2000) {
		return (ma & 0x3FF) | 0x3C00 | (ma & 0x800) << 3;
	}
	// Past the end of memory, the screen goes on from its start, which IC32 says
	static const uint8_t wraps[4] = { 8, 12, 6, 11 };
	unsigned const page = (ma >> 8) + (ma & 0x1000 ? wraps[m->latch >> 4 & 3] : 0);
	return (ma & 0xFF) << 3 | (page & 15) << 11 | (m->crtc.line & 7);
}

static inline uint8_t screenByte(const struct Bbc* m) {
	uint16_t const a = addressOf(m, m->crtc.ma);
	return m->isMaster && m->master.access & 1 && a >= 0x3000 ? m->master.more[a] : m->ram[a];
}

// A byte's dots, 8 or 16 as the 6845's clock is fast or slow
static __attribute__((noinline)) void tileMake(struct Bbc* m, unsigned data, unsigned width) {
	if (m->tilesStale) {
		memset(m->tileMade, 0, sizeof(m->tileMade));
		m->tilesStale = false;
	}
	// The byte shifts left once a dot, 1s coming in, and bits 7, 5, 3 and 1 choose the colour
	unsigned const mode = m->control >> 2 & 3;
	for (unsigned i = 0; i < width; i++) {
		unsigned const bits = (data << 16 | 0xFFFF) << (i >> (3 - mode));
		m->tiles[data][i] = m->colours[(bits >> 20 & 8) | (bits >> 19 & 4) | (bits >> 18 & 2) | (bits >> 17 & 1)];
	}
	m->tileMade[data] = true;
}

static inline const uint8_t* tileOf(struct Bbc* m, unsigned data, unsigned width) {
	if (m->tilesStale | !m->tileMade[data]) {
		tileMake(m, data, width);
	}
	return m->tiles[data];
}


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
	m->overText -= m->overText != 0;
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
			textDraw(m, screenByte(m), false, none, none);
		}
		return;
	}
	uint8_t* const top = m->picture[y * 2] + x;
	uint8_t* const bottom = m->picture[y * 2 + 1] + x;
	if (!on || (!text && c->line & 8)) {
		memset(top, cursor ? 7 : 0, width);
		memset(bottom, cursor ? 7 : 0, width);
	} else if (text) {
		textDraw(m, screenByte(m), cursor, top, bottom);
	} else {
		const uint8_t* const tile = tileOf(m, screenByte(m), width);
		for (unsigned i = 0; i < width; i++) {
			top[i] = cursor ? tile[i] ^ 7 : tile[i];
		}
		memcpy(bottom, top, width);
	}
}

// Characters that only follow the last, up to n of them: no sync, edge or cursor. How many there were
static inline __attribute__((always_inline)) unsigned videoPlain(struct Bbc* m, unsigned n, unsigned width) {
	struct Mc6845* const c = &m->crtc;
	// (In a line's first three this 6845 settles how the line ends)
	if (c->hsync | c->cursor | m->cursor | m->overText | (c->column < 3)) {
		return 0;
	}
	unsigned const last = (c->regs[0] - c->column) & 255, edge = (c->regs[1] - c->column - 1) & 255, sync = (c->regs[2] - c->column - 1) & 255;
	unsigned const cursor = ((c->regs[14] << 8 | c->regs[15]) - c->ma - 1) & 0x3FFF;
	n = last < n ? last : n;
	n = edge < n ? edge : n;
	n = sync < n ? sync : n;
	n = cursor < n ? cursor : n;
	bool const text = m->control & 2, on = c->de && (c->regs[8] >> 4 & 3) != 3;
	if (!n) {
		return 0;
	}
	unsigned x = m->x - FIRST_X + (text ? TEXT_DELAY : 0);
	unsigned const y = m->y - FIRST_Y;
	m->x += n * width;
	if (on) {
		m->shown = 1;
	}
	if (on && text) {
		for (unsigned i = 0; i < n; i++, x += width) {
			uint8_t none[16];
			bool const seen = x <= BBC_WIDTH - 16u && y < BBC_HEIGHT / 2;
			c->column++;
			c->ma = (c->start + c->column) & 0x3FFF;
			textDraw(m, screenByte(m), false, seen ? m->picture[y * 2] + x : none, seen ? m->picture[y * 2 + 1] + x : none);
		}
		return n;
	}
	if (!on || c->line & 8 || y >= BBC_HEIGHT / 2) {
		// (The picture is black to begin with)
		c->column += n;
		c->ma = (c->start + c->column) & 0x3FFF;
		return n;
	}
	uint8_t* const top = m->picture[y * 2];
	uint8_t* const bottom = m->picture[y * 2 + 1];
	for (unsigned i = 0; i < n; i++, x += width) {
		c->column++;
		c->ma = (c->start + c->column) & 0x3FFF;
		if (x <= BBC_WIDTH - 16u) {
			const uint8_t* const tile = tileOf(m, screenByte(m), width);
			memcpy(top + x, tile, width);
			memcpy(bottom + x, tile, width);
		}
	}
	return n;
}

static void videoRun(struct Bbc* m, unsigned n) {
	unsigned const width = m->control & 0x10 ? 8 : 16;
	while (n) {
		unsigned const plain = m->crtcWritten ? 0 : width == 8 ? videoPlain(m, n, 8) : videoPlain(m, n, 16);
		n -= plain;
		if (n && !plain) {
			if (width == 8) {
				videoStep(m, 8);
			} else {
				videoStep(m, 16);
			}
			m->crtcWritten = false;
			n--;
		}
	}
}

static void videoSync(struct Bbc* m) {
	unsigned const n = m->control & 0x10 ? (unsigned) (m->cycles - m->videoAt) : (unsigned) ((m->cycles >> 1) - (m->videoAt >> 1));
	m->videoAt = m->cycles;
	videoRun(m, n);
}

// The vertical sync only changes with a new line, or just after the 6845 is written to. Until then the picture may wait, but for
// writes to what it shows
static void videoPlan(struct Bbc* m) {
	const struct Mc6845* const c = &m->crtc;
	unsigned const n = m->crtcWritten ? 1 : ((c->regs[0] - c->column) & 255) + 1u;
	m->videoNext = m->control & 0x10 ? m->videoAt + n : ((m->videoAt >> 1) + n) << 1;
	unsigned const first = (c->start + c->column) & 0x3FFF, last = first + n;
	unsigned const from = addressOf(m, first) & 0x7800, to = addressOf(m, last & 0x3FFF) & 0x7800;
	m->shownFrom = from;
	m->shownSize = to - from + 0x800;
	if (to < from || (first ^ last) & 0x6000) {
		m->shownFrom = 0;
		m->shownSize = 0x8000;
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

// The cassette: the serial ULA makes bits of the tape's waves, and the 6850 makes bytes of the bits

enum { ULA_MOTOR = 0x80, ULA_RS423 = 0x40 };
enum { CARRIER_ONES = 100 };            // the 1s that make a carrier tone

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

static void tapeBit(void* machine, int bit) {
	struct Bbc* const m = machine;
	struct BbcSerial* const s = &m->serial;
	if (bit != 1) {
		s->ones = s->carrier = 0;
		if (bit == ACORN_GAP) {
			return;
		}
	} else if (s->ones < CARRIER_ONES && ++s->ones == CARRIER_ONES) {
		s->carrier = 1;
		s->carrierSeen = 1;
		interrupts(m);
	}
	serialBit(m, (unsigned) bit);
}

static void serialRun(struct Bbc* m, unsigned cycles) {
	struct BbcSerial* const s = &m->serial;
	if (s->sending) {
		s->sending = s->sending > cycles ? s->sending - cycles : 0;
		if (!s->sending) {
			interrupts(m);
		}
	}
	if (m->tape && (s->ula & (ULA_MOTOR | ULA_RS423)) == ULA_MOTOR) {
		acornTapeRun(&s->tape, m->tape, m->tapeSpeed, cycles, s->full, false, m, tapeBit);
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
		memset(s->tape.lengths, 0, sizeof(s->tape.lengths));
	}
	s->ula = v;
}

void bbcInsertTape(struct Bbc* m, struct ArqTape* tape) {
	m->tape = tape;
	m->serial.tape.left = 0;
	m->serial.tape.ahead = 0;
	arqTapeSeek(&m->serial.tape.at, 0);
}

// The disk controller's interrupt is the processor's NMI, taken as it rises
static void diskLine(struct Bbc* m) {
	bool const irq = m->isMaster ? wd179xDrq(&m->master.fdc) || wd179xIntrq(&m->master.fdc) : i8271Irq(&m->fdc);
	if (irq && !m->fdcNmi) {
		m->cpu.nmi = true;
	}
	m->fdcNmi = irq;
}

// The disks go round, the tape runs and what's sent goes out every eight cycles; while none of them does anything more, they wait too
static bool diskQuiet(const struct Bbc* m) {
	const struct BbcSerial* const s = &m->serial;
	const struct Wd179x* const f = &m->master.fdc;
	return !s->sending && !(m->tape && (s->ula & (ULA_MOTOR | ULA_RS423)) == ULA_MOTOR) &&
		!(m->isMaster ? f->busy | f->motor | (f->spinning != 0) : m->fdc.busy | m->fdc.step);
}

static void diskSync(struct Bbc* m) {
	unsigned const cycles = (unsigned) ((m->cycles & ~7ull) - m->diskAt);
	m->diskAt += cycles;
	if (cycles && !m->isMaster) {
		i8271Run(&m->fdc, &m->drives, cycles * (1000000000 / BBC_CLOCK));
	} else if (cycles) {
		wd179xRun(&m->master.fdc, &m->masterDrives, cycles * (1000000000 / BBC_CLOCK));
	}
}

static inline uint64_t sooner(uint64_t a, uint64_t b) {
	return a < b ? a : b;
}

static void plan(struct Bbc* m) {
	uint64_t next = sooner(m->videoNext, sooner(m->keyNext, (m->viaAt + (uint64_t) m->viaSpan) << 1));
	next = sooner(next, diskQuiet(m) ? NEVER : m->diskAt + 8);
	next = sooner(next, m->adcAt ? m->adcAt : NEVER);
	m->next = sooner(next, m->isMaster ? m->master.secondAt : NEVER);
}

static __attribute__((noinline)) void events(struct Bbc* m) {
	uint64_t const now = m->cycles;
	m->early = !(now & 1);
	if (now >= m->videoNext) {
		videoSync(m);
		videoPlan(m);
	}
	if (now >= m->keyNext) {
		keySync(m);
		viaSync(m);
		keyLine(m);
		keyPlan(m);
	}
	m->early = false;
	if (now >> 1 >= m->viaAt + (uint64_t) m->viaSpan) {
		viaSync(m);
		viaPlan(m);
	}
	if (now >= m->diskAt + 8 && !diskQuiet(m)) {
		diskSync(m);
		diskLine(m);
		serialRun(m, 8);
	}
	if (m->isMaster && now >= m->master.secondAt) {
		m->master.secondAt += BBC_CLOCK;
		clockSecond(&m->master);
	}
	if (m->adcAt && now >= m->adcAt) {
		m->adcAt = 0;
		m->adcValue = m->sticks[m->adcControl & 3] & 0xFFF0;
		viaSync(m);
		bbcSystemInCb1(m, &m->system, 0);
	}
	plan(m);
}

static inline void tick(struct Bbc* m) {
	if (++m->cycles >= m->next) {
		events(m);
	}
}

// Before and after a register is read or written
static void ioBegin(struct Bbc* m, bool write) {
	if (write) {
		videoSync(m);
	}
	diskSync(m);
	viaSync(m);
}

static void ioEnd(struct Bbc* m, bool write) {
	if (write) {
		videoPlan(m);
	}
	keyPlan(m);
	viaPlan(m);
	plan(m);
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

static uint8_t converterRead(struct Bbc* m, unsigned a);
static void converterWrite(struct Bbc* m, unsigned a, uint8_t v);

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
		return converterRead(m, a);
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
			m->crtcWritten = true;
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
		converterWrite(m, a, v);
		break;
	}
}

static uint8_t converterRead(struct Bbc* m, unsigned a) {
	switch (a & 3) {
	case 0:
		return (m->adcControl & 15) | (m->adcValue >> 10 & 0x30) | (m->adcAt ? 0x80 : 0x40);
	case 1:
		bbcSystemInCb1(m, &m->system, 1);
		return m->adcValue >> 8;
	case 2:
		return m->adcValue & 0xFF;
	}
	return 0xFF;
}

static void converterWrite(struct Bbc* m, unsigned a, uint8_t v) {
	if (!(a & 3)) {
		m->adcControl = v;
		m->adcAt = m->cycles + (v & 8 ? 10 : 4) * (BBC_CLOCK / 1000);
		bbcSystemInCb1(m, &m->system, 1);
	}
}

// The picture up to now has what was in memory before this
static inline void shownWrite(struct Bbc* m, uint16_t a) {
	if ((uint16_t) (a - m->shownFrom) < m->shownSize) {
		videoSync(m);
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
		ioBegin(m, false);
		uint8_t const v = ioRead(m, a);
		ioEnd(m, false);
		return v;
	}
	return m->roms.os[a & 0x3FFF];
}

// An instruction's first byte from plain memory, in the processor's step itself (one for every instruction)
static inline __attribute__((always_inline)) uint8_t bbcFetch(struct Bbc* m, uint16_t a) {
	if (a >= 0xFC00 && a < 0xFF00) {
		return bbcRead(m, a);
	}
	access(m, a);
	return a < 0x8000 ? m->ram[a] : a < 0xC000 ? m->roms.banks[m->bank][a & 0x3FFF] : m->roms.os[a & 0x3FFF];
}

static void bbcWrite(struct Bbc* m, uint16_t a, uint8_t v) {
	access(m, a);
	if (a < 0x8000) {
		shownWrite(m, a);
		m->ram[a] = v;
	} else if (a < 0xC000) {
		if (m->roms.ram[m->bank]) {
			m->roms.banks[m->bank][a & 0x3FFF] = v;
		}
	} else if (a >= 0xFC00 && a < 0xFF00) {
		ioBegin(m, true);
		ioWrite(m, a, v);
		ioEnd(m, true);
	}
}

// The Master's

enum { ACCESS_SHOWN = 1, ACCESS_SCREEN = 2, ACCESS_LYNNE = 4, ACCESS_HAZEL = 8, ACCESS_ROM = 0x40, SELECT_ANDY = 0x80 };

static void masterAccess(struct Bbc* m, uint16_t a) {
	if (a >= 0xFC00 && (a < 0xFE20 || (a >= 0xFE40 && a < 0xFE80))) {
		if (m->cycles & 1) {
			tick(m);
		}
		tick(m);
	}
	tick(m);
}

// Where an address below FC00 is, or NULL for a ROM
static inline uint8_t* masterRam(struct Bbc* m, uint16_t a) {
	struct BbcMaster* const g = &m->master;
	if (a < 0x8000) {
		return (a >= 0x3000 && g->data ? g->more : m->ram) + a;
	}
	if (a < 0xC000) {
		if (g->select & SELECT_ANDY && a < 0x9000) {
			return g->more + (a & 0xFFF);
		}
		return (m->bank & 12) == 4 ? g->sideways[m->bank & 3] + (a & 0x3FFF) : NULL;
	}
	return g->access & ACCESS_HAZEL && a < 0xE000 ? g->more + 0x1000 + (a & 0x1FFF) : NULL;
}

static uint8_t masterIoRead(struct Bbc* m, uint16_t a) {
	switch (a >> 2 & 63) {
	case 0x06: case 0x07:
		return converterRead(m, a);
	case 0x0A: case 0x0B: {
		uint8_t const v = wd179xRead(&m->master.fdc, &m->masterDrives, a & 3);
		diskLine(m);
		return v;
	}
	case 0x0C:
		return m->master.select;
	case 0x0D:
		return m->master.access;
	}
	unsigned const row = a >> 4 & 15;
	return a < 0xFE00 ? 0xFF : (row == 0 || (row >= 4 && row < 8)) ? ioRead(m, a) : 0xFE;
}

static void masterIoWrite(struct Bbc* m, uint16_t a, uint8_t v) {
	struct BbcMaster* const g = &m->master;
	if (a < 0xFE00) {
		return;
	}
	switch (a >> 2 & 63) {
	case 0x06: case 0x07:
		converterWrite(m, a, v);
		return;
	case 0x09:
		g->drive = v;
		wd179xSelect(&g->fdc, v & 2 ? 1 : v & 1 ? 0 : WD179X_NO_DRIVE, v >> 4 & 1);
		wd179xSingle(&g->fdc, v & 0x20);
		if (!(v & 4)) {
			wd179xReset(&g->fdc, &m->masterDrives);
		}
		diskLine(m);
		return;
	case 0x0A: case 0x0B:
		wd179xWrite(&g->fdc, &m->masterDrives, a & 3, v);
		diskLine(m);
		return;
	case 0x0C:
		g->select = v & (SELECT_ANDY | 15);
		m->bank = v & 15;
		return;
	case 0x0D:
		g->access = v;
		return;
	}
	unsigned const row = a >> 4 & 15;
	if (row < 2 || (a & 0xFC) == 0x20 || (row >= 4 && row < 8)) {
		ioWrite(m, a, v);
	}
}

static uint8_t masterRead(struct Bbc* m, uint16_t a) {
	masterAccess(m, a);
	if (a >= 0xFC00 && a < 0xFF00 && !(m->master.access & ACCESS_ROM)) {
		ioBegin(m, false);
		uint8_t const v = masterIoRead(m, a);
		ioEnd(m, false);
		return v;
	}
	const uint8_t* const ram = masterRam(m, a);
	return ram ? *ram : a < 0xC000 ? m->roms.banks[m->bank][a & 0x3FFF] : m->roms.os[a & 0x3FFF];
}

static inline __attribute__((always_inline)) uint8_t masterFetch(struct Bbc* m, uint16_t a) {
	if (a >= 0xFC00 && a < 0xFF00) {
		return masterRead(m, a);
	}
	masterAccess(m, a);
	const uint8_t* const ram = masterRam(m, a);
	return ram ? *ram : a < 0xC000 ? m->roms.banks[m->bank][a & 0x3FFF] : m->roms.os[a & 0x3FFF];
}

static void masterWrite(struct Bbc* m, uint16_t a, uint8_t v) {
	masterAccess(m, a);
	uint8_t* const ram = masterRam(m, a);
	if (ram) {
		shownWrite(m, a);
		*ram = v;
	} else if (a < 0xC000 && m->roms.ram[m->bank]) {
		m->roms.banks[m->bank][a & 0x3FFF] = v;
	} else if (a >= 0xFC00 && a < 0xFF00) {
		ioBegin(m, true);
		masterIoWrite(m, a, v);
		ioEnd(m, true);
	}
}

static inline void masterStep(struct Bbc* m) {
	// The OS's own instructions that draw, from C000 to DFFF, reach the screen that's in use
	uint8_t const how = m->master.access;
	m->master.data = how & ACCESS_LYNNE || (how & ACCESS_SCREEN && m->cpu.pc >= 0xC000 && m->cpu.pc < 0xE000);
	masterCpuStep(m, &m->cpu);
}

// Between frames every part is at the cycle that the processor is
static void placesFromNow(struct Bbc* m) {
	m->videoAt = m->cycles;
	m->diskAt = m->cycles & ~7ull;
	m->keyAt = m->cycles >> 1;
	m->early = false;
	m->crtcWritten = m->tilesStale = true;
	m->overText = 0;
}

void bbcPower(struct Bbc* m) {
	uint8_t clock[sizeof(m->master.clock)];
	memcpy(clock, m->master.clock, sizeof(clock));
	size_t const from = offsetof(struct Bbc, cpu), to = offsetof(struct Bbc, keys);
	memset((uint8_t*) m + from, 0, to - from);
	memcpy(m->master.clock, clock, sizeof(clock));
	m->master.secondAt = BBC_CLOCK;
	wd179xSelect(&m->master.fdc, WD179X_NO_DRIVE, 0);
	memset(m->picture, 0, sizeof(m->picture));
	mc6845Power(&m->crtc, MC6845_HD6845S);
	bbcSystemPower(&m->system);
	bbcUserPower(&m->user);
	bbcPsgPower(&m->psg);
	i8271Reset(&m->fdc);
	m->latch = 0xFF;
	m->viaSpan = 1;
	placesFromNow(m);
	textGlyphs(m);
	m->keyLevel = m->system.ca2;
	bbcBreak(m);
}

void bbcBreak(struct Bbc* m) {
	// Only turning the power on resets the system VIA: the OS tells the two apart by its interrupt enables
	viaSync(m);
	i8271Reset(&m->fdc);
	bbcUserReset(m, &m->user);
	viaPlan(m);
	if (m->isMaster) {
		wd179xReset(&m->master.fdc, &m->masterDrives);
		m->master.access = m->master.data = 0;
		masterCpuReset(m, &m->cpu);
		return;
	}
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
	videoPlan(m);
	keyPlan(m);
	plan(m);
	if (m->isMaster) {
		while (!m->frameDone && m->cycles < latest) {
			masterStep(m);
		}
	}
	while (!m->frameDone && m->cycles < latest) {
		bbcCpuStep(m, &m->cpu);
	}
	if (!m->frameDone) {
		m->y = 0;  // nor wait for one that doesn't come
	}
	videoSync(m);
	diskSync(m);
	keySync(m);
	soundSync(m);
}

// A save state: everything from the processor to the sound's place

enum { STATE_FROM = offsetof(struct Bbc, cpu), MASTER_FROM = offsetof(struct Bbc, master), STATE_TO = offsetof(struct Bbc, keys) };

size_t bbcStateSize(const struct Bbc* m) {
	return (m->isMaster ? STATE_TO : MASTER_FROM) - STATE_FROM;
}

void bbcSave(const struct Bbc* m, void* out) {
	memcpy(out, (const uint8_t*) m + STATE_FROM, bbcStateSize(m));
}

// A state from a file or a netplay host may hold anything: what's used as an index, a count or a switch is brought
// into range (no change to one this core saved)
bool bbcLoadState(struct Bbc* m, const void* in, size_t size) {
	if (size < bbcStateSize(m)) {
		return false;
	}
	memcpy((uint8_t*) m + STATE_FROM, in, bbcStateSize(m));
	m->cycles &= UINT64_MAX >> 2;  // (what's added to it never comes round to 0)
	if (m->isMaster) {
		masterCpuLoaded(&m->cpu);
		wd179xLoaded(&m->master.fdc, &m->masterDrives);
		m->master.clockAt &= 63;
		m->master.secondAt = m->master.secondAt - m->cycles - 1 < BBC_CLOCK ? (m->master.secondAt + 7) & ~7ull : (m->cycles & ~7ull) + BBC_CLOCK;
	} else {
		bbcCpuLoaded(&m->cpu);
	}
	bbcSystemLoaded(&m->system);
	bbcUserLoaded(&m->user);
	bbcPsgLoaded(&m->psg);
	mc6845Loaded(&m->crtc);
	i8271Loaded(&m->fdc, &m->drives);
	m->bank &= 15;
	m->keyColumn &= 15;
	m->keyLevel = !!m->keyLevel;
	m->fdcNmi = !!m->fdcNmi;
	uint64_t const slow = m->cycles >> 1;
	m->viaSpan = m->viaSpan < 1 ? 1 : m->viaSpan > 0x10000 ? 0x10000 : m->viaSpan;
	m->viaAt = m->viaAt <= slow && m->viaAt + (uint64_t) m->viaSpan > slow ? m->viaAt : slow;
	placesFromNow(m);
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
	acornTapeLoaded(&s->tape, m->tape);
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
	uint32_t const longest = 10 * (BBC_CLOCK / 1000);
	m->adcAt = !m->adcAt || m->adcAt - m->cycles - 1 < longest ? m->adcAt : m->cycles + longest;
	uint32_t const steps = BBC_CLOCK / 8 / BBC_SAMPLE_RATE;
	if (m->soundCount >= steps || m->soundSum > steps * 24000) {
		m->soundSum = m->soundCount = 0;
	}
	if (m->soundAt > m->cycles || m->cycles - m->soundAt > BBC_CLOCK) {
		m->soundAt = m->cycles & ~7ull;
	}
	return true;
}
