/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "apple2.h"

#include <string.h>

// The Apple II Plus, a cycle at a time: each cycle the video fetches a byte and draws it, the disk
// controller's sequencer takes two steps, and the CPU uses the bus.

struct Apple2;
static uint8_t a2Read(struct Apple2* a2, uint16_t address);
static void a2Write(struct Apple2* a2, uint16_t address, uint8_t value);

#define M6502_NAME(x) a2Cpu##x
#define M6502_BUS struct Apple2
#define M6502_RD(m, a) a2Read(m, a)
#define M6502_WR(m, a, v) a2Write(m, a, v)
#define M6502_CMOS 0
#include "m6502.inc"

// Where the video fetches from. Its counters run on through the blanking, 24 states before the first
// byte shown (and one state twice), and lines past 255 count from 250 again.
static uint16_t videoAddress(const struct A2Machine* m, bool graphics) {
	unsigned const h = m->column < 40 ? 24 + m->column : m->column == 40 ? 0 : m->column - 41;
	unsigned const v = m->line < 256 ? m->line : m->line - 6;
	unsigned const row = v >> 6 & 3;
	unsigned const sum = (13 + (h >> 3 & 7) + (row << 2 | row)) & 15;
	unsigned address = (h & 7) | sum << 3 | (v >> 3 & 7) << 7;
	if (graphics) {
		return (uint16_t) (address | (v & 7) << 10 | (m->page2 ? 0x4000 : 0x2000));
	}
	address |= m->page2 ? 0x800 : 0x400;
	// The II and II Plus fetch text from $1000 up while the line is blanked
	return (uint16_t) (m->column >= 40 ? address | 0x1000 : address);
}

static void drawByte(struct Apple2* a2, uint8_t value, bool text) {
	struct A2Machine* m = &a2->m;
	uint8_t* out = a2->dots + m->column * 14;
	if (text) {
		uint8_t bits = a2->roms.chars[(value & 0x3F) << 3 | (m->line & 7)] & 0x7F;
		// Codes under $40 are inverse, those under $80 flash, about twice a second
		if (value < 0x40 || (value < 0x80 && m->frames & 16)) {
			bits ^= 0x7F;
		}
		for (int i = 0; i < 7; i++) {
			out[2 * i] = out[2 * i + 1] = bits >> (6 - i) & 1;
		}
	} else if (m->hires) {
		// Bit 7 holds the byte's dots back by half of one, the last dot before staying on meanwhile
		if (value & 0x80) {
			out[0] = m->column ? out[-1] : 0;
			for (int i = 0; i < 7; i++) {
				out[2 * i + 1] = value >> i & 1;
				if (i < 6) {
					out[2 * i + 2] = value >> i & 1;
				}
			}
		} else {
			for (int i = 0; i < 7; i++) {
				out[2 * i] = out[2 * i + 1] = value >> i & 1;
			}
		}
	} else {
		unsigned const color = m->line & 4 ? value >> 4 : value & 15;
		for (unsigned i = 0; i < 14; i++) {
			out[i] = color >> ((m->column * 14 + i) & 3) & 1;
		}
	}
}

// The line's dots as a television shows them: four in a row are one turn of the colour signal, so
// which of them are lit is the colour. Without a burst it's all black and white.
static void finishLine(struct Apple2* a2) {
	uint8_t* out = a2->picture + a2->m.line * A2_WIDTH;
	const uint8_t* dots = a2->dots;
	if (!a2->lineColor) {
		for (int x = 0; x < A2_WIDTH; x++) {
			out[x] = dots[x] ? 15 : 0;
		}
		return;
	}
	unsigned window = (unsigned) (dots[0] | dots[1] << 1);
	for (int x = 0; x < A2_WIDTH; x++) {
		// window holds the dots x - 2 to x + 1 by where each is in the colour signal's turn
		unsigned const next = (unsigned) (x + 1) & 3;
		window = (window & ~(1u << next)) | (unsigned) (x + 1 < A2_WIDTH ? dots[x + 1] : 0) << next;
		out[x] = (uint8_t) window;
	}
}

