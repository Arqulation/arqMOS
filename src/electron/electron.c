/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "electron.h"

#include <string.h>

static uint8_t elkRead(struct Electron* m, uint16_t a);
static void elkWrite(struct Electron* m, uint16_t a, uint8_t v);

#define M6502_NAME(x) elkCpu##x
#define M6502_BUS struct Electron
#define M6502_RD(m, a) elkRead(m, a)
#define M6502_WR(m, a, v) elkWrite(m, a, v)
#include "m6502.inc"

enum { INT_ANY = 0x01, INT_POWER = 0x02, INT_DISPLAY = 0x04, INT_CLOCK = 0x08, INT_FULL = 0x10, INT_EMPTY = 0x20, INT_TONE = 0x40 };
enum { TAPE_IN, SOUND, TAPE_OUT };
enum { LINE_CYCLES = 128, SHOWN_CYCLES = 80, SHOWN_LINES = 256, CLOCK_LINE = 100 };
enum { MARGIN_X = (ELK_WIDTH - 640) / 2, MARGIN_Y = (ELK_HEIGHT - 2 * SHOWN_LINES) / 2 };

// How much memory each mode's screen takes, the bits of its pixels, the lines of a character row, and those shown
static const struct Mode { uint16_t size; uint8_t bits, rowLines; uint16_t lines; } modes[8] = {
	{ 0x5000, 1, 8, 256 }, { 0x5000, 2, 8, 256 }, { 0x5000, 4, 8, 256 }, { 0x4000, 1, 10, 250 },
	{ 0x2800, 1, 8, 256 }, { 0x2800, 2, 8, 256 }, { 0x2000, 1, 10, 250 }, { 0x2000, 1, 10, 250 },
};

static inline unsigned mode(const struct Electron* m) {
	return m->control >> 3 & 7;
}

static inline unsigned cassette(const struct Electron* m) {
	return m->control >> 1 & 3;
}

static void interrupts(struct Electron* m) {
	m->status = (uint8_t) ((m->status & ~INT_ANY) | !!(m->status & m->enabled & 0x7C));
	m->cpu.irq = m->status & INT_ANY;
}

// The picture

static void paletteWrite(struct Electron* m, unsigned n, uint8_t v) {
	// Two registers for each four colours: a colour's red, green and blue are scattered over them, and are on when 0
	static const uint8_t first[4] = { 0, 4, 5, 1 };
	m->palette[n] = v;
	m->tilesStale = true;
	unsigned const low = ~m->palette[n & 6], high = ~m->palette[n | 1];
	uint8_t* const c = &m->colours[first[n >> 1]];
	c[0] = (uint8_t) ((high & 1) | (high >> 4 & 1) << 1 | (low >> 4 & 1) << 2);
	c[2] = (uint8_t) ((high >> 1 & 1) | (high >> 5 & 1) << 1 | (low >> 5 & 1) << 2);
	c[8] = (uint8_t) ((high >> 2 & 1) | (low >> 2 & 1) << 1 | (low >> 6 & 1) << 2);
	c[10] = (uint8_t) ((high >> 3 & 1) | (low >> 3 & 1) << 1 | (low >> 7 & 1) << 2);
}

static __attribute__((noinline)) void tileMake(struct Electron* m, uint8_t byte) {
	if (m->tilesStale) {
		memset(m->tileMade, 0, sizeof(m->tileMade));
		m->tilesStale = false;
	}
	unsigned const bits = modes[mode(m)].bits, wide = mode(m) >> 2 & 1;
	unsigned const mask = bits == 1 ? 8 : bits == 2 ? 10 : 15, dots = bits << wide;
	for (unsigned x = 0; x < 8u << wide; x++) {
		unsigned const data = (unsigned) byte << (x / dots);
		m->tiles[byte][x] = m->colours[((data >> 4 & 8) | (data >> 3 & 4) | (data >> 2 & 2) | (data >> 1 & 1)) & mask];
	}
	m->tileMade[byte] = true;
}

