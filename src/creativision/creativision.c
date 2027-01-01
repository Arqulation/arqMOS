/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "creativision.h"

#include <stddef.h>
#include <string.h>

// The VTech CreatiVision, from MAME's driver (its memory map, the PIA's wiring, the keyboard's
// matrix and the cartridges' layouts), with Arqulators' 6502, SN76489 and TMS9918.

struct Creativision;
static uint8_t crvRead(struct Creativision* crv, uint16_t address);
static void crvWrite(struct Creativision* crv, uint16_t address, uint8_t value);

// The VDP draws into the canvas: the displayed lines and eight lines of border above and below, and
// a spare row for the rest.
static inline int32_t crvRow(const struct Creativision* crv, uint32_t y) {
	uint32_t const lines = crv->m.vdp.lines;
	uint32_t row = y < 192 + CRV_BORDER ? y + CRV_BORDER : y >= lines - CRV_BORDER ? y - (lines - CRV_BORDER) : CRV_HEIGHT;
	return (int32_t) (row * TMS9918_DOTS);
}

static inline void crvIrq(struct Creativision* crv, unsigned level) {
	crv->m.cpu.irq = (uint8_t) level;
}

static void crvVdpSync(struct Creativision* crv);

#define TMS9918_NAME(x) crvVdp##x
#define TMS9918_BUS struct Creativision
#define TMS9918_STATE(m) ((m)->m.vdp)
#define TMS9918_DOT uint8_t
#define TMS9918_PICTURE(m) ((m)->canvas)
#define TMS9918_ROW(m, y) crvRow(m, y)
#define TMS9918_IRQ(m, level) crvIrq(m, level)
#define TMS9918_FRAME(m) ((m)->m.frameDone = 1)
#define TMS9918_SYNC(m) crvVdpSync(m)
#include "tms9918.inc"

#define SN76489_NAME(x) crvPsg##x
#define SN76489_TI 1
#include "sn76489.inc"

#define M6502_NAME(x) crvCpu##x
#define M6502_BUS struct Creativision
#define M6502_RD(m, a) crvRead(m, a)
#define M6502_WR(m, a, v) crvWrite(m, a, v)
#define M6502_CMOS 0
#include "m6502.inc"

