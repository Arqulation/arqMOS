/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "apple2.h"

#include <string.h>

// The Apple II Plus and IIe, a cycle at a time: each cycle the video fetches a byte and draws it, the disk
// controller's sequencer takes two steps, and the CPU uses the bus.

struct Apple2;
static uint8_t a2Read(struct Apple2* a2, uint16_t address);
static inline uint8_t a2Fetch(struct Apple2* a2, uint16_t address);
static void a2Write(struct Apple2* a2, uint16_t address, uint8_t value);

#define M6502_NAME(x) a2Cpu##x
#define M6502_BUS struct Apple2
#define M6502_RD(m, a) a2Read(m, a)
#define M6502_OPCODE(m, a) a2Fetch(m, a)
#define M6502_WR(m, a, v) a2Write(m, a, v)
#define M6502_CMOS 0
#include "m6502.inc"
#undef M6502_NAME
#undef M6502_CMOS
#define M6502_NAME(x) a2Cmos##x
#define M6502_CMOS 1
#include "m6502.inc"

// The Mockingboard's halves. Port A is the PSG's data lines; port B's lowest bits are its BC1, BDIR and reset.
static uint8_t voicesIn(const struct A2Voices* v);
static void voicesOut(struct A2Voices* v, uint8_t lines);
#define M6522_NAME(x) a2Via##x
#define M6522_BUS struct A2Voices
#define M6522_PORT_A_IN(m) voicesIn(m)
#define M6522_PORT_B_OUT(m, v, at) voicesOut(m, v)
#include "m6522.inc"
#define AY8910_NAME(x) a2Psg##x
#include "ay8910.inc"

enum { PSG_READ = 1, PSG_WRITE = 2, PSG_ADDRESS = 3, PSG_ON = 4 };

static uint8_t voicesIn(const struct A2Voices* v) {
	struct Ay8910 psg = v->psg;
	return v->bus == (PSG_ON | PSG_READ) && !v->away ? a2PsgLoad(&psg, psg.address) : 0xFF;
}

static void voicesOut(struct A2Voices* v, uint8_t lines) {
	lines &= 7;
	if (lines == v->bus) {
		return;
	}
	v->bus = lines;
	uint8_t const data = a2ViaOutA(&v->via);
	if (!(lines & PSG_ON)) {
		a2PsgPower(&v->psg);
	} else if (lines == (PSG_ON | PSG_ADDRESS)) {
		v->psg.address = data & 15;
		v->away = data > 15;
	} else if (lines == (PSG_ON | PSG_WRITE) && !v->away) {
		a2PsgStore(&v->psg, v->psg.address, data);
	}
}

static inline bool voicesHeard(const struct A2Voices* v) {
	return (v->psg.regs[8] | v->psg.regs[9] | v->psg.regs[10]) != 0;
}

enum { IRQ_VOICES = 1, IRQ_MOUSE = 4 };

// After an access or a run: whether either half interrupts, and when one next might
static void voicesTimes(struct A2Machine* m) {
	unsigned next = 4096;
	m->cpu.irq &= (uint8_t) ~(IRQ_VOICES | IRQ_VOICES << 1);
	for (int i = 0; i < 2; i++) {
		unsigned const event = (unsigned) a2ViaNextEvent(&m->voices[i].via);
		next = event < next ? event : next;
		m->cpu.irq |= (uint8_t) (a2ViaIrq(&m->voices[i].via) ? IRQ_VOICES << i : 0);
	}
	m->voicesNext = next;
}

// The cycles gone by, run
static void voicesRun(struct A2Machine* m) {
	// The PSG's 16 levels, 3 dB apart
	static const int16_t levels[16] = { 0, 32, 45, 64, 91, 128, 181, 256, 362, 512, 724, 1024, 1448, 2048, 2896, 4096 };
	uint32_t const ran = m->voicesRan, steps = (m->voicesClock + ran) >> 3;
	m->voicesRan = 0;
	m->voicesClock = (m->voicesClock + ran) & 7;
	m->voicesSteps += steps;
	for (int i = 0; i < 2; i++) {
		struct A2Voices* const v = &m->voices[i];
		a2ViaRun(v, &v->via, (int) ran);
		for (uint32_t left = steps; left;) {
			uint8_t level[3];
			unsigned took = a2PsgSkip(&v->psg, left, 7);
			if (took) {
				a2PsgLevels(&v->psg, level);
			} else {
				took = 1;
				a2PsgStep(&v->psg, level);
			}
			v->sum += (int32_t) took * (levels[level[0]] + levels[level[1]] + levels[level[2]]);
			left -= took;
		}
	}
	voicesTimes(m);
}

static uint8_t voicesAccess(struct A2Machine* m, uint16_t address, bool write, uint8_t value) {
	struct A2Voices* const v = &m->voices[address >> 7 & 1];
	voicesRun(m);
	if (write) {
		a2ViaWrite(v, &v->via, address & 15, value);
	} else {
		value = a2ViaRead(v, &v->via, address & 15);
	}
	voicesTimes(m);
	return value;
}

// Puts the memory switches into effect
static void mapMemory(struct Apple2* a2) {
	struct A2Machine* m = &a2->m;
	for (unsigned page = 0; page < 0xC0; page++) {
		unsigned read = page < 2 ? m->auxZero : m->auxRead, write = page < 2 ? m->auxZero : m->auxWrite;
		// With 80STORE on, PAGE2 picks the bank of what's shown instead
		if (m->store80 && ((page >= 0x04 && page < 0x08) || (m->hires && page >= 0x20 && page < 0x40))) {
			read = write = m->page2;
		}
		a2->readPage[page] = m->ram[read] + page * 256;
		a2->writePage[page] = m->ram[write] + page * 256;
	}
	for (unsigned page = 0xD0; page < 0x100; page++) {
		uint8_t* ram = m->ram[m->auxZero] + (page < 0xE0 && m->cardBank1 ? page - 0x10 : page) * 256;
		a2->readPage[page] = m->cardRead ? ram : a2->roms.system + (page - 0xC0) * 256;
		a2->writePage[page] = m->cardWrite ? ram : NULL;
	}
}

// Where the video fetches from. Its counters run on through the blanking, 24 states before the first
// byte shown (and one state twice), and lines past 255 count from 250 again.
static uint16_t videoAddress(const struct A2Machine* m, unsigned column, bool graphics, bool iie) {
	unsigned const h = column < 40 ? 24 + column : column == 40 ? 0 : column - 41;
	unsigned const v = m->line < 256 ? m->line : m->line - 6;
	unsigned const row = v >> 6 & 3;
	unsigned const sum = (13 + (h >> 3 & 7) + (row << 2 | row)) & 15;
	unsigned address = (h & 7) | sum << 3 | (v >> 3 & 7) << 7;
	bool const page2 = m->page2 && !m->store80;
	if (graphics) {
		return (uint16_t) (address | (v & 7) << 10 | (page2 ? 0x4000 : 0x2000));
	}
	address |= page2 ? 0x800 : 0x400;
	// The II and II Plus fetch text from $1000 up while the line is blanked
	return (uint16_t) (column >= 40 && !iie ? address | 0x1000 : address);
}