static inline void videoCycle(struct Apple2* a2) {
	struct A2Machine* m = &a2->m;
	bool const text = m->text || (m->mixed && m->line >= 160 && (m->line < 192 || m->line >= 224));
	uint8_t const value = m->bus = m->ram[videoAddress(m, !text && m->hires)];
	if (m->line < A2_HEIGHT && m->column < 40) {
		if (!m->column) {
			a2->lineColor = !m->text;
		}
		drawByte(a2, value, text);
		if (m->column == 39) {
			finishLine(a2);
		}
	}
	if (++m->column == A2_LINE_CYCLES) {
		m->column = 0;
		if (++m->line == A2_HEIGHT) {
			a2->frameDone = true;
			m->frames++;
		} else if (m->line == A2_LINES) {
			m->line = 0;
		}
	}
}

static inline void soundCycle(struct Apple2* a2) {
	struct A2Machine* m = &a2->m;
	m->soundSum += m->speaker ? 1 : -1;
	if (++m->soundCycles == A2_SAMPLE_CYCLES) {
		// The speaker rests wherever it's left, so the level settles back to the middle
		int32_t const in = m->soundSum * (8192 / A2_SAMPLE_CYCLES) * 256;
		m->soundLevel += (in - m->soundLevel) / 512;
		if (a2->soundFrames < (int) (sizeof(a2->sound) / sizeof(*a2->sound) / 2)) {
			int32_t out = (in - m->soundLevel) / 256;
			a2->sound[2 * a2->soundFrames] = a2->sound[2 * a2->soundFrames + 1] = (int16_t) out;
			a2->soundFrames++;
		}
		m->soundSum = 0;
		m->soundCycles = 0;
	}
}

// The next bit under the head, 1 for a pulse. With four 0s in a row the drive turns its gain up until
// it hears noise, so what follows is random until a real pulse.
static unsigned diskBit(struct Apple2* a2) {
	struct A2Machine* m = &a2->m;
	struct A2Drive* drive = &m->drives[m->drive];
	const struct A2Disk* disk = &a2->disks[m->drive];
	unsigned bit = 0;
	uint8_t const index = disk->map[drive->quarter];
	if (index != 0xFF) {
		const struct A2Track* track = &disk->tracks[index];
		if (drive->at >= track->count) {
			drive->at = 0;
		}
		bit = track->bits[drive->at >> 3] >> (~drive->at & 7) & 1;
		drive->at++;
	}
	drive->recent = (uint8_t) (drive->recent << 1 | bit);
	if (drive->recent & 15) {
		return drive->recent >> 1 & 1;
	}
	m->random ^= m->random << 13;
	m->random ^= m->random >> 17;
	m->random ^= m->random << 5;
	return (m->random & 0xFF) < 77;
}

// The controller's sequencer: a 256-byte ROM addressed by its own state, whether a pulse has come,
// the shift register's top bit and the two mode switches, whose byte is the next state and what the
// shift register does. (The dump's address lines are in the chip's order, not the drawing's.)
static inline void diskCycle(struct Apple2* a2) {
	struct A2Machine* m = &a2->m;
	if (!m->motor) {
		return;
	}
	if (m->motorOff && !--m->motorOff) {
		m->motor = 0;
		return;
	}
	const struct A2Disk* disk = &a2->disks[m->drive];
	unsigned const bitTime = disk->memory ? disk->bitTime : 32;
	for (int step = 0; step < 2; step++) {
		unsigned pulse = 0;
		m->bitTime += 4;
		if (m->bitTime >= bitTime) {
			m->bitTime -= bitTime;
			pulse = disk->memory ? diskBit(a2) : 0;
		}
		uint8_t const code = a2->roms.logic[m->sequence | (pulse ? 0 : 0x10) | m->q7 << 3 | m->q6 << 2 | m->shift >> 7 << 1];
		m->sequence = (uint8_t) ((code & 0xC0) | (code >> 5 & 1) | (code & 0x10) << 1);
		switch (code & 15) {
		case 0x8: case 0xC:
			break;
		case 0x9:
			m->shift = (uint8_t) (m->shift << 1);
			break;
		case 0xD:
			m->shift = (uint8_t) (m->shift << 1 | 1);
			break;
		case 0xA: case 0xE:
			// Every disk reads as write-protected until writing is in
			m->shift = m->shift >> 1 | 0x80;
			break;
		case 0xB: case 0xF:
			m->shift = m->latch;
			break;
		default:
			m->shift = 0;
			break;
		}
	}
}