// Each key's row and lines (MAME's keyboard matrix)
const struct CrvKey crvKeys[CRV_RESET] = {
	[CRV_P1_UP] = { CRV_ROW_JOY1, 3, 3 }, [CRV_P1_DOWN] = { CRV_ROW_JOY1, 1, 1 },
	[CRV_P1_LEFT] = { CRV_ROW_JOY1, 5, 5 }, [CRV_P1_RIGHT] = { CRV_ROW_JOY1, 2, 2 },
	[CRV_P1_BUTTON1] = { CRV_ROW_KEYS1, 7, 7 }, [CRV_P1_BUTTON2] = { CRV_ROW_JOY1, 7, 7 },
	[CRV_P2_UP] = { CRV_ROW_JOY2, 3, 3 }, [CRV_P2_DOWN] = { CRV_ROW_JOY2, 1, 1 },
	[CRV_P2_LEFT] = { CRV_ROW_JOY2, 5, 5 }, [CRV_P2_RIGHT] = { CRV_ROW_JOY2, 2, 2 },
	[CRV_P2_BUTTON1] = { CRV_ROW_KEYS2, 7, 7 }, [CRV_P2_BUTTON2] = { CRV_ROW_JOY2, 7, 7 },
	[CRV_KEY_1] = { CRV_ROW_JOY1, 2, 3 }, [CRV_KEY_2] = { CRV_ROW_KEYS1, 4, 5 },
	[CRV_KEY_3] = { CRV_ROW_KEYS1, 5, 6 }, [CRV_KEY_4] = { CRV_ROW_KEYS1, 3, 5 },
	[CRV_KEY_5] = { CRV_ROW_KEYS1, 3, 6 }, [CRV_KEY_6] = { CRV_ROW_KEYS1, 4, 6 },
	[CRV_KEY_7] = { CRV_ROW_KEYS2, 1, 2 }, [CRV_KEY_8] = { CRV_ROW_KEYS2, 1, 6 },
	[CRV_KEY_9] = { CRV_ROW_KEYS2, 1, 5 }, [CRV_KEY_0] = { CRV_ROW_KEYS2, 1, 4 },
	[CRV_KEY_A] = { CRV_ROW_KEYS1, 0, 4 }, [CRV_KEY_B] = { CRV_ROW_KEYS1, 1, 2 },
	[CRV_KEY_C] = { CRV_ROW_KEYS1, 1, 5 }, [CRV_KEY_D] = { CRV_ROW_KEYS1, 0, 6 },
	[CRV_KEY_E] = { CRV_ROW_KEYS1, 2, 4 }, [CRV_KEY_F] = { CRV_ROW_KEYS1, 0, 1 },
	[CRV_KEY_G] = { CRV_ROW_KEYS1, 0, 2 }, [CRV_KEY_H] = { CRV_ROW_KEYS2, 2, 6 },
	[CRV_KEY_I] = { CRV_ROW_KEYS2, 0, 6 }, [CRV_KEY_J] = { CRV_ROW_KEYS2, 2, 5 },
	[CRV_KEY_K] = { CRV_ROW_KEYS2, 2, 4 }, [CRV_KEY_L] = { CRV_ROW_KEYS2, 2, 3 },
	[CRV_KEY_M] = { CRV_ROW_KEYS2, 3, 6 }, [CRV_KEY_N] = { CRV_ROW_KEYS2, 4, 6 },
	[CRV_KEY_O] = { CRV_ROW_KEYS2, 0, 5 }, [CRV_KEY_P] = { CRV_ROW_KEYS2, 0, 4 },
	[CRV_KEY_Q] = { CRV_ROW_KEYS1, 3, 4 }, [CRV_KEY_R] = { CRV_ROW_KEYS1, 2, 5 },
	[CRV_KEY_S] = { CRV_ROW_KEYS1, 0, 5 }, [CRV_KEY_T] = { CRV_ROW_KEYS1, 2, 6 },
	[CRV_KEY_U] = { CRV_ROW_KEYS2, 0, 1 }, [CRV_KEY_V] = { CRV_ROW_KEYS1, 1, 6 },
	[CRV_KEY_W] = { CRV_ROW_KEYS1, 2, 3 }, [CRV_KEY_X] = { CRV_ROW_KEYS1, 1, 4 },
	[CRV_KEY_Y] = { CRV_ROW_KEYS2, 0, 2 }, [CRV_KEY_Z] = { CRV_ROW_KEYS1, 1, 3 },
	[CRV_KEY_LEFT] = { CRV_ROW_KEYS1, 0, 3 }, [CRV_KEY_SPACE] = { CRV_ROW_JOY2, 2, 3 },
	[CRV_KEY_RETURN] = { CRV_ROW_KEYS2, 0, 3 }, [CRV_KEY_COLON] = { CRV_ROW_KEYS2, 1, 3 },
	[CRV_KEY_SEMICOLON] = { CRV_ROW_KEYS2, 3, 4 }, [CRV_KEY_COMMA] = { CRV_ROW_KEYS2, 3, 5 },
	[CRV_KEY_PERIOD] = { CRV_ROW_KEYS2, 5, 6 }, [CRV_KEY_SLASH] = { CRV_ROW_KEYS2, 4, 5 },
};

// The cartridge as the CPU sees it from $4000 to $BFFF, by its size (MAME's layouts): up to 8 KiB at
// $8000 and again at $A000 (4 KiB only in each upper half, 6 KiB's last 2 KiB in each lower half);
// 10 and 12 KiB the first 8 so and the rest at $4000 (repeated); 16 and 18 KiB the second 8 KiB at
// $8000 and the first at $A000, 18 KiB's last 2 KiB at $4000.
static void crvMapCart(const uint8_t* rom, uint32_t size, uint8_t view[0x8000]) {
	for (uint32_t offset = 0; offset < 0x4000; offset++) {
		uint8_t low = 0xFF, high;
		uint32_t const o = offset & 0x1FFF;
		switch (size) {
		case 0x4800:
			low = rom[0x4000 + (offset & 0x7FF)];
			// fall through
		case 0x4000:
			high = rom[offset ^ 0x2000];
			break;
		case 0x3000:
			low = rom[0x2000 + (offset & 0xFFF)];
			high = rom[o];
			break;
		case 0x2800:
			low = rom[0x2000 + (offset & 0x7FF)];
			high = rom[o];
			break;
		case 0x2000:
			high = rom[o];
			break;
		case 0x1800:
			high = o < 0x1000 ? rom[0x1000 + (o & 0x7FF)] : rom[o & 0xFFF];
			break;
		default:
			high = o < 0x1000 ? 0xFF : rom[o & 0xFFF];
			break;
		}
		view[offset] = low;
		view[0x4000 + offset] = high;
	}
}