// The IIe's character ROM has the shapes as they're shown, a dot lit for each 0 from bit 0 up
static unsigned iieShape(const struct Apple2* a2, uint8_t value) {
	unsigned code = value;
	if (!a2->m.altChars && value >= 0x40 && value < 0x80) {
		// Flashing: the inverse and the ordinary shape by turns
		code = (value & 0x3F) | (a2->m.frames & 16 ? 0x80 : 0);
	}
	return ~a2->roms.chars[code << 3 | (a2->m.line & 7)] & 0x7F;
}

// The dots that seven bits make, lowest first: twice each, and once each; and each low resolution colour's, from where the
// colour signal is at an even byte and at an odd one
static uint8_t dotsTwice[128][16], dotsOnce[128][8], dotsBlock[2][16][16];

static void makeDots(void) {
	for (unsigned v = 0; v < 128; v++) {
		for (unsigned i = 0; i < 7; i++) {
			dotsTwice[v][2 * i] = dotsTwice[v][2 * i + 1] = dotsOnce[v][i] = v >> i & 1;
		}
	}
	for (unsigned v = 0; v < 32; v++) {
		for (unsigned i = 0; i < 14; i++) {
			dotsBlock[v >> 4][v & 15][i] = v >> ((i + 2 * (v >> 4)) & 3) & 1;
		}
	}
}

// A cycle's fourteen dots when each memory bank gives seven: 80 columns and double resolution
static void drawDouble(struct Apple2* a2, unsigned column, uint8_t aux, uint8_t value, bool text) {
	const struct A2Machine* m = &a2->m;
	uint8_t* const out = a2->dots + column * 14;
	unsigned bits;
	if (text) {
		bits = iieShape(a2, aux) | iieShape(a2, value) << 7;
	} else if (m->hires) {
		bits = (aux & 0x7F) | (value & 0x7Fu) << 7;
	} else {
		// Double low resolution: the auxiliary byte's colours are a dot round from the main one's
		unsigned const a = m->line & 4 ? aux >> 4 : aux & 15, b = m->line & 4 ? value >> 4 : value & 15;
		bits = 0;
		for (unsigned i = 0; i < 7; i++) {
			bits |= (a >> ((column * 14 + i) & 3) & 1) << i | (b >> ((column * 14 + i) & 3) & 1) << (i + 7);
		}
	}
	memcpy(out, dotsOnce[bits & 0x7F], 8);
	memcpy(out + 7, dotsOnce[bits >> 7], 8);
}

// (Each byte's dots are written with two more, which the next byte's then replace)
static inline __attribute__((always_inline)) void drawByte(struct Apple2* a2, unsigned column, uint8_t value, bool text) {
	const struct A2Machine* m = &a2->m;
	uint8_t* const out = a2->dots + column * 14;
	if (text && a2->model == A2_IIE) {
		memcpy(out, dotsTwice[iieShape(a2, value)], 16);
	} else if (text) {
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
			out[0] = column ? out[-1] : 0;
			memcpy(out + 1, dotsTwice[value & 0x7F], 16);
		} else {
			memcpy(out, dotsTwice[value], 16);
		}
	} else {
		memcpy(out, dotsBlock[column & 1][m->line & 4 ? value >> 4 : value & 15], 16);
	}
}

// The line's dots as a television shows them: four in a row are one turn of the colour signal, so
// which of them are lit is the colour. Without a burst it's all black and white.
static void finishLine(struct Apple2* a2) {
	uint8_t* out = a2->picture + a2->m.line * A2_WIDTH;
	const uint8_t* dots = a2->dots;
	if (!a2->lineColor || a2->monochrome) {
		for (int x = 0; x < A2_WIDTH; x++) {
			out[x] = dots[x] ? 15 : 0;
		}
		return;
	}
	// Doubled dots leave seven earlier than the rest, which is another place in the colour signal's turn
	unsigned const phase = a2->lineDouble ? 1 : 0;
	// Each dot by where it is in the colour signal's turn; a place's colour is the dots from two before it to one after
	uint8_t turned[2 + A2_WIDTH + 1];
	turned[0] = turned[1] = turned[2 + A2_WIDTH] = 0;
	for (unsigned x = 0; x < A2_WIDTH; x++) {
		turned[2 + x] = (uint8_t) (dots[x] << ((x + phase) & 3));
	}
	for (unsigned x = 0; x < A2_WIDTH; x++) {
		out[x] = turned[x] | turned[x + 1] | turned[x + 2] | turned[x + 3];
	}
}

// The mouse card looks at the mouse as the beam reaches the bottom, and interrupts then for what its mode asks
enum { MOUSE_ON = 1, MOUSE_MOVE = 2, MOUSE_BUTTON = 4, MOUSE_FRAME = 8 };

static void mouseFrame(struct Apple2* a2) {
	struct A2Machine* m = &a2->m;
	if (!a2->mouseCard) {
		return;
	}
	unsigned happened = MOUSE_FRAME;
	if (m->mouseMode & MOUSE_ON) {
		for (int i = 0; i < 2; i++) {
			int32_t const was = m->mouse[i];
			int32_t const to = was + m->mouseMoves[i];
			m->mouse[i] = to > m->mouseHigh[i] ? m->mouseHigh[i] : to < m->mouseLow[i] ? m->mouseLow[i] : to;
			if (m->mouse[i] != was) {
				m->mouseMoved = 1;
				happened |= MOUSE_MOVE;
			}
		}
		if ((m->mouseDown & 1) != m->mouseDown >> 1) {
			happened |= MOUSE_BUTTON;
		}
	}
	m->mouseDown = (uint8_t) ((m->mouseDown & 1) * 3);
	m->mouseCalls |= (uint8_t) (happened & m->mouseMode);
	if (m->mouseCalls) {
		m->cpu.irq |= IRQ_MOUSE;
	}
}

static bool videoText(const struct A2Machine* m) {
	return m->text || (m->mixed && m->line >= 160 && (m->line < 192 || m->line >= 224));
}

static void videoRun(struct Apple2* a2, unsigned cycles) {
	struct A2Machine* m = &a2->m;
	bool const iie = a2->model == A2_IIE;
	while (cycles) {
		bool const text = videoText(m), graphics = !text && m->hires, both = m->columns80 && (text || m->dhires);
		unsigned const from = m->column, left = A2_LINE_CYCLES - from, to = from + (cycles < left ? cycles : left);
		cycles -= to - from;
		if (m->line < A2_HEIGHT && from < 40) {
			if (!from) {
				a2->lineColor = !m->text;
				a2->lineDouble = both;
			}
			for (unsigned column = from; column < to && column < 40; column++) {
				uint16_t const address = videoAddress(m, column, graphics, iie);
				if (both) {
					drawDouble(a2, column, m->ram[1][address], m->ram[0][address], text);
				} else {
					drawByte(a2, column, m->ram[0][address], text);
				}
			}
			if (to >= 40) {
				finishLine(a2);
			}
		}
		m->bus = m->ram[0][videoAddress(m, to - 1, graphics, iie)];
		m->column = to;
		if (to == A2_LINE_CYCLES) {
			m->column = 0;
			if (++m->line == A2_HEIGHT) {
				a2->frameDone = true;
				m->frames++;
				mouseFrame(a2);
			} else if (m->line == A2_LINES) {
				m->line = 0;
			}
		}
	}
}