// Draws the line as far as the beam has got
static void draw(struct Electron* m) {
	unsigned const to = m->x < SHOWN_CYCLES ? m->x : SHOWN_CYCLES, from = m->drawn;
	const struct Mode* const now = &modes[mode(m)];
	if (from >= to || m->y >= SHOWN_LINES) {
		return;
	}
	m->drawn = (uint8_t) to;
	if (m->y >= now->lines || m->rowLine >= 8) {
		return;  // (black already)
	}
	bool const wide = mode(m) & 4;
	uint8_t* out = &m->picture[MARGIN_Y + 2 * m->y][MARGIN_X + 8 * from];
	uint8_t* const top = out;
	for (unsigned i = from; i < to; i++) {
		uint32_t a = m->row + m->rowLine + 8u * (wide ? i >> 1 : i);
		while (a >= 0x8000) {
			a -= now->size;
		}
		// (A byte of a mode with 40 to a line takes two cycles)
		uint8_t const byte = m->ram[a];
		if (m->tilesStale | !m->tileMade[byte]) {
			tileMake(m, byte);
		}
		memcpy(out, m->tiles[byte] + (wide ? 8 * (i & 1) : 0), 8);
		out += 8;
	}
	memcpy(top + ELK_WIDTH, top, 8 * (to - from));
}

static void lineEnd(struct Electron* m) {
	const struct Mode* const now = &modes[mode(m)];
	m->x = m->drawn = 0;
	if (++m->rowLine >= now->rowLines) {
		m->rowLine = 0;
		m->row += mode(m) & 4 ? 320 : 640;
		if (m->row >= 0x8000) {
			m->row -= now->size;
		}
	}
	m->y++;
	if (m->y == CLOCK_LINE) {
		m->status |= INT_CLOCK;
		interrupts(m);
	} else if (m->y == now->lines) {
		m->status |= INT_DISPLAY;
		interrupts(m);
	} else if (m->y >= 312u + m->odd) {
		// (Two fields are 625 lines)
		m->odd ^= 1;
		m->y = 0;
		m->rowLine = 0;
		m->row = m->start;
	}
	if (m->y == SHOWN_LINES) {
		m->frameDone = true;
	}
}

// The sound: a square wave, or nothing

static void soundSync(struct Electron* m) {
	uint32_t const step = ELK_CLOCK / ELK_SAMPLE_RATE, half = 32 * (m->divider + 1u);
	bool const on = cassette(m) == SOUND;
	uint64_t left = m->cycles - m->soundAt;
	m->soundAt = m->cycles;
	while (left) {
		uint32_t n = step - m->soundCount;
		n = left < n ? (uint32_t) left : n;
		n = m->toggle < n ? m->toggle : n;
		m->soundSum += on ? m->high ? (int32_t) n : -(int32_t) n : 0;
		m->soundCount += n;
		left -= n;
		if (!(m->toggle -= n)) {
			m->toggle = half;
			m->high ^= 1;
		}
		if (m->soundCount == step) {
			if (m->samples < ELK_MAX_SAMPLES) {
				m->sound[m->samples++] = (int16_t) (m->soundSum * (5000 / (int32_t) step));
			}
			m->soundSum = 0;
			m->soundCount = 0;
		}
	}
}

// The cassette

static void tapeBit(void* machine, int bit) {
	struct Electron* const m = machine;
	if (cassette(m) != TAPE_IN || bit < 0) {
		m->bit = m->ones = 0;
		return;
	}
	if (!m->bit) {
		if (!bit) {
			m->bit = 1;
			m->ones = 0;
		} else if (m->ones < 10 && ++m->ones == 10) {
			m->status |= INT_TONE;
			interrupts(m);
		}
		return;
	}
	if (m->bit <= 8) {
		m->shift = (uint8_t) (m->shift >> 1 | bit << 7);
		m->bit++;
		return;
	}
	m->bit = 0;
	if (bit) {
		m->data = m->shift;
		m->status |= INT_FULL;
		interrupts(m);
	}
}

