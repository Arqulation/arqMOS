/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "apple2.h"

#include <string.h>

// The Apple II Plus and IIe, a cycle at a time: each cycle the video fetches a byte and draws it, the disk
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
#undef M6502_NAME
#undef M6502_CMOS
#define M6502_NAME(x) a2Cmos##x
#define M6502_CMOS 1
#include "m6502.inc"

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
static uint16_t videoAddress(const struct A2Machine* m, bool graphics, bool iie) {
	unsigned const h = m->column < 40 ? 24 + m->column : m->column == 40 ? 0 : m->column - 41;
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
	return (uint16_t) (m->column >= 40 && !iie ? address | 0x1000 : address);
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

// A cycle's fourteen dots when each memory bank gives seven: 80 columns and double resolution
static void drawDouble(struct Apple2* a2, uint8_t aux, uint8_t value, bool text) {
	struct A2Machine* m = &a2->m;
	uint8_t* out = a2->dots + m->column * 14;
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
			bits |= (a >> ((m->column * 14 + i) & 3) & 1) << i | (b >> ((m->column * 14 + i) & 3) & 1) << (i + 7);
		}
	}
	for (int i = 0; i < 14; i++) {
		out[i] = bits >> i & 1;
	}
}

static void drawByte(struct Apple2* a2, uint8_t value, bool text) {
	struct A2Machine* m = &a2->m;
	uint8_t* out = a2->dots + m->column * 14;
	if (text && a2->model == A2_IIE) {
		unsigned const bits = iieShape(a2, value);
		for (int i = 0; i < 7; i++) {
			out[2 * i] = out[2 * i + 1] = bits >> i & 1;
		}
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
	if (!a2->lineColor || a2->mono) {
		for (int x = 0; x < A2_WIDTH; x++) {
			out[x] = dots[x] ? 15 : 0;
		}
		return;
	}
	// Doubled dots leave seven earlier than the rest, which is another place in the colour signal's turn
	unsigned const phase = a2->lineDouble ? 1 : 0;
	unsigned window = (unsigned) dots[0] << phase;
	for (int x = 0; x < A2_WIDTH; x++) {
		// window holds the dots x - 2 to x + 1 by where each is in the colour signal's turn
		unsigned const next = (x + 1 + phase) & 3;
		window = (window & ~(1u << next)) | (unsigned) (x + 1 < A2_WIDTH ? dots[x + 1] : 0) << next;
		out[x] = (uint8_t) window;
	}
}

static inline void videoCycle(struct Apple2* a2) {
	struct A2Machine* m = &a2->m;
	bool const text = m->text || (m->mixed && m->line >= 160 && (m->line < 192 || m->line >= 224));
	uint16_t const address = videoAddress(m, !text && m->hires, a2->model == A2_IIE);
	uint8_t const value = m->bus = m->ram[0][address];
	if (m->line < A2_HEIGHT && m->column < 40) {
		if (!m->column) {
			a2->lineColor = !m->text;
			a2->lineDouble = m->columns80 && (text || m->dhires);
		}
		if (m->columns80 && (text || m->dhires)) {
			drawDouble(a2, m->ram[1][address], value, text);
		} else {
			drawByte(a2, value, text);
		}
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
static inline void diskCycle(struct Apple2* a2) {
	struct A2Machine* m = &a2->m;
	if (!m->motor) {
		return;
	}
	if (m->motorOff && !--m->motorOff) {
		m->motor = 0;
		return;
	}
	const struct A2Disk* disk = a2->disks[m->drive];
	unsigned const bitTime = disk ? disk->bitTime : 32;
	for (int step = 0; step < 2; step++) {
		unsigned pulse = 0;
		m->bitTime += 4;
		if (m->bitTime >= bitTime) {
			m->bitTime -= bitTime;
			if (m->q7) {
				diskWriteBit(a2);
			} else {
				pulse = disk ? diskBit(a2) : 0;
			}
		}
		uint8_t const line = m->sequence >> 7;
		uint8_t const code = a2->roms.logic[m->sequence | (pulse ? 0 : 0x10) | m->q7 << 3 | m->q6 << 2 | m->shift >> 7 << 1];
		m->sequence = (uint8_t) ((code & 0xC0) | (code >> 5 & 1) | (code & 0x10) << 1);
		m->flux |= line ^ m->sequence >> 7;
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
			m->shift = (uint8_t) (m->shift >> 1 | (disk && disk->writeProtected ? 0x80 : 0));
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

static inline void a2Cycle(struct Apple2* a2) {
	struct A2Machine* m = &a2->m;
	videoCycle(a2);
	soundCycle(a2);
	diskCycle(a2);
	for (int i = 0; i < 4; i++) {
		m->paddleTime[i] -= m->paddleTime[i] != 0;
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

static uint8_t blockMove(struct Apple2* a2, bool write, uint16_t buffer, uint32_t block) {
	struct A2Disk* const disk = a2->disks[0];
	uint8_t bytes[A2_BLOCK_SIZE];
	if (!disk || !disk->blocks) {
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

static uint8_t formatBlocks(const struct Apple2* a2) {
	const struct A2Disk* const disk = a2->disks[0];
	return !disk || !disk->blocks ? BLOCK_OFFLINE : disk->writeProtected ? BLOCK_PROTECTED : 0;
}

// ProDOS's call, with its command, unit, buffer and block at $42
static uint8_t prodosCall(struct Apple2* a2) {
	struct A2Machine* m = &a2->m;
	const struct A2Disk* const disk = a2->disks[0];
	uint8_t const command = peek(a2, 0x42);
	if (peek(a2, 0x43) & 0x80) {
		return BLOCK_NO_DEVICE;
	}
	switch (command) {
	case 0:
		if (!disk || !disk->blocks) {
			return BLOCK_OFFLINE;
		}
		m->blockX = (uint8_t) disk->blockCount;
		m->blockY = (uint8_t) (disk->blockCount >> 8);
		return disk->writeProtected ? BLOCK_PROTECTED : 0;
	case 1: case 2:
		return blockMove(a2, command == 2, peek16(a2, 0x44), peek16(a2, 0x46));
	case 3:
		return formatBlocks(a2);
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
	const struct A2Disk* const disk = a2->disks[0] && a2->disks[0]->blocks ? a2->disks[0] : NULL;
	uint16_t const low = (uint16_t) (0x100 | (uint8_t) (m->cpu.s + 1)), high = (uint16_t) (0x100 | (uint8_t) (m->cpu.s + 2));
	uint16_t const from = (uint16_t) (peek(a2, low) | peek(a2, high) << 8);
	uint8_t const command = peek(a2, (uint16_t) (from + 1));
	uint16_t const list = peek16(a2, (uint16_t) (from + 2));
	poke(a2, low, (uint8_t) (from + 3));
	poke(a2, high, (uint8_t) ((from + 3) >> 8));
	uint8_t const unit = peek(a2, (uint16_t) (list + 1)), code = peek(a2, (uint16_t) (list + 4));
	uint16_t const buffer = peek16(a2, (uint16_t) (list + 2));
	uint32_t const block = peek16(a2, (uint16_t) (list + 4)) | (uint32_t) peek(a2, (uint16_t) (list + 6)) << 16;
	if (unit > 1 || (!unit && command != 0 && command != 4 && command != 5)) {
		return BLOCK_NO_DEVICE;
	}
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
			out[0] = 1;  // drives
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
		return blockMove(a2, command == 2, buffer, block);
	case 3:
		return formatBlocks(a2);
	case 4:
		return unit && code == 7 ? setMarks(a2, buffer) : unit && code == 8 ? usualMarks(m) : 0;
	case 5:
		return usualMarks(m);
	}
	return BLOCK_BAD_CALL;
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

// $C100 to $CFFF: the cards' ROMs, or the IIe's own
static uint8_t slotRead(struct Apple2* a2, uint16_t address) {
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
	if (page == 0xC5 && a2->blockCard) {
		return blockRom(address & 0xFF);
	}
	if (page != 0xC6 || a2->blockCard) {
		return m->bus;
	}
	// People with disks of both kinds had a card of each; here it's the card for the disk that's in
	return (a2->disks[0] && a2->disks[0]->sectors13 ? a2->roms.boot13 : a2->roms.boot)[address & 0xFF];
}

static uint8_t a2Read(struct Apple2* a2, uint16_t address) {
	a2Cycle(a2);
	const uint8_t* page = a2->readPage[address >> 8];
	if (page) {
		return page[address & 0xFF];
	}
	return address < 0xC100 ? io(a2, address, false, 0) : slotRead(a2, address);
}

static void a2Write(struct Apple2* a2, uint16_t address, uint8_t value) {
	a2Cycle(a2);
	uint8_t* page = a2->writePage[address >> 8];
	if (page) {
		page[address & 0xFF] = value;
	} else if (address >= 0xC000 && address < 0xC100) {
		io(a2, address, true, value);
	} else if (address >= 0xC100 && address < 0xD000) {
		slotRead(a2, address);
	}
}

static void resetCpu(struct Apple2* a2) {
	mapMemory(a2);
	if (a2->model == A2_IIE) {
		a2CmosReset(a2, &a2->m.cpu);
	} else {
		a2CpuReset(a2, &a2->m.cpu);
	}
}

void a2ResetKey(struct Apple2* a2) {
	struct A2Machine* m = &a2->m;
	m->phases = m->drive = m->q6 = m->q7 = 0;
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
	// The RAM chips come up in stripes, which the start-up code relies on not being a warm start
	for (unsigned i = 0; i < 0x10000; i++) {
		m->ram[0][i] = m->ram[1][i] = i & 2 ? 0x00 : 0xFF;
	}
	m->text = 1;
	m->random = 0x2A6D365B;
	usualMarks(m);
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
	readKeyboard(a2, input);
	m->blockBusy -= m->blockBusy != 0;
	a2->soundFrames = 0;
	a2->frameDone = false;
	if (a2->model == A2_IIE) {
		while (!a2->frameDone) {
			a2CmosStep(a2, &m->cpu);
		}
	} else {
		while (!a2->frameDone) {
			a2CpuStep(a2, &m->cpu);
		}
	}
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
	int32_t const loudest = 8192 * 256;
	m->soundLevel = m->soundLevel > loudest ? loudest : m->soundLevel < -loudest ? -loudest : m->soundLevel;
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