static unsigned fewer(unsigned a, unsigned b) {
	return a < b ? a : b;
}

static void soundRun(struct Apple2* a2, unsigned cycles) {
	struct A2Machine* m = &a2->m;
	while (cycles) {
		unsigned n = fewer(cycles, A2_SAMPLE_CYCLES - (unsigned) m->soundCycles);
		if (a2->voicesCard) {
			n = fewer(n, m->voicesNext > m->voicesRan ? m->voicesNext - m->voicesRan : 1);
			m->voicesRan += n;
			if (m->voicesRan >= m->voicesNext) {
				voicesRun(m);
			}
		}
		cycles -= n;
		m->soundSum += m->speaker ? (int) n : -(int) n;
		m->soundCycles += (int) n;
		if (m->soundCycles != A2_SAMPLE_CYCLES) {
			continue;
		}
		int32_t const speaker = m->soundSum * (8192 / A2_SAMPLE_CYCLES) * 256;
		int32_t in[2] = { speaker, speaker };
		if (a2->voicesCard && (voicesHeard(&m->voices[0]) || voicesHeard(&m->voices[1]) || m->voices[0].sum || m->voices[1].sum)) {
			voicesRun(m);
			int32_t side[2] = { 0, 0 };
			for (int i = 0; i < 2 && m->voicesSteps; i++) {
				side[i] = (int32_t) ((int64_t) m->voices[i].sum * 256 / m->voicesSteps);
			}
			if (a2->mono) {
				side[0] = side[1] = (side[0] + side[1]) / 256 * 181;
			}
			in[0] += side[0];
			in[1] += side[1];
			m->voices[0].sum = m->voices[1].sum = 0;
		}
		m->voicesSteps = 0;
		// The speaker rests wherever it's left, and the PSGs' levels are all above 0, so the level settles back to the
		// middle
		bool const room = a2->soundFrames < (int) (sizeof(a2->sound) / sizeof(*a2->sound) / 2);
		for (int i = 0; i < 2; i++) {
			m->soundLevel[i] += (in[i] - m->soundLevel[i]) / 512;
			int32_t const out = (in[i] - m->soundLevel[i]) / 256;
			if (room) {
				a2->sound[2 * a2->soundFrames + i] = (int16_t) (out > 32767 ? 32767 : out < -32768 ? -32768 : out);
			}
		}
		a2->soundFrames += room;
		m->soundSum = 0;
		m->soundCycles = 0;
	}
}

// The next bit under the head, 1 for a pulse. With four 0s in a row the drive turns its gain up until
// it hears noise, so what follows is random until a real pulse.
static unsigned diskBit(struct Apple2* a2) {
	struct A2Machine* m = &a2->m;
	struct A2Drive* drive = &m->drives[m->drive];
	const struct A2Disk* disk = a2->disks[m->drive];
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

// A bit written as it passes the head: 1 where the write line turned over
static void diskWriteBit(struct Apple2* a2) {
	struct A2Machine* m = &a2->m;
	struct A2Drive* drive = &m->drives[m->drive];
	struct A2Track* track = a2->disks[m->drive] ? a2DiskWritten(a2->disks[m->drive], drive->quarter) : NULL;
	if (track) {
		if (drive->at >= track->count) {
			drive->at = 0;
		}
		uint8_t const mask = (uint8_t) (0x80 >> (drive->at & 7));
		uint8_t* byte = &track->bits[drive->at >> 3];
		*byte = (uint8_t) (m->flux ? *byte | mask : *byte & ~mask);
	}
	drive->at++;
	m->flux = 0;
}

// The controller's sequencer: a 256-byte ROM addressed by its own state, whether a pulse has come,
// the shift register's top bit and the two mode switches, whose byte is the next state and what the
// shift register does. (The dump's address lines are in the chip's order, not the drawing's.)
static void diskRun(struct Apple2* a2, unsigned cycles) {
	struct A2Machine* m = &a2->m;
	if (!m->motor) {
		return;
	}
	if (m->motorOff) {
		// It stops before that cycle's steps
		bool const stops = m->motorOff <= cycles;
		cycles = stops ? m->motorOff - 1 : cycles;
		m->motorOff -= stops ? m->motorOff : cycles;
		m->motor = !stops;
	}
	const struct A2Disk* disk = a2->disks[m->drive];
	unsigned const bitTime = disk ? disk->bitTime : 32;
	unsigned const switches = m->q7 << 3 | m->q6 << 2;
	unsigned at = m->bitTime, sequence = m->sequence, shift = m->shift;
	for (unsigned step = 0; step < 2 * cycles; step++) {
		unsigned pulse = 0;
		at += 4;
		if (at >= bitTime) {
			at -= bitTime;
			if (m->q7) {
				diskWriteBit(a2);
			} else {
				pulse = disk ? diskBit(a2) : 0;
			}
		}
		unsigned const line = sequence >> 7;
		unsigned const code = a2->roms.logic[sequence | (pulse ? 0 : 0x10) | switches | shift >> 7 << 1];
		sequence = (code & 0xC0) | (code >> 5 & 1) | (code & 0x10) << 1;
		m->flux |= line ^ sequence >> 7;
		switch (code & 15) {
		case 0x8: case 0xC:
			break;
		case 0x9:
			shift = shift << 1 & 0xFF;
			break;
		case 0xD:
			shift = (shift << 1 | 1) & 0xFF;
			break;
		case 0xA: case 0xE:
			shift = shift >> 1 | (disk && disk->writeProtected ? 0x80 : 0);
			break;
		case 0xB: case 0xF:
			shift = m->latch;
			break;
		default:
			shift = 0;
			break;
		}
	}
	m->bitTime = at;
	m->sequence = (uint8_t) sequence;
	m->shift = (uint8_t) shift;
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
	const struct A2Disk* disk = a2->disks[m->drive];
	uint8_t const from = disk ? disk->map[drive->quarter] : 0xFF, to = disk ? disk->map[quarter] : 0xFF;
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
		m->flux = 0;
		break;
	default:
		m->phases = (uint8_t) ((m->phases & ~(1u << (which >> 1))) | (which & 1) << (which >> 1));
		moveHead(a2);
		break;
	}
}

static void catchUp(struct Apple2* a2) {
	struct A2Machine* m = &a2->m;
	unsigned const cycles = a2->behind;
	a2->behind = 0;
	videoRun(a2, cycles);
	soundRun(a2, cycles);
	diskRun(a2, cycles);
	for (int i = 0; i < 4; i++) {
		m->paddleTime[i] -= fewer(m->paddleTime[i], cycles);
	}
}