bool crvIsCartSize(size_t size) {
	return size == 0x1000 || size == 0x1800 || size == 0x2000 || size == 0x2800 || size == 0x3000 ||
		size == 0x4000 || size == 0x4800;
}

// How far the VDP may fall behind before the frame's interrupt is due, which is all it does by itself but the picture
static void crvVdpPlan(struct Creativision* crv) {
	crv->vdpDue = (int64_t) crvVdpQuiet(crv) * 2000000;
}

// The VDP brought up to the CPU
static __attribute__((noinline)) void crvVdpSync(struct Creativision* crv) {
	struct CrvMachine* m = &crv->m;
	while (m->vdpBehind > 0) {
		uint32_t const clocks = (uint32_t) ((m->vdpBehind + 1999999) / 2000000);
		m->vdpBehind -= (int64_t) (m->vdp.stage == 1 ? crvVdpDots(crv, clocks) : crvVdpStep(crv)) * 2000000;
	}
	crvVdpPlan(crv);
}

// The sound chip's READY, on the PIA's CB1: a change the CB1 edge chosen (CRB bit 1) waits for sets
// its flag.
static void crvReady(struct Creativision* crv, uint8_t ready) {
	struct CrvMachine* m = &crv->m;
	if (ready != m->ready && ready == ((m->crb >> 1) & 1)) {
		m->irqB1 = 1;
	}
	m->ready = ready;
}

static const int16_t crvLevels[16] = {
	8191, 6506, 5168, 4105, 3261, 2590, 2057, 1634, 1298, 1031, 819, 650, 517, 410, 326, 0,
};

// The channels' sum at a step: a channel's level while its wave is high, and while it's low the level
// below zero (bipolar) or nothing (MAME's sound chip)
static inline int32_t crvMix(const struct Creativision* crv, bool const bipolar) {
	const struct Sn76489* psg = &crv->m.psg;
	int32_t sum = 0;
	for (int n = 0; n < 3; n++) {
		if (!(crv->muted >> n & 1)) {
			int32_t const level = crvLevels[psg->tone[n].volume];
			sum += psg->tone[n].output ? level : bipolar ? -level : 0;
		}
	}
	if (!(crv->muted & 8)) {
		int32_t const level = crvLevels[psg->noise.volume];
		sum += psg->noise.output ? level : bipolar ? -level : 0;
	}
	return sum;
}

// The sound chip takes a step every 16 cycles; three make a sample.
static inline void crvSoundStep(struct Creativision* crv) {
	struct CrvMachine* m = &crv->m;
	uint8_t output[4];
	// Each way its own copy of the step and sum, so the usual one runs as fast as it did before the option
	if (crv->mameSound) {
		// MAME's sound chip starts with every period 0 and gives the noise its period only when the noise's
		// register is written, so until then the noise shifts every step: a hiss wherever the keyboard scan
		// turns its volume up and the game hasn't set the noise (BASIC never does).
		if (!m->noiseSet) {
			m->psg.noise.counter = 0;
			m->psg.noise.flip = 0;
		}
		crvPsgClock(&m->psg, output);
		m->sum += crvMix(crv, false);
	} else {
		crvPsgClock(&m->psg, output);
		m->sum += crvMix(crv, true);
	}
	if (++m->summed == CRV_SAMPLE_CYCLES / 16) {
		if (crv->soundFrames < (int) (sizeof(crv->sound) / sizeof(*crv->sound) / 2)) {
			int16_t const sample = (int16_t) (m->sum / m->summed);
			crv->sound[2 * crv->soundFrames] = crv->sound[2 * crv->soundFrames + 1] = sample;
			crv->soundFrames++;
		}
		m->sum = 0;
		m->summed = 0;
	}
}