static void cassetteRun(struct Electron* m, unsigned cycles) {
	if (m->sending) {
		m->sending = m->sending > cycles ? m->sending - cycles : 0;
		if (!m->sending && cassette(m) == TAPE_OUT) {
			m->status |= INT_EMPTY;
			interrupts(m);
		}
	}
	if (m->tape && (m->control & 0x40)) {
		// (Between blocks the system has the tape's interrupts off while it prints, which takes long in Modes 0 to 3)
		bool const busy = !(m->enabled & (INT_FULL | INT_TONE));
		acornTapeRun(&m->tapeAt, m->tape, m->tapeSpeed, cycles, cassette(m) == TAPE_IN && (m->status & INT_FULL), busy, m, tapeBit);
	}
}

void electronInsertTape(struct Electron* m, struct ArqTape* tape) {
	m->tape = tape;
	memset(&m->tapeAt, 0, sizeof(m->tapeAt));
	arqTapeSeek(&m->tapeAt.at, 0);
}

// The bus

static inline void tick(struct Electron* m) {
	m->cycles++;
	m->x++;
	if (m->x == SHOWN_CYCLES) {
		draw(m);
	} else if (m->x == LINE_CYCLES) {
		lineEnd(m);
	}
	if (!(m->cycles & 7)) {
		cassetteRun(m, 8);
	}
}

static inline void slowly(struct Electron* m) {
	// Held until a whole cycle of the slow clock has gone by
	if (m->cycles & 1) {
		tick(m);
	}
	tick(m);
	tick(m);
}

static inline void ramAccess(struct Electron* m) {
	// The modes with 80 bytes to a line leave the processor none of the RAM's time while they show one
	if (!(mode(m) & 4)) {
		while (m->x < SHOWN_CYCLES && m->y < modes[mode(m)].lines && m->rowLine < 8) {
			tick(m);
		}
	}
	slowly(m);
}

static uint8_t ulaRead(struct Electron* m, unsigned a) {
	switch (a & 15) {
	case 0: {
		uint8_t const v = m->status | 0x80;
		m->status &= ~INT_POWER;
		return v;
	}
	case 4:
		m->status &= ~INT_FULL;
		interrupts(m);
		return m->data;
	}
	return m->roms.os[0x3E00 | (a & 0xFF)];
}

static void chooseBank(struct Electron* m) {
	m->bank = (m->ulaBank & 12) == 8 ? m->ulaBank : m->outerBank;
}

static void ulaWrite(struct Electron* m, unsigned a, uint8_t v) {
	draw(m);
	switch (a & 15) {
	case 0:
		m->enabled = v;
		interrupts(m);
		break;
	case 2:
		m->start = (uint16_t) ((m->start & 0x7E00) | (v & 0xE0) << 1);
		break;
	case 3:
		m->start = (uint16_t) ((m->start & 0x1C0) | (v & 0x3F) << 9);
		break;
	case 4:
		m->status &= ~INT_EMPTY;
		m->sending = 10 * (ELK_CLOCK / 1200);
		interrupts(m);
		break;
	case 5:
		// The keyboard's and BASIC's are only left by way of 12 to 15. What's plugged in sees FE05 too, but takes a bank only
		// from what clears no interrupt
		if ((m->ulaBank & 12) != 8 || (v & 8)) {
			m->ulaBank = v & 15;
		}
		if (!(v & 0xF0)) {
			m->outerBank = v & 15;
		}
		chooseBank(m);
		m->status &= (uint8_t) ~((v & 0x10 ? INT_DISPLAY : 0) | (v & 0x20 ? INT_CLOCK : 0) | (v & 0x40 ? INT_TONE : 0));
		interrupts(m);
		break;
	case 6:
		soundSync(m);
		m->divider = v;
		break;
	case 7: {
		soundSync(m);
		unsigned const before = cassette(m);
		m->control = v;
		m->tilesStale = true;
		if (cassette(m) != before) {
			m->bit = m->ones = 0;
			if (cassette(m) == TAPE_OUT) {
				// (Some programs count on this)
				m->status |= INT_FULL;
				m->sending = 10 * (ELK_CLOCK / 1200);
				interrupts(m);
			}
		}
		break;
	}
	case 8: case 9: case 10: case 11: case 12: case 13: case 14: case 15:
		paletteWrite(m, a & 7, v);
		break;
	}
}