// What may happen by itself: the line's end, with the frame's and the mouse's interrupt, and the Mockingboard's interrupts
static void plan(struct Apple2* a2) {
	const struct A2Machine* m = &a2->m;
	a2->event = A2_LINE_CYCLES - m->column;
	if (a2->voicesCard) {
		a2->event = fewer(a2->event, m->voicesNext > m->voicesRan ? m->voicesNext - m->voicesRan : 1);
	}
	a2->shown = m->line < A2_HEIGHT ? videoAddress(m, 0, !videoText(m) && m->hires, a2->model == A2_IIE) >> 7 : ~0u;
}

static __attribute__((noinline)) void event(struct Apple2* a2) {
	catchUp(a2);
	plan(a2);
}

static inline void a2Cycle(struct Apple2* a2) {
	if (++a2->behind >= a2->event) {
		event(a2);
	}
}

// The IIe's switches from $C000 to $C00F, which writes set
static void iieSwitch(struct A2Machine* m, unsigned which) {
	uint8_t* const switches[8] = {
		&m->store80, &m->auxRead, &m->auxWrite, &m->internal, &m->auxZero, &m->slot3, &m->columns80, &m->altChars,
	};
	*switches[which >> 1 & 7] = which & 1;
}

// And their states, $C011 to $C01F
static bool iieStatus(const struct A2Machine* m, unsigned which) {
	switch (which) {
	case 0x1: return !m->cardBank1;
	case 0x2: return m->cardRead;
	case 0x3: return m->auxRead;
	case 0x4: return m->auxWrite;
	case 0x5: return m->internal;
	case 0x6: return m->auxZero;
	case 0x7: return m->slot3;
	case 0x8: return m->store80;
	case 0x9: return m->line < A2_HEIGHT;
	case 0xA: return m->text;
	case 0xB: return m->mixed;
	case 0xC: return m->page2;
	case 0xD: return m->hires;
	case 0xE: return m->altChars;
	default: return m->columns80;
	}
}

// The 3.5-inch drive's card. Its ROM is made here: the four bytes that say what it is; the two entries ProDOS and
// SmartPort programs call, where Apple's card had them, as some games go straight there; and a start-up that reads
// block 0 and jumps to it. The entries hand the call to prodosCall or smartPortCall by a write to the card and come
// back with its answer. They start as they do because some games take the third byte, 1, for the drive's number.
static uint8_t blockRom(unsigned at) {
	static const uint8_t rom[] = {
		0xA2, 0x20, 0xA2, 0x00, 0xA2, 0x03, 0xA2, 0x00,              // $C500 LDX #$20, #$00, #$03, #$00
		0x80, 0x1D,                                                  // $C508 BRA $C527
		0x38, 0xB0, 0x01,                                            // $C50A ProDOS: SEC, BCS $C50E
		0x18,                                                        // $C50D SmartPort: CLC
		0xB0, 0x05, 0x8D, 0xD1, 0xC0, 0x80, 0x03,                    // $C50E BCS $C515, STA $C0D1, BRA $C518
		0x8D, 0xD0, 0xC0,                                            // $C515 STA $C0D0
		0xAE, 0xD2, 0xC0, 0xAC, 0xD3, 0xC0, 0xAD, 0xD1, 0xC0,        // $C518 LDX $C0D2, LDY $C0D3, LDA $C0D1
		0xC9, 0x01, 0xAD, 0xD1, 0xC0, 0x60,                          // CMP #$01, LDA $C0D1, RTS: carry and not zero for an error
		0xA9, 0x01, 0x85, 0x42, 0xA9, 0x50, 0x85, 0x43,              // $C527 read, slot 5 drive 1,
		0xA9, 0x00, 0x85, 0x44, 0x85, 0x46, 0x85, 0x47, 0xA9, 0x08, 0x85, 0x45,  // block 0 to $0800
		0x20, 0x0A, 0xC5, 0xB0, 0x05, 0xA2, 0x50, 0x4C, 0x01, 0x08,  // JSR $C50A, BCS, LDX #$50, JMP $0801
		0x4C, 0x00, 0xE0,                                            // JMP $E000: BASIC
	};
	return at < sizeof(rom) ? rom[at] : at == 0xFE ? 0xBF : at == 0xFF ? 0x0A : 0;
}

// Memory as the CPU has it now
static uint8_t peek(const struct Apple2* a2, uint16_t address) {
	const uint8_t* const page = a2->readPage[address >> 8];
	return page ? page[address & 0xFF] : 0;
}

static void poke(struct Apple2* a2, uint16_t address, uint8_t value) {
	uint8_t* const page = a2->writePage[address >> 8];
	if (page) {
		page[address & 0xFF] = value;
	}
}

static uint16_t peek16(const struct Apple2* a2, uint16_t address) {
	return (uint16_t) (peek(a2, address) | peek(a2, (uint16_t) (address + 1)) << 8);
}

enum { BLOCK_BAD_CALL = 0x01, BLOCK_BAD_CONTROL = 0x21, BLOCK_IO_ERROR = 0x27, BLOCK_NO_DEVICE = 0x28, BLOCK_PROTECTED = 0x2B, BLOCK_BAD_BLOCK = 0x2D, BLOCK_OFFLINE = 0x2F };

// The card has two drives, as most people had two of one kind or another: some programs go wrong with ProDOS's list of
// drives only one long. The disk in one of them, NULL for none
static struct A2Disk* blockDisk(const struct Apple2* a2, unsigned drive) {
	struct A2Disk* const disk = a2->disks[drive];
	return disk && disk->blocks ? disk : NULL;
}

static uint8_t blockMove(struct Apple2* a2, unsigned drive, bool write, uint16_t buffer, uint32_t block) {
	struct A2Disk* const disk = blockDisk(a2, drive);
	uint8_t bytes[A2_BLOCK_SIZE];
	if (!disk) {
		return BLOCK_OFFLINE;
	}
	if (block >= disk->blockCount) {
		return BLOCK_BAD_BLOCK;
	}
	if (!write) {
		if (!a2DiskReadBlock(disk, block, a2->m.driveMarks, bytes)) {
			return BLOCK_IO_ERROR;
		}
		for (unsigned i = 0; i < A2_BLOCK_SIZE; i++) {
			poke(a2, (uint16_t) (buffer + i), bytes[i]);
		}
		return 0;
	}
	if (disk->writeProtected) {
		return BLOCK_PROTECTED;
	}
	for (unsigned i = 0; i < A2_BLOCK_SIZE; i++) {
		bytes[i] = peek(a2, (uint16_t) (buffer + i));
	}
	a2->m.blockBusy = 60;
	return a2DiskWriteBlock(disk, block, bytes) ? 0 : BLOCK_IO_ERROR;
}

static uint8_t formatBlocks(const struct Apple2* a2, unsigned drive) {
	const struct A2Disk* const disk = blockDisk(a2, drive);
	return !disk ? BLOCK_OFFLINE : disk->writeProtected ? BLOCK_PROTECTED : 0;
}