// The magnets that are on pull the head to the nearest place between them. One straight across the
// head's own pulls neither way.
static void moveHead(struct Apple2* a2) {
	struct A2Machine* m = &a2->m;
	struct A2Drive* drive = &m->drives[m->drive];
	unsigned on = m->phases;
	if ((on & 5) == 5) {
		on &= ~5u;
	}
	if ((on & 10) == 10) {
		on &= ~10u;
	}
	if (!on || !m->motor) {
		return;
	}
	static const uint8_t places[16] = { [1] = 0, [2] = 2, [4] = 4, [8] = 6, [3] = 1, [6] = 3, [12] = 5, [9] = 7 };
	int const pull = ((places[on] - drive->quarter + 4) & 7) - 4;
	if (pull == -4) {
		return;
	}
	int quarter = drive->quarter + pull;
	quarter = quarter < 0 ? 0 : quarter >= A2_QUARTER_TRACKS ? A2_QUARTER_TRACKS - 1 : quarter;
	const struct A2Disk* disk = &a2->disks[m->drive];
	uint8_t const from = disk->map[drive->quarter], to = disk->map[quarter];
	uint32_t const old = from != 0xFF ? disk->tracks[from].count : 51200, now = to != 0xFF ? disk->tracks[to].count : 51200;
	// The disk goes on turning, so the head comes to the same part of the new track
	drive->at = (uint32_t) ((uint64_t) drive->at * now / old % now);
	drive->quarter = (uint8_t) quarter;
}

static void diskSwitch(struct Apple2* a2, unsigned which) {
	struct A2Machine* m = &a2->m;
	switch (which) {
	case 0x8:
		if (m->motor && !m->motorOff) {
			m->motorOff = (uint32_t) A2_CPU_CLOCK;
		}
		break;
	case 0x9:
		m->motor = 1;
		m->motorOff = 0;
		break;
	case 0xA: case 0xB:
		m->drive = which & 1;
		break;
	case 0xC: case 0xD:
		m->q6 = which & 1;
		break;
	case 0xE: case 0xF:
		m->q7 = which & 1;
		break;
	default:
		m->phases = (uint8_t) ((m->phases & ~(1u << (which >> 1))) | (which & 1) << (which >> 1));
		moveHead(a2);
		break;
	}
}

static inline void a2Cycle(struct Apple2* a2) {
	struct A2Machine* m = &a2->m;
	videoCycle(a2);
	soundCycle(a2);
	diskCycle(a2);
	for (int i = 0; i < 4; i++) {
		m->paddleTime[i] -= m->paddleTime[i] != 0;
	}
}

// $C080 to $C08F: which bank the language card has at $D000, and whether it's read or written. It
// takes two reads of an odd address in a row to let it be written.
static void cardSwitch(struct A2Machine* m, unsigned which, bool write) {
	m->cardBank1 = which >> 3 & 1;
	m->cardRead = (which & 3) == 0 || (which & 3) == 3;
	if (!(which & 1)) {
		m->cardWrite = 0;
	} else if (!write && m->cardPrewrite) {
		m->cardWrite = 1;
	}
	m->cardPrewrite = !write && which & 1;
}

static uint8_t io(struct Apple2* a2, uint16_t address, bool write, uint8_t value) {
	struct A2Machine* m = &a2->m;
	unsigned const low = address & 0xFF;
	switch (low >> 4) {
	case 0x0:
		return m->key;
	case 0x1:
		m->key &= 0x7F;
		break;
	case 0x3:
		m->speaker ^= 1;
		break;
	case 0x5:
		switch (low & 15) {
		case 0: case 1:
			m->text = low & 1;
			break;
		case 2: case 3:
			m->mixed = low & 1;
			break;
		case 4: case 5:
			m->page2 = low & 1;
			break;
		case 6: case 7:
			m->hires = low & 1;
			break;
		}
		break;
	case 0x6: {
		unsigned const n = low & 7;
		bool const high = !n ? false : n < 4 ? m->button[n - 1] : m->paddleTime[n - 4] != 0;
		return (uint8_t) (high << 7 | (m->bus & 0x7F));
	}
	case 0x7:
		// A timer still running isn't started again
		for (int i = 0; i < 4; i++) {
			if (!m->paddleTime[i]) {
				m->paddleTime[i] = m->paddleValue[i];
			}
		}
		break;
	case 0x8:
		cardSwitch(m, low & 15, write);
		break;
	case 0xE:
		diskSwitch(a2, low & 15);
		if (write) {
			m->latch = value;
		} else if (!(low & 1)) {
			return m->shift;
		}
		break;
	}
	return m->bus;
}