// The Plus 1's registers: the converter's, and one for its state, the printer and the joysticks' buttons (0 while pressed)

enum { CONVERTING = 80 };

static uint8_t clamped(int v) {
	return (uint8_t) (v < 0 ? 0 : v > 255 ? 255 : v);
}

static uint8_t plus1Read(struct Electron* m, uint16_t a) {
	if (a == 0xFC70) {
		m->convertedAt = ~(uint64_t) 0;
		return m->converted;
	}
	return a == 0xFC72 ? (uint8_t) (0x0F | (m->cycles < m->convertedAt) << 6 | (~m->fire & 1) << 4 | (~m->fire & 2) << 4) : 0xFF;
}

static void plus1Write(struct Electron* m, uint16_t a, uint8_t v) {
	if (a != 0xFC70) {
		return;
	}
	const uint8_t* const in = m->sticks;
	unsigned const n = v & 3;
	// One input alone, one against the fourth, or one of a pair against the other
	m->converted = (v & 12) == 4 ? in[n] : (v & 12) == 12 ? (n == 3 ? 0 : clamped(255 - (in[3] - in[n]))) : clamped(255 - (in[n ^ 1] - in[n]));
	m->convertedAt = m->cycles + CONVERTING;
}

// The Plus 3: the controller's registers, and one for its drive, side, density and reset. Nothing it does interrupts

static void fdcRun(struct Electron* m) {
	wd179xRun(&m->fdc, &m->drives, (uint32_t) (m->cycles - m->fdcAt) * (1000000000 / ELK_CLOCK));
	m->fdcAt = m->cycles;
}

static uint8_t plus3Read(struct Electron* m, uint16_t a) {
	fdcRun(m);
	return wd179xRead(&m->fdc, &m->drives, a & 3);
}

static void plus3Write(struct Electron* m, uint16_t a, uint8_t v) {
	fdcRun(m);
	if (a != 0xFCC0) {
		wd179xWrite(&m->fdc, &m->drives, a & 3, v);
		return;
	}
	wd179xSelect(&m->fdc, v & 2 ? 1 : v & 1 ? 0 : WD179X_NO_DRIVE, v >> 2 & 1);
	wd179xSingle(&m->fdc, v & 8);
	if (!(v & 0x20)) {
		wd179xReset(&m->fdc, &m->drives);
	}
}

static uint8_t expansionRead(struct Electron* m, uint16_t a) {
	return m->plus3 && (a & 0xFFFC) == 0xFCC4 ? plus3Read(m, a) : m->plus1 ? plus1Read(m, a) : 0xFF;
}

static uint8_t elkRead(struct Electron* m, uint16_t a) {
	if (a < 0x8000) {
		ramAccess(m);
		return m->ram[a];
	}
	if (a < 0xC000) {
		if ((m->bank & 14) == 8) {
			// Each of the address's low 14 bits that's 0 picks a column
			slowly(m);
			uint8_t v = 0;
			for (unsigned i = 0; i < ELK_KEY_COLUMNS; i++) {
				v |= a >> i & 1 ? 0 : m->keys[i];
			}
			return v & 15;
		}
		tick(m);
		return m->bank == 4 && a >= 0xB000 && m->plus3Ram ? m->diskRam[a & 0xFFF] : m->roms.banks[m->bank][a & 0x3FFF];
	}
	if (a >= 0xFC00 && a < 0xFF00) {
		slowly(m);
		return a >= 0xFE00 ? ulaRead(m, a) : expansionRead(m, a);
	}
	tick(m);
	return m->roms.os[a & 0x3FFF];
}