// ProDOS's call, with its command, unit, buffer and block at $42
static uint8_t prodosCall(struct Apple2* a2) {
	struct A2Machine* m = &a2->m;
	unsigned const drive = peek(a2, 0x43) >> 7;
	const struct A2Disk* const disk = blockDisk(a2, drive);
	uint8_t const command = peek(a2, 0x42);
	switch (command) {
	case 0:
		if (!disk) {
			return BLOCK_OFFLINE;
		}
		m->blockX = (uint8_t) disk->blockCount;
		m->blockY = (uint8_t) (disk->blockCount >> 8);
		return disk->writeProtected ? BLOCK_PROTECTED : 0;
	case 1: case 2:
		return blockMove(a2, drive, command == 2, peek16(a2, 0x44), peek16(a2, 0x46));
	case 3:
		return formatBlocks(a2, drive);
	}
	return BLOCK_BAD_CALL;
}

static uint8_t usualMarks(struct A2Machine* m) {
	memcpy(m->driveMarks, a2UsualMarks, A2_MARKS);
	return 0;
}

// Changes bytes in the drive's table of what it looks for, which has each mark backwards: the one before the data
// from 1, the one before a sector's number from 18. The rest is what it writes between them. A list that doesn't fit is code
// for the processor in Apple's other 3.5-inch drive, which some games send to either.
static uint8_t setMarks(struct Apple2* a2, uint16_t list) {
	enum { TABLE = 22 };
	unsigned const size = peek16(a2, list), start = peek(a2, (uint16_t) (list + 2));
	if (!size || start + size - 1 > TABLE) {
		return 0;
	}
	for (unsigned i = 0; i < size - 1; i++) {
		unsigned const at = start + i;
		uint8_t const value = peek(a2, (uint16_t) (list + 3 + i));
		if (at >= 1 && at <= 3) {
			a2->m.driveMarks[6 - at] = value;
		} else if (at >= 18 && at <= 20) {
			a2->m.driveMarks[20 - at] = value;
		}
	}
	return 0;
}

// A SmartPort call: its number and the address of its parameters come after the JSR
static uint8_t smartPortCall(struct Apple2* a2) {
	struct A2Machine* m = &a2->m;
	uint16_t const low = (uint16_t) (0x100 | (uint8_t) (m->cpu.s + 1)), high = (uint16_t) (0x100 | (uint8_t) (m->cpu.s + 2));
	uint16_t const from = (uint16_t) (peek(a2, low) | peek(a2, high) << 8);
	uint8_t const command = peek(a2, (uint16_t) (from + 1));
	uint16_t const list = peek16(a2, (uint16_t) (from + 2));
	poke(a2, low, (uint8_t) (from + 3));
	poke(a2, high, (uint8_t) ((from + 3) >> 8));
	uint8_t const unit = peek(a2, (uint16_t) (list + 1)), code = peek(a2, (uint16_t) (list + 4));
	uint16_t const buffer = peek16(a2, (uint16_t) (list + 2));
	uint32_t const block = peek16(a2, (uint16_t) (list + 4)) | (uint32_t) peek(a2, (uint16_t) (list + 6)) << 16;
	if (unit > 2 || (!unit && command != 0 && command != 4 && command != 5)) {
		return BLOCK_NO_DEVICE;
	}
	unsigned const drive = unit == 2;
	const struct A2Disk* const disk = blockDisk(a2, drive);
	switch (command) {
	case 0: {
		uint8_t out[25] = { 0 };
		unsigned size = 0;
		uint32_t const count = disk ? disk->blockCount : 0;
		uint8_t const status = (uint8_t) (0xE8 | (disk ? 0x10 : 0) | (disk && disk->writeProtected ? 4 : 0));
		if (!unit) {
			if (code) {
				return BLOCK_BAD_CONTROL;
			}
			out[0] = 2;  // drives
			size = 8;
		} else if (code == 0 || code == 3) {
			out[0] = status;
			out[1] = (uint8_t) count;
			out[2] = (uint8_t) (count >> 8);
			size = 4;
			if (code) {
				static const char name[] = "DISK 3.5        ";
				out[4] = 8;
				memcpy(out + 5, name, 16);
				out[21] = 1;  // Apple's 3.5-inch drive, whose marks can be changed
				out[22] = 0xC0;
				size = 25;
			}
		} else {
			return BLOCK_BAD_CONTROL;
		}
		for (unsigned i = 0; i < size; i++) {
			poke(a2, (uint16_t) (buffer + i), out[i]);
		}
		m->blockX = (uint8_t) size;
		return 0;
	}
	case 1: case 2:
		return blockMove(a2, drive, command == 2, buffer, block);
	case 3:
		return formatBlocks(a2, drive);
	case 4:
		return drive ? 0 : unit && code == 7 ? setMarks(a2, buffer) : unit && code == 8 ? usualMarks(m) : 0;
	case 5:
		return drive ? 0 : usualMarks(m);
	}
	return BLOCK_BAD_CALL;
}

// The AppleMouse II's card. Its ROM is made here too: the bytes programs know it by, the table of where its eight
// routines start, and the routines, each handing its call to mouseCall by a write to the card. PR#2 and IN#2 from BASIC
// come to mouseBasic the same way.
enum { MOUSE_SET, MOUSE_SERVE, MOUSE_READ, MOUSE_CLEAR, MOUSE_PLACE, MOUSE_CLAMP, MOUSE_HOME, MOUSE_START };
enum { MOUSE_LINE = 17 };

static uint8_t mouseRom(unsigned at) {
	static const uint8_t rom[0x38] = {
		0xB8, 0x50, 0x1D, 0x00, 0x00,                                // $C200 CLV, BVC $C220
		0x38, 0x90, 0x18, 0xB8, 0x50, 0x15, 0x01, 0x20,              // $C205 SEC, or $C207 CLC; CLV, BVC $C220; what it is
		0x31, 0x31, 0x31, 0x31, 0x00,                                // Pascal's four entries, which only say no
		0x38, 0x40, 0x48, 0x50, 0x58, 0x60, 0x68, 0x70,              // $C212 the eight routines
		0x34, 0x34, 0x34, 0x34, 0x34, 0x34,                          // and some that do nothing
		0x8D, 0xA8, 0xC0, 0xAD, 0xA1, 0xC0, 0xD0, 0x04,              // $C220 STA $C0A8, LDA $C0A1, BNE $C22C
		0xAD, 0xA2, 0xC0, 0x60,                                      // LDA $C0A2, RTS
		0xA2, MOUSE_LINE, 0xA9, 0x8D, 0x60,                          // $C22C LDX #17, LDA #$8D, RTS: a line typed
		0xA2, 0x03, 0x60,                                            // $C231 LDX #3, RTS
		0x18, 0x60,                                                  // $C234 CLC, RTS
	};
	if (at < sizeof(rom)) {
		return rom[at];
	}
	if (at < 0x78) {
		// STA $C0A0 and on, LDA $C0A0, LSR A, RTS: carry for an error
		const uint8_t call[8] = { 0x8D, (uint8_t) (0xA0 + ((at - 0x38) >> 3)), 0xC0, 0xAD, 0xA0, 0xC0, 0x4A, 0x60 };
		return call[at & 7];
	}
	return at == 0xFB ? 0xD6 : 0;
}