// Where the language card's RAM keeps an address from $D000 up
static inline uint16_t cardAddress(const struct A2Machine* m, uint16_t address) {
	return address < 0xE000 && m->cardBank1 ? address - 0x1000 : address;
}

static uint8_t a2Read(struct Apple2* a2, uint16_t address) {
	struct A2Machine* m = &a2->m;
	a2Cycle(a2);
	if (address < 0xC000) {
		return m->ram[address];
	}
	if (address >= 0xD000) {
		return m->cardRead ? m->ram[cardAddress(m, address)] : a2->roms.system[address - 0xD000];
	}
	if (address < 0xC100) {
		return io(a2, address, false, 0);
	}
	return address >> 8 == 0xC6 ? a2->roms.boot[address & 0xFF] : m->bus;
}

static void a2Write(struct Apple2* a2, uint16_t address, uint8_t value) {
	struct A2Machine* m = &a2->m;
	a2Cycle(a2);
	if (address < 0xC000) {
		m->ram[address] = value;
	} else if (address >= 0xD000) {
		if (m->cardWrite) {
			m->ram[cardAddress(m, address)] = value;
		}
	} else if (address < 0xC100) {
		io(a2, address, true, value);
	}
}

void a2ResetKey(struct Apple2* a2) {
	struct A2Machine* m = &a2->m;
	m->phases = m->drive = m->q6 = m->q7 = 0;
	if (m->motor && !m->motorOff) {
		m->motorOff = (uint32_t) A2_CPU_CLOCK;
	}
	a2CpuReset(a2, &m->cpu);
}

void a2Power(struct Apple2* a2) {
	struct A2Machine* m = &a2->m;
	memset(m, 0, sizeof(*m));
	// The RAM chips come up in stripes, which the start-up code relies on not being a warm start
	for (unsigned i = 0; i < sizeof(m->ram); i++) {
		m->ram[i] = i & 2 ? 0x00 : 0xFF;
	}
	m->text = 1;
	m->random = 0x2A6D365B;
	m->cardBank1 = 0;
	m->cardWrite = 1;
	m->cpu.p = FLAG_U | FLAG_I;
	a2CpuReset(a2, &m->cpu);
}

bool a2Key(struct Apple2* a2, uint8_t ascii) {
	if (a2->m.key & 0x80) {
		return false;
	}
	a2->m.key = ascii | 0x80;
	return true;
}

void a2RunFrame(struct Apple2* a2, const struct A2Input* input) {
	struct A2Machine* m = &a2->m;
	for (int i = 0; i < 4; i++) {
		// The ROM's counting loop takes 11 cycles a step
		m->paddleValue[i] = input->paddle[i] * 11u + 8;
	}
	for (int i = 0; i < 3; i++) {
		m->button[i] = input->button[i];
	}
	a2->soundFrames = 0;
	a2->frameDone = false;
	while (!a2->frameDone) {
		a2CpuStep(a2, &m->cpu);
	}
}

uint32_t a2Color(unsigned index) {
	static const uint32_t colors[16] = {
		0x000000, 0xE31E60, 0x604EBD, 0xFF44FD, 0x00A360, 0x9C9C9C, 0x14CFFD, 0xD0C3FF,
		0x607203, 0xFF6A3C, 0x9C9C9C, 0xFFA0D0, 0x14F53C, 0xD0DD8D, 0x72FFD0, 0xFFFFFF,
	};
	return colors[index & 15];
}