// A cycle of the machine: the CPU's bus access, the VDP falling behind, the sound chip's READY and step
static inline void crvCycle(struct Creativision* crv) {
	struct CrvMachine* m = &crv->m;
	m->vdpBehind += 10738635;
	if (m->busy && !--m->busy) {
		crvReady(crv, 1);
	}
	if (++m->soundCycles == 16) {
		m->soundCycles = 0;
		crvSoundStep(crv);
	}
}

static void crvPsgTake(struct Creativision* crv, uint8_t data) {
	struct Sn76489* psg = &crv->m.psg;
	// Such a byte's low four bits become the latched channel's volume: the keyboard scan's 0x00 turns it up
	// until the game sets it again, a click
	if (crv->mameSound && !(data & 0x80) && psg->latch.type) {
		data = (uint8_t) (0x90 | psg->latch.channel << 5 | (data & 15));
	}
	crvPsgWrite(psg, data);
	// A byte that leaves the noise's register latched has written it
	crv->m.noiseSet |= psg->latch.channel == 3 && !psg->latch.type;
	// The SN76489A takes 32 of its clock's cycles over a byte, READY low meanwhile
	crv->m.busy = 32;
	crvReady(crv, 0);
}

// Port B's lines when the keyboard is read: each row port A selects (low) pulls down the lines its
// keys join; MAME reads the first line with a key and that key's other line.
static uint8_t crvScan(const struct CrvMachine* m) {
	uint8_t const outA = (uint8_t) ((m->ora & m->ddra) | ~m->ddra);
	uint8_t data = 0xFF;
	for (int row = 0; row < CRV_ROWS; row++) {
		if (outA >> row & 1) {
			continue;
		}
		for (int line = 0; line < 8; line++) {
			uint8_t const keys = m->keys[row][line];
			if (keys) {
				data &= (uint8_t) ~(keys | 1u << line);
				break;
			}
		}
		// A button (Shift and Cnt'l on the keyboard) has a line of its own, whatever else is held
		if (m->keys[row][7]) {
			data &= 0x7F;
		}
	}
	return data;
}

static uint8_t crvPiaRead(struct Creativision* crv, uint16_t address) {
	struct CrvMachine* m = &crv->m;
	switch (address & 3) {
	case 0:
		// The cassette's input reads high with no cassette
		return m->cra & 4 ? (uint8_t) ((m->ora & m->ddra) | ~m->ddra) : m->ddra;
	case 1:
		return m->cra & 0x3F;
	case 2:
		if (m->crb & 4) {
			m->irqB1 = 0;
			return (uint8_t) ((m->orb & m->ddrb) | (crvScan(m) & ~m->ddrb));
		}
		return m->ddrb;
	default:
		return (uint8_t) ((m->crb & 0x3F) | m->irqB1 << 7);
	}
}

// What port B puts out goes to the sound chip (MAME's wiring: each write of the port or its
// direction).
static void crvPiaWrite(struct Creativision* crv, uint16_t address, uint8_t value) {
	struct CrvMachine* m = &crv->m;
	switch (address & 3) {
	case 0:
		if (m->cra & 4) {
			m->ora = value;
		} else {
			m->ddra = value;
		}
		break;
	case 1:
		m->cra = value & 0x3F;
		break;
	case 2:
		if (m->crb & 4) {
			m->orb = value;
			crvPsgTake(crv, m->orb & m->ddrb);
		} else if (m->ddrb != value) {
			m->ddrb = value;
			crvPsgTake(crv, m->orb & m->ddrb);
		}
		break;
	default:
		m->crb = value & 0x3F;
		break;
	}
}

static uint8_t crvRead(struct Creativision* crv, uint16_t address) {
	struct CrvMachine* m = &crv->m;
	crvCycle(crv);
	uint8_t value;
	switch (address >> 12) {
	case 0x0:
		value = m->ram[address & 0x3FF];
		break;
	case 0x1:
		value = crvPiaRead(crv, address);
		break;
	case 0x2:
		value = address & 1 ? crvVdpStatus(crv) : crvVdpDataRead(crv);
		break;
	case 0x4: case 0x5: case 0x6: case 0x7: case 0x8: case 0x9: case 0xA: case 0xB:
		value = crv->view[address - 0x4000];
		break;
	case 0xF:
		value = address >= 0xF800 ? crv->bios[address & 0x7FF] : m->bus;
		break;
	default:
		value = m->bus;
		break;
	}
	m->bus = value;
	return value;
}