// Its places in memory: two bytes in each of eight rows, a slot's at the row's start and its number
enum { MOUSE_X_LOW = 0x478, MOUSE_Y_LOW = 0x4F8, MOUSE_X_HIGH = 0x578, MOUSE_Y_HIGH = 0x5F8, MOUSE_STATUS = 0x778, MOUSE_MODE = 0x7F8, MOUSE_SLOT = 2 };

static int32_t mouseWord(const struct Apple2* a2, uint16_t low, uint16_t high) {
	return (int16_t) (peek(a2, low) | peek(a2, high) << 8);
}

static void mouseShow(struct Apple2* a2) {
	const struct A2Machine* const m = &a2->m;
	poke(a2, MOUSE_X_LOW + MOUSE_SLOT, (uint8_t) m->mouse[0]);
	poke(a2, MOUSE_X_HIGH + MOUSE_SLOT, (uint8_t) (m->mouse[0] >> 8));
	poke(a2, MOUSE_Y_LOW + MOUSE_SLOT, (uint8_t) m->mouse[1]);
	poke(a2, MOUSE_Y_HIGH + MOUSE_SLOT, (uint8_t) (m->mouse[1] >> 8));
}

static uint8_t mouseCall(struct Apple2* a2, unsigned which, uint8_t value) {
	struct A2Machine* m = &a2->m;
	switch (which) {
	case MOUSE_START:
		m->mouse[0] = m->mouse[1] = m->mouseLow[0] = m->mouseLow[1] = 0;
		m->mouseHigh[0] = m->mouseHigh[1] = 1023;
		m->mouseCalls = m->mouseMoved = m->mouseWasDown = 0;
		m->cpu.irq &= (uint8_t) ~IRQ_MOUSE;
		mouseShow(a2);
		poke(a2, MOUSE_STATUS + MOUSE_SLOT, 0);
		value = 0;
		// Fall through
	case MOUSE_SET:
		if (value > 15) {
			return 1;
		}
		m->mouseMode = value;
		poke(a2, MOUSE_MODE + MOUSE_SLOT, value);
		return 0;
	case MOUSE_SERVE: {
		uint8_t const calls = m->mouseCalls;
		poke(a2, MOUSE_STATUS + MOUSE_SLOT, (uint8_t) ((peek(a2, MOUSE_STATUS + MOUSE_SLOT) & 0xF1) | calls));
		m->mouseCalls = 0;
		m->cpu.irq &= (uint8_t) ~IRQ_MOUSE;
		return !calls;
	}
	case MOUSE_READ: {
		bool const down = m->mouseDown & 1;
		mouseShow(a2);
		poke(a2, MOUSE_STATUS + MOUSE_SLOT, (uint8_t) (down << 7 | m->mouseWasDown << 6 | m->mouseMoved << 5));
		m->mouseWasDown = down;
		m->mouseMoved = 0;
		return 0;
	}
	case MOUSE_CLEAR:
		m->mouse[0] = m->mouse[1] = 0;
		mouseShow(a2);
		return 0;
	case MOUSE_PLACE:
		m->mouse[0] = mouseWord(a2, MOUSE_X_LOW + MOUSE_SLOT, MOUSE_X_HIGH + MOUSE_SLOT);
		m->mouse[1] = mouseWord(a2, MOUSE_Y_LOW + MOUSE_SLOT, MOUSE_Y_HIGH + MOUSE_SLOT);
		return 0;
	case MOUSE_CLAMP: {
		// The limits are in the first slot's places, whichever slot it's in
		unsigned const axis = value & 1;
		m->mouseLow[axis] = mouseWord(a2, MOUSE_X_LOW, MOUSE_X_HIGH);
		m->mouseHigh[axis] = mouseWord(a2, MOUSE_Y_LOW, MOUSE_Y_HIGH);
		return 0;
	}
	default:
		m->mouse[0] = m->mouseLow[0];
		m->mouse[1] = m->mouseLow[1];
		return 0;
	}
}

// From BASIC: PRINT CHR$(1) and CHR$(0) turn it on and off, and INPUT X, Y, B gets a line made in the input buffer
static void mouseBasic(struct Apple2* a2, uint8_t value) {
	struct A2Machine* m = &a2->m;
	uint16_t const entry = 0xC000 | MOUSE_SLOT << 8;
	m->mouseLetter = value;
	// Whether it's for input: the monitor's pointer says, or DOS's or ProDOS's copy when they have taken that over
	m->mouseAnswer = peek16(a2, 0x38) == entry || (peek(a2, 0x3D0) == 0x4C && (peek16(a2, 0xAA55) == entry || peek16(a2, 0xBE32) == entry));
	if (!m->mouseAnswer) {
		if ((value & 0x7F) <= 1) {
			if (value & 1) {
				mouseCall(a2, MOUSE_START, 0);
			}
			mouseCall(a2, MOUSE_SET, value & 1);
		}
		return;
	}
	// The character the cursor covered goes back
	poke(a2, (uint16_t) (peek16(a2, 0x28) + m->cpu.y), value);
	bool const down = m->mouseDown & 1;
	int const button = down ? m->mouseWasDown ? 1 : 2 : m->mouseWasDown ? 3 : 4;
	int32_t const numbers[2] = { m->mouse[0], m->mouse[1] };
	uint8_t line[MOUSE_LINE];
	unsigned n = 0;
	for (int i = 0; i < 2; i++) {
		uint32_t left = (uint32_t) (numbers[i] < 0 ? -numbers[i] : numbers[i]);
		line[n++] = numbers[i] < 0 ? '-' : '+';
		for (uint32_t place = 10000; place; place /= 10) {
			line[n++] = (uint8_t) ('0' + left / place % 10);
		}
		line[n++] = ',';
	}
	line[n++] = m->key & 0x80 ? '-' : '+';
	line[n++] = '0';
	line[n++] = (uint8_t) ('0' + button);
	for (unsigned i = 0; i < MOUSE_LINE; i++) {
		poke(a2, (uint16_t) (0x200 + i), line[i] | 0x80);
	}
	m->mouseWasDown = down;
	m->mouseMoved = 0;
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
	bool const iie = a2->model == A2_IIE;
	switch (low >> 4) {
	case 0x0:
		if (iie && write) {
			iieSwitch(m, low & 15);
			mapMemory(a2);
		}
		return m->key;
	case 0x1:
		if (iie && !write && low & 15) {
			return (uint8_t) (iieStatus(m, low & 15) << 7 | (m->key & 0x7F));
		}
		m->key &= 0x7F;
		if (iie) {
			// Bit 7 is a key held now
			return m->key | (uint8_t) (m->keyDown << 7);
		}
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
		case 14: case 15:
			m->dhires = iie && !(low & 1);
			break;
		}
		mapMemory(a2);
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
		mapMemory(a2);
		break;
	case 0xA:
		// Only the mouse card's own ROM calls it: a program looking for a modem there writes here too
		if (a2->mouseCard && write && m->cpu.pc >> 8 == 0xC2) {
			if ((low & 15) < 8) {
				m->mouseAnswer = mouseCall(a2, low & 7, value);
			} else {
				mouseBasic(a2, value);
			}
		} else if (a2->mouseCard && !write && (low & 15) < 3) {
			return low & 2 ? m->mouseLetter : m->mouseAnswer;
		}
		break;
	case 0xE:
		diskSwitch(a2, low & 15);
		if (write) {
			m->latch = value;
		} else if (!(low & 1)) {
			return m->shift;
		}
		break;
	case 0xD:
		if (a2->blockCard && write && !(low & 14)) {
			m->blockX = m->blockY = 0;
			m->blockA = low & 1 ? smartPortCall(a2) : prodosCall(a2);
		} else if (a2->blockCard && !write && (low & 15) >= 1 && (low & 15) <= 3) {
			return (low & 3) == 1 ? m->blockA : (low & 3) == 2 ? m->blockX : m->blockY;
		}
		break;
	}
	return m->bus;
}