static void elkWrite(struct Electron* m, uint16_t a, uint8_t v) {
	if (a < 0x8000) {
		ramAccess(m);
		if (m->x < SHOWN_CYCLES) {
			draw(m);
		}
		m->ram[a] = v;
	} else if (a >= 0xFC00 && a < 0xFF00) {
		slowly(m);
		if (a >= 0xFE00) {
			ulaWrite(m, a, v);
		} else if (m->plus3 && (a == 0xFCC0 || (a & 0xFFFC) == 0xFCC4)) {
			plus3Write(m, a, v);
		} else if (m->plus1) {
			plus1Write(m, a, v);
		}
	} else {
		tick(m);
		if (m->bank == 4 && a >= 0xB000 && a < 0xC000 && m->plus3Ram) {
			m->diskRam[a & 0xFFF] = v;
		}
	}
}

void electronPower(struct Electron* m) {
	size_t const from = offsetof(struct Electron, cpu), to = offsetof(struct Electron, keys);
	memset((uint8_t*) m + from, 0, to - from);
	memset(m->picture, 0, sizeof(m->picture));
	m->status = INT_POWER;
	m->toggle = 32;
	m->start = 0x3000;
	wd179xSelect(&m->fdc, WD179X_NO_DRIVE, 0);
	wd179xReset(&m->fdc, &m->drives);
	for (unsigned i = 0; i < 8; i++) {
		paletteWrite(m, i, 0xFF);
	}
	electronBreak(m);
}

void electronBreak(struct Electron* m) {
	soundSync(m);
	m->enabled = 0;
	m->control = 0;
	interrupts(m);
	elkCpuReset(m, &m->cpu);
}

void electronRunFrame(struct Electron* m) {
	m->samples = 0;
	m->frameDone = false;
	memset(m->picture, 0, sizeof(m->picture));
	while (!m->frameDone) {
		elkCpuStep(m, &m->cpu);
	}
	soundSync(m);
	if (m->plus3) {
		fdcRun(m);
	}
}

// A save state: everything from the processor to the tape's place

enum { STATE_FROM = offsetof(struct Electron, cpu), STATE_SIZE = offsetof(struct Electron, keys) - offsetof(struct Electron, cpu) };

size_t electronStateSize(void) {
	return STATE_SIZE;
}

void electronSave(const struct Electron* m, void* out) {
	memcpy(out, (const uint8_t*) m + STATE_FROM, STATE_SIZE);
}

// A state from a file or a netplay host may hold anything: what's used as an index, a count or a switch is brought
// into range (no change to one this core saved)
bool electronLoadState(struct Electron* m, const void* in, size_t size) {
	if (size < STATE_SIZE) {
		return false;
	}
	memcpy((uint8_t*) m + STATE_FROM, in, STATE_SIZE);
	elkCpuLoaded(&m->cpu);
	m->ulaBank &= 15;
	m->outerBank &= 15;
	chooseBank(m);
	for (int i = 0; i < 16; i++) {
		m->colours[i] &= 7;
	}
	m->tilesStale = true;
	m->start &= 0x7FC0;
	m->row &= 0x7FFF;
	m->rowLine %= 10;
	m->x %= LINE_CYCLES;
	m->drawn = m->drawn < SHOWN_CYCLES ? m->drawn : SHOWN_CYCLES;
	m->odd &= 1;
	m->y %= 313;
	m->high &= 1;
	uint32_t const step = ELK_CLOCK / ELK_SAMPLE_RATE;
	m->toggle = m->toggle < 1 ? 1 : m->toggle > 32 * 256 ? 32 * 256 : m->toggle;
	if (m->soundCount >= step || m->soundSum > (int32_t) step || m->soundSum < -(int32_t) step) {
		m->soundCount = 0;
		m->soundSum = 0;
	}
	if (m->soundAt > m->cycles || m->cycles - m->soundAt > ELK_CLOCK) {
		m->soundAt = m->cycles;
	}
	if (m->fdcAt > m->cycles || m->cycles - m->fdcAt > ELK_CLOCK) {
		m->fdcAt = m->cycles;
	}
	wd179xLoaded(&m->fdc, &m->drives);
	m->bit = m->bit < 10 ? m->bit : 0;
	acornTapeLoaded(&m->tapeAt, m->tape);
	return true;
}