static void crvWrite(struct Creativision* crv, uint16_t address, uint8_t value) {
	struct CrvMachine* m = &crv->m;
	crvCycle(crv);
	m->bus = value;
	switch (address >> 12) {
	case 0x0:
		m->ram[address & 0x3FF] = value;
		break;
	case 0x1:
		crvPiaWrite(crv, address, value);
		break;
	case 0x3:
		if (address & 1) {
			crvVdpControl(crv, value);
		} else {
			crvVdpDataWrite(crv, value);
		}
		break;
	default:
		break;
	}
}

void crvReset(struct Creativision* crv) {
	struct CrvMachine* m = &crv->m;
	uint8_t vram[sizeof(m->vdp.vram)];
	memcpy(vram, m->vdp.vram, sizeof(vram));
	memset(m, 0, sizeof(*m));
	memcpy(m->vdp.vram, vram, sizeof(vram));
	m->vdp.lines = crv->pal ? TMS9918_LINES_PAL : TMS9918_LINES_NTSC;
	crvVdpPower(crv);
	// The VDP starts where MAME's does, so games see its frame flag on the same cycle as there: MAME
	// begins at the start of vertical blank and raises the flag partway into the second line below the
	// picture. In the shared chip's count (0 the first line shown, the flag as line 192 begins) that is
	// line 203 and 75.6 of the VDP's clocks late, found from where MAME's flag falls in its traces.
	m->vdp.io.vcounter = 203;
	m->vdpBehind = -(int64_t) (75.6 * 2000000);
	crvPsgPower(&m->psg);
	m->ready = 1;
	m->cpu.p = FLAG_U | FLAG_I;
	crvCpuReset(crv, &m->cpu);
}

bool crvLoad(struct Creativision* crv, const uint8_t* bios, const uint8_t* rom, size_t size, bool pal) {
	if (!crvIsCartSize(size)) {
		return false;
	}
	memset(crv, 0, sizeof(*crv));
	memcpy(crv->bios, bios, CRV_BIOS_SIZE);
	memcpy(crv->rom, rom, size);
	crv->romSize = (uint32_t) size;
	crvMapCart(crv->rom, crv->romSize, crv->view);
	crv->pal = pal;
	// "Creativision Basic", in BASIC's own codes for letters
	static const uint8_t title[] = {
		0xE3, 0xF2, 0xE5, 0xE1, 0xF4, 0xE9, 0xF6, 0xE9, 0xF3, 0xE9, 0xEF, 0xEE, 0xC0, 0xE2, 0xE1, 0xF3, 0xE9, 0xE3,
	};
	for (size_t i = 0; !crv->basic && i + sizeof(title) <= size; i++) {
		crv->basic = !memcmp(rom + i, title, sizeof(title));
	}
	crvReset(crv);
	return true;
}

unsigned crvTypedLine(const struct Creativision* crv) {
	// BASIC keeps the video RAM address of the line's first character at $DA, and the characters typed so far at $D3
	enum { TYPED = 0xD3, LINE = 0xDA, COLUMNS = 32, ROWS = 24 };
	if (!crv->basic) {
		return 0;
	}
	const uint8_t* const ram = crv->m.ram;
	unsigned const names = (unsigned) crv->m.vdp.background.io.nameTableAddress << 10;
	unsigned const first = (ram[LINE] | (unsigned) ram[LINE + 1] << 8) & 0x3FFF;
	if (first < names || first >= names + COLUMNS * ROWS) {
		return 0;
	}
	// (A line that goes on past the last row scrolls the screen, and its address stays)
	unsigned const row = (first + ram[TYPED] - names) / COLUMNS;
	return CRV_BORDER + ((row < ROWS ? row : ROWS - 1) + 1) * 8;
}