// $C100 to $CFFF: the cards' ROMs, or the IIe's own, and the Mockingboard's chips
static uint8_t slotAccess(struct Apple2* a2, uint16_t address, bool write, uint8_t value) {
	struct A2Machine* m = &a2->m;
	unsigned const page = address >> 8;
	if (a2->model == A2_IIE) {
		// Slot 3's page also turns on the IIe's own ROM from $C800, until $CFFF is read
		if (page == 0xC3 && !m->slot3) {
			m->internalC8 = 1;
		}
		bool const own = m->internal || (page == 0xC3 && !m->slot3) || (page >= 0xC8 && m->internalC8);
		if (address == 0xCFFF) {
			m->internalC8 = 0;
		}
		if (own) {
			return a2->roms.system[address - 0xC000];
		}
	}
	if (page == 0xC4 && a2->voicesCard) {
		return voicesAccess(m, address, write, value);
	}
	if (page == 0xC2 && a2->mouseCard) {
		return mouseRom(address & 0xFF);
	}
	if (page == 0xC5 && a2->blockCard) {
		return blockRom(address & 0xFF);
	}
	if (page != 0xC6 || a2->blockCard) {
		// An empty slot reads what the video last fetched, but a program that looks for a drive's card takes a 0 for
		// one and jumps there. It's no card to any of them at $FF.
		return page < 0xC8 ? 0xFF : m->bus;
	}
	// People with disks of both kinds had a card of each; here it's the card for the disk that's in
	return (a2->disks[0] && a2->disks[0]->sectors13 ? a2->roms.boot13 : a2->roms.boot)[address & 0xFF];
}

// The registers and the cards
static __attribute__((noinline)) uint8_t outside(struct Apple2* a2, uint16_t address, bool write, uint8_t value) {
	catchUp(a2);
	value = address < 0xC100 ? io(a2, address, write, value) : slotAccess(a2, address, write, value);
	plan(a2);
	return value;
}

// An instruction's first byte, always in the processor's step itself: the compiler's own choice has changed with the
// size of code elsewhere, and a call for every instruction costs 3%
static inline __attribute__((always_inline)) uint8_t a2Fetch(struct Apple2* a2, uint16_t address) {
	a2Cycle(a2);
	const uint8_t* page = a2->readPage[address >> 8];
	return page ? page[address & 0xFF] : outside(a2, address, false, 0);
}

static uint8_t a2Read(struct Apple2* a2, uint16_t address) {
	return a2Fetch(a2, address);
}

static void a2Write(struct Apple2* a2, uint16_t address, uint8_t value) {
	a2Cycle(a2);
	uint8_t* page = a2->writePage[address >> 8];
	if (page) {
		if (address >> 7 == a2->shown) {
			catchUp(a2);
			plan(a2);
		}
		page[address & 0xFF] = value;
	} else if (address >= 0xC000 && address < 0xD000) {
		outside(a2, address, true, value);
	}
}

static void resetCpu(struct Apple2* a2) {
	mapMemory(a2);
	plan(a2);
	if (a2->model == A2_IIE) {
		a2CmosReset(a2, &a2->m.cpu);
	} else {
		a2CpuReset(a2, &a2->m.cpu);
	}
	catchUp(a2);
}

void a2ResetKey(struct Apple2* a2) {
	struct A2Machine* m = &a2->m;
	m->phases = m->drive = m->q6 = m->q7 = 0;
	for (int i = 0; i < 2; i++) {
		a2ViaReset(&m->voices[i], &m->voices[i].via);
		a2PsgPower(&m->voices[i].psg);
	}
	m->mouseMode = m->mouseCalls = 0;
	m->cpu.irq = 0;
	voicesTimes(m);
	if (m->motor && !m->motorOff) {
		m->motorOff = (uint32_t) A2_CPU_CLOCK;
	}
	if (a2->model == A2_IIE) {
		m->store80 = m->auxRead = m->auxWrite = m->auxZero = m->internal = m->slot3 = m->internalC8 = 0;
		m->columns80 = m->altChars = m->dhires = 0;
		m->page2 = m->hires = 0;
		m->cardRead = m->cardBank1 = m->cardPrewrite = 0;
		m->cardWrite = 1;
	}
	resetCpu(a2);
}

void a2Power(struct Apple2* a2) {
	struct A2Machine* m = &a2->m;
	memset(m, 0, sizeof(*m));
	a2->behind = 0;
	a2->event = 1;
	makeDots();
	// The RAM chips come up in stripes, which the start-up code relies on not being a warm start
	for (unsigned i = 0; i < 0x10000; i++) {
		m->ram[0][i] = m->ram[1][i] = i & 2 ? 0x00 : 0xFF;
	}
	m->text = 1;
	m->random = 0x2A6D365B;
	usualMarks(m);
	for (int i = 0; i < 2; i++) {
		a2ViaPower(&m->voices[i].via);
		a2PsgPower(&m->voices[i].psg);
		m->voices[i].bus = 7;
		m->mouseHigh[i] = 1023;
	}
	if (a2->disks[0]) {
		a2->blockCard = a2->disks[0]->blocks != NULL;
	}
	m->cardBank1 = 0;
	m->cardWrite = 1;
	m->cpu.p = FLAG_U | FLAG_I;
	resetCpu(a2);
}

void a2Insert(struct Apple2* a2, unsigned drive, struct A2Disk* disk) {
	a2->disks[drive & 1] = disk;
}

// The IIe's keys with two characters, each with the one it has with Shift
static const char shifted[] = "1!2@3#4$5%6^7&8*9(0)-_=+[{]}\\|;:'\"`~,<.>/?";

uint8_t a2KeyFor(uint8_t ascii, bool* shift) {
	*shift = ascii >= 'A' && ascii <= 'Z';
	if (*shift) {
		return ascii + 32;
	}
	for (size_t i = 1; i < sizeof(shifted) - 1; i += 2) {
		if (shifted[i] == ascii) {
			*shift = true;
			return (uint8_t) shifted[i - 1];
		}
	}
	return ascii & 0x7F;
}

// The code a key sends. The II Plus has only capitals.
static uint8_t keyCode(const struct Apple2* a2, uint8_t key, const struct A2Input* input) {
	if (key >= 'a' && key <= 'z') {
		key -= input->shift || !a2->m.capsOff || a2->model != A2_IIE ? 32 : 0;
	} else if (input->shift) {
		for (size_t i = 0; i < sizeof(shifted) - 1; i += 2) {
			if (shifted[i] == key) {
				key = (uint8_t) shifted[i + 1];
				break;
			}
		}
	}
	return input->control && key >= 0x40 && key < 0x7F ? key & 0x1F : key;
}

// The keyboard at the start of a frame: a key going down is the last key, and one held goes on repeating, on
// the II Plus as well (its own needed the REPT key held too)
static void readKeyboard(struct Apple2* a2, const struct A2Input* input) {
	struct A2Machine* m = &a2->m;
	m->capsOff ^= input->caps && !m->capsHeld;
	m->capsHeld = input->caps;
	m->keyDown = 0;
	bool pressed = false;
	for (unsigned key = 0; key < 128; key++) {
		unsigned const bit = 1u << (key & 7);
		if (input->keys[key >> 3] & bit) {
			m->keyDown = 1;
			if (!(m->keysHeld[key >> 3] & bit)) {
				m->keyLast = (uint8_t) key;
				pressed = true;
			}
		}
	}
	memcpy(m->keysHeld, input->keys, sizeof(m->keysHeld));
	if (pressed) {
		m->keyRepeat = 32;
	} else if (!(m->keysHeld[m->keyLast >> 3] >> (m->keyLast & 7) & 1) || --m->keyRepeat) {
		return;
	} else {
		m->keyRepeat = 4;
	}
	m->key = keyCode(a2, m->keyLast, input) | 0x80;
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
	int const moves[2] = { input->mouseX, input->mouseY };
	for (int i = 0; i < 2; i++) {
		m->mouseMoves[i] = moves[i] > 1000 ? 1000 : moves[i] < -1000 ? -1000 : moves[i];
	}
	m->mouseDown = (uint8_t) ((m->mouseDown & 2) | input->mouseButton);
	readKeyboard(a2, input);
	m->blockBusy -= m->blockBusy != 0;
	a2->soundFrames = 0;
	a2->frameDone = false;
	plan(a2);
	if (a2->model == A2_IIE) {
		while (!a2->frameDone) {
			a2CmosStep(a2, &m->cpu);
		}
	} else {
		while (!a2->frameDone) {
			a2CpuStep(a2, &m->cpu);
		}
	}
	catchUp(a2);
}

uint32_t a2Color(unsigned index) {
	static const uint32_t colors[16] = {
		0x000000, 0xE31E60, 0x604EBD, 0xFF44FD, 0x00A360, 0x9C9C9C, 0x14CFFD, 0xD0C3FF,
		0x607203, 0xFF6A3C, 0x9C9C9C, 0xFFA0D0, 0x14F53C, 0xD0DD8D, 0x72FFD0, 0xFFFFFF,
	};
	return colors[index & 15];
}

size_t a2StateSize(void) {
	return sizeof(struct A2Machine);
}

void a2Save(const struct Apple2* a2, void* out) {
	memcpy(out, &a2->m, sizeof(a2->m));
}

// A state from a file or a netplay host may hold anything: what's used as an index, a count or a switch is
// brought into range (no change to one this core saved)
bool a2LoadState(struct Apple2* a2, const void* in, size_t size) {
	struct A2Machine* m = &a2->m;
	if (size < sizeof(*m)) {
		return false;
	}
	memcpy(m, in, sizeof(*m));
	if (a2->model == A2_IIE) {
		a2CmosLoaded(&m->cpu);
	} else {
		a2CpuLoaded(&m->cpu);
	}
	m->line %= A2_LINES;
	m->column %= A2_LINE_CYCLES;
#define AT(name) offsetof(struct A2Machine, name)
	static const size_t switches[] = {
		AT(text), AT(mixed), AT(page2), AT(hires), AT(store80), AT(auxRead), AT(auxWrite), AT(auxZero), AT(internal),
		AT(slot3), AT(internalC8), AT(columns80), AT(altChars), AT(dhires), AT(cardRead), AT(cardWrite), AT(cardPrewrite),
		AT(cardBank1), AT(capsOff), AT(capsHeld), AT(keyDown), AT(speaker), AT(drive), AT(motor), AT(q6), AT(q7), AT(flux),
	};
#undef AT
	for (size_t i = 0; i < sizeof(switches) / sizeof(*switches); i++) {
		uint8_t* const at = (uint8_t*) m + switches[i];
		*at = *at != 0;
	}
	if (a2->model != A2_IIE) {
		m->store80 = m->auxRead = m->auxWrite = m->auxZero = m->columns80 = m->dhires = 0;
	}
	if (m->soundCycles < 0 || m->soundCycles >= A2_SAMPLE_CYCLES || m->soundSum > m->soundCycles || m->soundSum < -m->soundCycles) {
		m->soundCycles = m->soundSum = 0;
	}
	int32_t const loudest = (8192 + 6 * 4096) * 256;
	m->cpu.irq = 0;
	m->voicesClock &= 7;
	m->voicesRan = m->voicesRan > 4096 ? 0 : m->voicesRan;
	m->voicesSteps = m->voicesSteps > 4096 ? 0 : m->voicesSteps;
	for (int i = 0; i < 2; i++) {
		m->soundLevel[i] = m->soundLevel[i] > loudest ? loudest : m->soundLevel[i] < -loudest ? -loudest : m->soundLevel[i];
		struct A2Voices* const v = &m->voices[i];
		a2ViaLoaded(&v->via);
		a2PsgLoaded(&v->psg);
		v->bus &= 7;
		v->away = v->away != 0;
		if (v->sum < 0 || v->sum > (int32_t) m->voicesSteps * 3 * 4096) {
			v->sum = 0;
		}
		int32_t* const places[] = { &m->mouse[i], &m->mouseLow[i], &m->mouseHigh[i], &m->mouseMoves[i] };
		for (int n = 0; n < 4; n++) {
			*places[n] = *places[n] > 32767 ? 32767 : *places[n] < -32768 ? -32768 : *places[n];
		}
	}
	voicesTimes(m);
	m->mouseMode &= 15;
	m->mouseCalls &= 14;
	m->mouseDown &= 3;
	m->cpu.irq |= m->mouseCalls ? IRQ_MOUSE : 0;
	m->keyLast &= 127;
	m->keyRepeat = m->keyRepeat < 1 ? 1 : m->keyRepeat > 32 ? 32 : m->keyRepeat;
	m->phases &= 15;
	m->sequence &= 0xE1;
	m->bitTime &= 63;
	m->random += !m->random;
	for (int d = 0; d < 2; d++) {
		if (m->drives[d].quarter >= A2_QUARTER_TRACKS) {
			m->drives[d].quarter = 0;
		}
	}
	// Dots of the line being drawn that were before the state aren't in it
	memset(a2->dots, 0, sizeof(a2->dots));
	a2->lineColor = !m->text;
	a2->lineDouble = false;
	mapMemory(a2);
	return true;
}