void crvRunFrame(struct Creativision* crv, const bool held[CRV_INPUTS]) {
	struct CrvMachine* m = &crv->m;
	memset(m->keys, 0, sizeof(m->keys));
	for (int i = 0; i < CRV_RESET; i++) {
		if (held[i]) {
			m->keys[crvKeys[i].row][crvKeys[i].line] |= (uint8_t) (1u << crvKeys[i].bit);
		}
	}
	if (held[CRV_RESET] && !m->resetHeld) {
		m->cpu.nmi = true;
	}
	m->resetHeld = held[CRV_RESET];
	crv->soundFrames = 0;
	m->frameDone = 0;
	crvVdpPlan(crv);
	while (!m->frameDone) {
		crvCpuStep(crv, &m->cpu);
		if (m->vdpBehind > crv->vdpDue) {
			crvVdpSync(crv);
		}
	}
	for (int y = 0; y < CRV_HEIGHT; y++) {
		memcpy(crv->picture + y * CRV_WIDTH, crv->canvas + y * TMS9918_DOTS + TMS9918_LEFT - CRV_BORDER, CRV_WIDTH);
	}
}

size_t crvStateSize(void) {
	return sizeof(struct CrvMachine);
}

void crvSave(const struct Creativision* crv, void* out) {
	memcpy(out, &crv->m, sizeof(crv->m));
}

static int64_t crvWithin(int64_t value, int64_t low, int64_t high) {
	return value < low ? low : value > high ? high : value;
}

// The rest of a loaded state, the same way: the PIA's flags and READY 0 or 1, the sound chip's busy
// time and the counts to a sound step and a sample within theirs, with what two steps can sum to, and
// the VDP no further behind the CPU than its longest step (a line), so a frame always ends. And the
// sprites of the line being drawn, which the VDP's Loaded leaves: where the VDP puts them (X less 32
// with the early clock, Y less 256 from $E0 up, a line down) and their colours 0 to 15.
static __attribute__((cold)) void crvMachineLoaded(struct Creativision* crv) {
	struct CrvMachine* m = &crv->m;
	m->cra &= 0x3F;
	m->crb &= 0x3F;
	m->irqB1 = m->irqB1 != 0;
	m->ready = m->ready != 0;
	m->noiseSet = m->noiseSet != 0;
	m->busy = (int32_t) crvWithin(m->busy, 0, 32);
	m->vdpBehind = crvWithin(m->vdpBehind, -684 * (int64_t) 2000000, 0);
	m->soundCycles &= 15;
	if (m->summed < 0 || m->summed >= CRV_SAMPLE_CYCLES / 16) {
		m->summed = 0;
	}
	m->sum = (int32_t) crvWithin(m->sum, -2 * 4 * crvLevels[0], 2 * 4 * crvLevels[0]);
	for (int n = 0; n < 4; n++) {
		m->vdp.sprite.objects[n].x = (int32_t) crvWithin(m->vdp.sprite.objects[n].x, -32, 255);
		m->vdp.sprite.objects[n].y = (int32_t) crvWithin(m->vdp.sprite.objects[n].y, -31, 0xd0);
		m->vdp.sprite.objects[n].color &= 15;
	}
}

// A state of the other region's machine isn't loaded: its frames are another length
bool crvLoadState(struct Creativision* crv, const void* in, size_t size) {
	if (size < sizeof(crv->m)) {
		return false;
	}
	uint16_t lines;
	memcpy(&lines, (const uint8_t*) in + offsetof(struct CrvMachine, vdp) + offsetof(struct Tms9918, lines), sizeof(lines));
	if (lines != crv->m.vdp.lines) {
		return false;
	}
	memcpy(&crv->m, in, sizeof(crv->m));
	// A state from a file or a netplay host may hold anything: Arqulators' CPU, sound chip and VDP each
	// bring theirs into range (no change to one this core saved)
	crvCpuLoaded(&crv->m.cpu);
	crvPsgLoaded(&crv->m.psg);
	crvVdpLoaded(crv);
	crvMachineLoaded(crv);
	return true;
}

// The TMS9918A's colours, as ares has them
uint32_t crvColor(unsigned index) {
	static const uint32_t colors[16] = {
		0x000000, 0x000000, 0x21c842, 0x5edc78, 0x5455ed, 0x7d76fc, 0xd4524d, 0x42ebf5,
		0xfc5554, 0xff7978, 0xd4c154, 0xe6ce80, 0x21b03b, 0xc95bba, 0xcccccc, 0xffffff,
	};
	return colors[index & 15];
}

#include "crvchips.inc"
const size_t crvChipCount = sizeof(crvChipList) / sizeof(*crvChipList);
