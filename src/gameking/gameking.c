/* Copyright (c) AJR, Peter Trauner and the MAME team
 * Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 * The ST2204's registers, timers, interrupts and DMA follow MAME's st2204.cpp and st2xxx.cpp (BSD-3-Clause), the
 * console its gameking.cpp. */
#include "gameking.h"

#include <stdlib.h>
#include <string.h>

#define M (gk->m)

enum { OSCX = 32768 };
enum { IRQ_DAC = 0x002, IRQ_TIMER0 = 0x004, IRQ_TIMER1 = 0x008, IRQ_PORT_A = 0x010, IRQ_BASE = 0x020, IRQ_LCD = 0x040, IRQ_ALL = 0xf7f };
enum { RAM_START = 0x80, RAM_END = 0x2880 };
// The LCD's registers from $40, in M.lcd
enum { LVPW = 2, LXMAX, LYMAX, LPAN, LCTR = 7, LCKR, LFRA, LAC, LPWM };
static const uint16_t baseDivider[5] = { 16384, 4096, 512, 128, 16 };

static void irqUpdate(struct GameKing* gk) {
	gk->cpu.irq = (M.ireq & M.iena) != 0;
}

static void irqRaise(struct GameKing* gk, uint16_t bits) {
	M.ireq |= bits;
	irqUpdate(gk);
}

static uint64_t baseTime(struct GameKing* gk, int n) {
	return M.baseStart[n] + (uint64_t) M.baseCount[n] * baseDivider[n] * gk->clock / OSCX;
}

static void nextFind(struct GameKing* gk) {
	uint64_t next = UINT64_MAX;
	uint64_t const at[4] = { M.timer[0], M.timer[1], M.psgNext, M.lcdNext };
	for (int i = 0; i < 4; i++) {
		next = at[i] && at[i] < next ? at[i] : next;
	}
	for (int n = 0; n < 5; n++) {
		if (M.baseEnable >> n & 1) {
			uint64_t const t = baseTime(gk, n);
			next = t < next ? t : next;
		}
	}
	gk->next = next;
}

// The timers' clock from the prescaler: the system clock over 65536, 32768, 8192, 2048, 256, 32, 8 or 2
static uint32_t timerDivider(uint8_t mode) {
	static const uint32_t dividers[8] = { 0x10000, 0x8000, 0x2000, 0x800, 0x100, 0x20, 8, 2 };
	return dividers[mode & 7];
}

static bool prescalerRuns(const struct GameKing* gk) {
	return (M.prs & 0x60) == 0x40;
}

static uint32_t prescaler(const struct GameKing* gk) {
	return (uint32_t) (M.prescalerBase + (prescalerRuns(gk) ? M.now - M.prescalerStarted : 0)) & 0xffff;
}

static bool timerOn(const struct GameKing* gk, int t) {
	return t ? !(M.tmode[1] & 8) : (M.tmode[0] & 0x20) != 0;
}

static void timerStart(struct GameKing* gk, int t) {
	uint32_t const div = timerDivider(M.tmode[t]);
	M.timer[t] = M.now + (uint64_t) (255 - M.tcount[t]) * div + div - (prescaler(gk) & (div - 1));
}

static void timerFromCrystal(struct GameKing* gk) {
	uint32_t const div = 256 >> (M.tmode[1] & 3);
	M.timer[1] = M.now + (uint64_t) (256 - M.tcount[1]) * div * gk->clock / OSCX;
}

static uint8_t timerCount(const struct GameKing* gk, int t) {
	if (!M.timer[t]) {
		return M.tcount[t];
	}
	uint64_t const left = M.timer[t] > M.now ? M.timer[t] - M.now : 0;
	uint64_t const div = t && (M.tmode[1] & 8) ? (uint64_t) (256 >> (M.tmode[1] & 3)) * gk->clock / OSCX : timerDivider(M.tmode[t]);
	return (uint8_t) (255 - left / div);
}

static void timersStop(struct GameKing* gk) {
	for (int t = 0; t < 2; t++) {
		if (M.timer[t] && !(t && (M.tmode[1] & 8))) {
			M.tcount[t] = timerCount(gk, t);
			M.timer[t] = 0;
		}
	}
}

static void timersStart(struct GameKing* gk) {
	for (int t = 0; t < 2; t++) {
		if (timerOn(gk, t)) {
			timerStart(gk, t);
		}
	}
}

static void timerMode(struct GameKing* gk, int t, uint8_t data) {
	uint8_t const used = t ? 0x0f : 0x27, old = M.tmode[t];
	uint8_t const count = timerCount(gk, t);
	M.tmode[t] = data & (t ? 0x1f : 0x37);
	if (!((data ^ old) & used)) {
		return;
	}
	M.tcount[t] = count;
	M.timer[t] = 0;
	if (timerOn(gk, t)) {
		if (prescalerRuns(gk)) {
			timerStart(gk, t);
		}
	} else if (t && (M.tmode[1] & 7) < 3) {
		timerFromCrystal(gk);
	}
}

static void prescalerWrite(struct GameKing* gk, uint8_t data) {
	bool const was = prescalerRuns(gk);
	if (data & 0x80) {
		timersStop(gk);
		M.prescalerBase = 0;
		M.prescalerStarted = M.now;
		if (was) {
			timersStart(gk);
		}
	}
	data &= 0x60;
	bool const now = data == 0x40;
	if (now && !was) {
		M.prs = data;
		M.prescalerStarted = M.now;
		timersStart(gk);
	} else if (!now && was) {
		timersStop(gk);
		M.prescalerBase = prescaler(gk);
	}
	M.prs = data;
}

// The DAC's sample clock, or channel 1's period
static void psgReload(struct GameKing* gk) {
	uint32_t count;
	if (M.psgc & 1) {
		count = (uint32_t) (0x40 - (M.psg[1] >> 6 & 0x3f)) * (0x40 - (M.psg[1] & 0x3f)) * 64;
	} else if ((M.psgc & 0x0d) == 0x04) {
		count = 0x1000 - M.psg[1];
	} else {
		M.psgNext = 0;
		return;
	}
	uint64_t cycles;
	switch (M.psgc & 0x70) {
	case 0x40: cycles = count; break;
	case 0x70: cycles = (uint64_t) count * gk->clock / OSCX; break;
	default: cycles = (uint64_t) count << ((M.psgc >> 4 & 3) + 1);
	}
	M.psgNext = M.now + cycles;
}

static void lcdPeriod(struct GameKing* gk) {
	if (M.lcd[LCTR] & 0x80) {
		M.lcdPeriod = 0;
		M.lcdNext = 0;
		return;
	}
	uint32_t const dots = ((uint32_t) (M.lcd[LXMAX] + M.lcd[LFRA]) * 2 + 3) * 8 * (M.lcd[LYMAX] ? M.lcd[LYMAX] : 256);
	uint32_t const div = (M.lcd[LCKR] & 0x10 ? M.lcd[LCKR] & 0x0f : M.lcd[LCKR] >> 2 & 3) * 2;
	M.lcdPeriod = dots * (div ? div : 1);
	M.lcdNext = M.now + M.lcdPeriod;
}

static void events(struct GameKing* gk) {
	for (int t = 0; t < 2; t++) {
		while (M.timer[t] && M.timer[t] <= M.now) {
			irqRaise(gk, t ? IRQ_TIMER1 : IRQ_TIMER0);
			// Bit 4 reloads
			M.tcount[t] = M.tmode[t] & 0x10 ? M.tload[t] : 0;
			uint64_t const div = t && (M.tmode[1] & 8) ? (uint64_t) (256 >> (M.tmode[1] & 3)) * gk->clock / OSCX : timerDivider(M.tmode[t]);
			M.timer[t] += (256 - M.tcount[t]) * div;
		}
	}
	if (M.psgNext && M.psgNext <= M.now) {
		uint64_t const late = M.now - M.psgNext;
		irqRaise(gk, IRQ_DAC);
		psgReload(gk);
		if (M.psgNext) {
			M.psgNext = M.psgNext - late > M.now ? M.psgNext - late : M.now + 1;
		}
	}
	if (M.lcdNext && M.lcdNext <= M.now) {
		irqRaise(gk, IRQ_LCD);
		while (M.lcdNext <= M.now) {
			M.lcdNext += M.lcdPeriod;
		}
	}
	for (int n = 0; n < 5; n++) {
		while ((M.baseEnable >> n & 1) && baseTime(gk, n) <= M.now) {
			// Only from none waiting to one does the interrupt come again
			if (!M.baseStatus) {
				irqRaise(gk, IRQ_BASE);
			}
			M.baseStatus |= (uint8_t) (1 << n);
			M.baseCount[n]++;
		}
	}
	nextFind(gk);
}

// The chip's 26-bit data bus: its ROM, and outside it the cartridge and the GameKing 3's RAM
static uint8_t busRead(struct GameKing* gk, uint32_t a) {
	if (a < GK_BIOS_SIZE) {
		return gk->bios[a];
	}
	if (a - 0x400000 < gk->romSize) {
		return gk->rom[a - 0x400000];
	}
	if (gk->three && a - 0x800000 < sizeof(M.work)) {
		return M.work[a - 0x800000];
	}
	if (gk->trace) {
		gk->trace(gk, false, a, 0);
	}
	return 0;
}

// The GameKing 3's cartridges are flash its BIOS can rewrite from a PC over a cable, which isn't here; no game saves on
// one
static void busWrite(struct GameKing* gk, uint32_t a, uint8_t data) {
	if (gk->three && a - 0x800000 < sizeof(M.work)) {
		M.work[a - 0x800000] = data;
	} else if (gk->trace) {
		gk->trace(gk, true, a, data);
	}
}

static uint32_t mapped(const struct GameKing* gk, uint16_t a) {
	if (a & 0x8000) {
		return (uint32_t) M.drr << 15 | (a & 0x7fff);
	}
	uint16_t const bank = gk->cpu.serving && (M.sys & 2) ? M.irr : M.prr;
	return (uint32_t) (bank ^ 1) << 14 | (a & 0x3fff);
}

static uint8_t portRead(struct GameKing* gk, int n) {
	uint8_t pins = 0xff;
	switch (n) {
	case 0: pins = (uint8_t) (~M.buttons | 0xfc); break;
	case 1: pins = (uint8_t) (~M.buttons | 0x03); break;
	case 6: pins = 6; break;
	}
	uint8_t const in = (uint8_t) (~M.portControl[n] | (M.portOut[n] & ~M.portSelect[n]));
	return (uint8_t) ((M.portOut[n] & ~in) | (pins & in));
}

static uint8_t registerRead(struct GameKing* gk, uint8_t a) {
	switch (a) {
	case 0x00: case 0x01: case 0x02: case 0x03: case 0x04: return portRead(gk, a);
	case 0x05: return M.portSelect[2];
	case 0x08: case 0x09: case 0x0a: case 0x0b: case 0x0c: return M.portControl[a - 8];
	case 0x0d: case 0x0e: return M.portFunction[a - 0x0d];
	case 0x0f: return M.pmcr;
	case 0x10: case 0x12: return (uint8_t) M.psg[a >> 1 & 1];
	case 0x11: case 0x13: return (uint8_t) (M.psg[a >> 1 & 1] >> 8 | 0xf0);
	case 0x14: return M.dac;
	case 0x16: return M.psgc | 0x80;
	case 0x17: return M.vol;
	case 0x20: return M.baseEnable;
	case 0x21: return M.baseStatus;
	case 0x23: return (uint8_t) prescaler(gk);
	case 0x24: case 0x26: return M.tmode[a >> 1 & 1];
	case 0x25: case 0x27: return timerCount(gk, a >> 1 & 1);
	case 0x28: return (uint8_t) M.dms;
	case 0x29: return M.dms >> 8;
	case 0x2a: return (uint8_t) M.dmd;
	case 0x2b: return M.dmd >> 8;
	case 0x30: return M.sys | 1;
	case 0x31: return (uint8_t) M.irr;
	case 0x32: return (uint8_t) M.prr;
	case 0x33: return M.prr >> 8;
	case 0x34: return (uint8_t) M.drr;
	case 0x35: return M.drr >> 8;
	case 0x36: return (uint8_t) M.dmr;
	case 0x37: return M.dmr >> 8;
	case 0x38: return M.misc;
	case 0x3c: return (uint8_t) M.ireq;
	case 0x3d: return M.ireq >> 8;
	case 0x3e: return (uint8_t) M.iena;
	case 0x3f: return M.iena >> 8;
	case 0x43: case 0x44: case 0x45: case 0x47: return M.lcd[a - 0x40];
	case 0x4a: return M.lcd[LAC] | 0xe0;
	case 0x4b: return M.lcd[LPWM];
	case 0x4c: return portRead(gk, 6);
	case 0x4e: return M.portControl[6];
	case 0x52: case 0x53: case 0x60: case 0x62: case 0x63: case 0x66: case 0x67: return M.serial[a - 0x50];
	case 0x54: return 0xa8;
	case 0x61: return 0x81;
	default: return 0;
	}
}

static uint8_t gkRead(void* context, uint16_t a);
static void gkWrite(void* context, uint16_t a, uint8_t data);

// Two cycles a byte with the CPU held
static void dma(struct GameKing* gk, uint8_t low) {
	uint32_t const count = (low | (uint32_t) (M.dcnth & 0x0f) << 8) + 1;
	for (uint32_t i = 0; i < count; i++) {
		uint8_t const v = M.dms & 0x8000 ? busRead(gk, (uint32_t) M.dmr << 15 | (M.dms & 0x7fff)) : gkRead(gk, M.dms);
		// Not one that would start another
		if (M.dmd != 0x2c) {
			gkWrite(gk, M.dmd, v);
		}
		if (M.dms++ == 0xffff) {
			M.dms = 0x8000;
			M.dmr = (M.dmr + 1) & 0x7ff;
		}
		M.dmd += !(M.dcnth & 0x10);
	}
	M.now += 2 * count;
}

static void low(uint16_t* r, uint8_t data) {
	*r = (uint16_t) ((*r & 0xff00) | data);
}

static void high(uint16_t* r, uint8_t data, uint16_t mask) {
	*r = (uint16_t) (((*r & 0xff) | data << 8) & mask);
}

static void registerWrite(struct GameKing* gk, uint8_t a, uint8_t data) {
	switch (a) {
	case 0x00: case 0x01: case 0x02: case 0x03: case 0x04: M.portOut[a] = data; break;
	case 0x05: M.portSelect[2] = data; break;
	case 0x08: case 0x09: case 0x0a: case 0x0b: case 0x0c: M.portControl[a - 8] = data; break;
	case 0x0d: case 0x0e: M.portFunction[a - 0x0d] = data; break;
	case 0x0f: M.pmcr = data; break;
	case 0x10: case 0x12: low(&M.psg[a >> 1 & 1], data); break;
	case 0x11: case 0x13: high(&M.psg[a >> 1 & 1], data, 0xfff); break;
	case 0x14: M.dac = data; break;
	case 0x16:
		M.psgc = data & 0x7f;
		if (!M.psgNext) {
			psgReload(gk);
		}
		break;
	case 0x17: M.vol = data; break;
	case 0x20:
		for (int n = 0; n < 5; n++) {
			if ((data & ~M.baseEnable) >> n & 1) {
				M.baseStart[n] = M.now;
				M.baseCount[n] = 1;
			}
		}
		M.baseEnable = data & 0x1f;
		break;
	case 0x21: M.baseStatus = data & 0x80 ? 0 : M.baseStatus; break;
	case 0x23: prescalerWrite(gk, data); break;
	case 0x24: timerMode(gk, 0, data); break;
	case 0x26: timerMode(gk, 1, data); break;
	case 0x25: case 0x27: {
		int const t = a >> 1 & 1;
		M.tload[t] = data;
		// Timer 0 takes the count at once
		if (!t || !M.timer[1]) {
			M.tcount[t] = data;
		}
		if (!t && timerOn(gk, 0) && prescalerRuns(gk)) {
			timerStart(gk, 0);
		}
		break;
	}
	case 0x28: low(&M.dms, data); break;
	case 0x29: high(&M.dms, data, 0xffff); break;
	case 0x2a: low(&M.dmd, data); break;
	case 0x2b: high(&M.dmd, data, 0xffff); break;
	case 0x2c: dma(gk, data); break;
	case 0x2d: M.dcnth = data & 0x1f; break;
	case 0x30: M.sys = data & 0xfe; break;
	case 0x31: low(&M.irr, data); break;
	case 0x32: low(&M.prr, data); break;
	case 0x33: high(&M.prr, data, 0xfff); break;
	case 0x34: low(&M.drr, data); break;
	case 0x35: high(&M.drr, data, 0x7ff); break;
	case 0x36: low(&M.dmr, data); break;
	case 0x37: high(&M.dmr, data, 0x7ff); break;
	case 0x38: M.misc = data & 0x1f; break;
	case 0x3c: M.ireq &= data | 0xff00; irqUpdate(gk); break;
	case 0x3d: M.ireq &= (uint16_t) (data << 8 | 0xff); irqUpdate(gk); break;
	case 0x3e: low(&M.iena, data); M.iena &= IRQ_ALL; irqUpdate(gk); break;
	case 0x3f: high(&M.iena, data, IRQ_ALL); irqUpdate(gk); break;
	case 0x40: low(&M.lssa, data); break;
	case 0x41: high(&M.lssa, data, 0xffff); break;
	case 0x42: case 0x45: case 0x4a: case 0x4b: M.lcd[a - 0x40] = data; break;
	case 0x43: case 0x44: case 0x47: case 0x48: case 0x49:
		if (M.lcd[a - 0x40] != data) {
			M.lcd[a - 0x40] = data;
			lcdPeriod(gk);
		}
		break;
	case 0x4c: M.portOut[6] = data; break;
	case 0x4e: M.portControl[6] = data; break;
	default:
		if (a >= 0x50 && a < 0x68) {
			M.serial[a - 0x50] = data;
		}
	}
	nextFind(gk);
}

static uint8_t gkRead(void* context, uint16_t a) {
	struct GameKing* gk = context;
	if (a >= 0x4000) {
		return busRead(gk, mapped(gk, a));
	}
	if (a >= RAM_START) {
		return a < RAM_END ? M.ram[a - RAM_START] : 0;
	}
	uint8_t const v = registerRead(gk, (uint8_t) a);
	if (gk->trace) {
		gk->trace(gk, false, a, v);
	}
	return v;
}

static void gkWrite(void* context, uint16_t a, uint8_t data) {
	struct GameKing* gk = context;
	if (a >= 0x4000) {
		busWrite(gk, mapped(gk, a), data);
	} else if (a >= RAM_START) {
		if (a < RAM_END) {
			M.ram[a - RAM_START] = data;
		}
	} else {
		if (gk->trace) {
			gk->trace(gk, true, a, data);
		}
		registerWrite(gk, (uint8_t) a, data);
	}
}

// Each source has its own vector, down from $7FF8; BRK's is $7FFE. The high byte's fetch acknowledges it.
static uint8_t gkVector(void* context, uint16_t a) {
	struct GameKing* gk = context;
	uint16_t const on = M.ireq & M.iena;
	// The high byte of sources comes first
	uint16_t const from = on & 0xff00 ? on & 0xff00 : on;
	if (a == 0xfffe) {
		// The stacked B flag tells BRK
		bool const brk = M.ram[(0x100 | (uint8_t) (gk->cpu.s + 1)) - RAM_START] & 0x10;
		M.level = brk || !from ? 0xff : (uint8_t) __builtin_ctz(from);
	}
	if (M.level != 0xff) {
		a = (uint16_t) (a - ((M.level + 3) << 1));
		if (a & 1) {
			M.ireq &= (uint16_t) ~(1u << M.level);
			irqUpdate(gk);
		}
	}
	return busRead(gk, mapped(gk, a & 0x7fff));
}

// The DAC's level over each sample
static void soundTo(struct GameKing* gk, int cycles) {
	int const level = M.psgc & 1 ? (int8_t) M.dac : 0;
	while (cycles > 0) {
		int const left = GK_SOUND_DIVIDER - M.dacCycles, n = cycles < left ? cycles : left;
		M.dacSum += level * n;
		M.dacCycles += n;
		cycles -= n;
		if (M.dacCycles == GK_SOUND_DIVIDER) {
			if (gk->soundFrames < (int) (sizeof(gk->sound) / sizeof(*gk->sound))) {
				gk->sound[gk->soundFrames++] = (int16_t) (M.dacSum * 128 / GK_SOUND_DIVIDER);
			}
			M.dacSum = M.dacCycles = 0;
		}
	}
}

static void draw(struct GameKing* gk) {
	int const width = gk->three ? 160 : GK_WIDTH, height = gk->three ? 80 : GK_HEIGHT;
	if (M.lssa < RAM_START || (M.lcd[LCTR] & 0x80)) {
		memset(gk->picture, 0, sizeof(gk->picture));
		return;
	}
	for (int y = 0; y < height; y++) {
		uint8_t* out = gk->picture + (gk->three ? y : height - 1 - y) * width;
		for (int x = 0; x < width; x++) {
			uint32_t const a = (uint32_t) M.lssa + (uint32_t) (y * width + x) / 4;
			uint8_t const v = a < RAM_END ? M.ram[a - RAM_START] : 0;
			out[x] = v >> (6 - 2 * (x & 3)) & 3;
		}
	}
}

static void cpuFromMachine(struct GameKing* gk) {
	struct W65c02* c = &gk->cpu;
	memset(c, 0, sizeof(*c));
	c->pc = M.pc;
	c->a = M.a;
	c->x = M.x;
	c->y = M.y;
	c->s = M.s;
	c->p = M.p;
	c->waiting = M.waiting;
	c->stopped = M.stopped;
	c->serving = M.serving;
	c->read = gkRead;
	c->write = gkWrite;
	c->readVector = gkVector;
	c->context = gk;
	irqUpdate(gk);
	nextFind(gk);
}

static void machineFromCpu(struct GameKing* gk) {
	const struct W65c02* c = &gk->cpu;
	M.pc = c->pc;
	M.a = c->a;
	M.x = c->x;
	M.y = c->y;
	M.s = c->s;
	M.p = c->p;
	M.waiting = c->waiting;
	M.stopped = c->stopped;
	M.serving = c->serving;
}

int gkCartridge(const uint8_t* rom, size_t size) {
	static const char maker[] = "GZ Daidaixing Tec.Electronics Co.,ltd";
	return size < 0x8000 || memcmp(rom + 0x1a, maker, sizeof(maker) - 1) ? 0 : rom[0x41] == 2 ? 3 : 1;
}

// One of the LCD's rows as wide as the picture: its dots, and between them the mean of those on each side. A stored row is
// two of the LCD's: its odd dots, then its even ones
static void gkRow(const struct GameKing* gk, int r, uint8_t out[GK3_WIDTH]) {
	static const uint8_t light[4] = { 0, 127, 191, 255 };
	const uint8_t* const dots = gk->picture + (r >> 1) * GK3_WIDTH;
	for (int x = ~r & 1; x < GK3_WIDTH; x += 2) {
		out[x] = light[dots[x]];
	}
	for (int x = r & 1; x < GK3_WIDTH; x += 2) {
		out[x] = (uint8_t) ((out[x ? x - 1 : 1] + out[x < GK3_WIDTH - 1 ? x + 1 : x - 1]) / 2);
	}
}

void gkColors(const struct GameKing* gk, uint16_t* out) {
	// Green, red, blue by the row; a pixel's are the nearest of the dots in it and the rows above and below
	static const uint8_t channel[3] = { 1, 0, 2 };
	uint8_t rows[3][GK3_WIDTH];
	memset(rows, 0, sizeof(rows));
	gkRow(gk, 0, rows[channel[0]]);
	for (int y = 0; y < GK3_HEIGHT; y++) {
		if (y + 1 < GK3_HEIGHT) {
			gkRow(gk, y + 1, rows[channel[(y + 1) % 3]]);
		} else {
			memset(rows[channel[(y + 1) % 3]], 0, GK3_WIDTH);
		}
		for (int x = 0; x < GK3_WIDTH; x++) {
			out[x] = (uint16_t) ((rows[0][x] >> 3) << 11 | (rows[1][x] >> 2) << 5 | rows[2][x] >> 3);
		}
		out += GK3_WIDTH;
	}
}

bool gkLoad(struct GameKing* gk, bool three, const uint8_t* bios, const uint8_t* rom, size_t size) {
	gkUnload(gk);
	if (!bios || size > GK_CART_MOST) {
		return false;
	}
	if (size) {
		gk->rom = malloc(size);
		if (!gk->rom) {
			return false;
		}
		memcpy(gk->rom, rom, size);
	}
	gk->romSize = (uint32_t) size;
	gk->three = three;
	gk->clock = three ? GK3_CLOCK : GK_CLOCK;
	memcpy(gk->bios, bios, GK_BIOS_SIZE);
	gkReset(gk);
	return true;
}

void gkUnload(struct GameKing* gk) {
	free(gk->rom);
	gk->rom = NULL;
	gk->romSize = 0;
}

void gkReset(struct GameKing* gk) {
	memset(&gk->m, 0, sizeof(gk->m));
	memset(M.portOut, 0xff, sizeof(M.portOut));
	memset(M.portSelect, 0xff, sizeof(M.portSelect));
	M.pmcr = 0x80;
	M.lcd[LCTR] = 0x80;
	M.level = 0xff;
	cpuFromMachine(gk);
	w65c02Reset(&gk->cpu);
	gk->cpu.pc = (uint16_t) (busRead(gk, 0x7ffc) | busRead(gk, 0x7ffd) << 8);
	machineFromCpu(gk);
}

void gkRunFrame(struct GameKing* gk, uint8_t buttons) {
	cpuFromMachine(gk);
	gk->soundFrames = 0;
	if (buttons != M.buttons) {
		if ((buttons ^ M.buttons) & 3) {
			irqRaise(gk, IRQ_PORT_A);
		}
		M.buttons = buttons;
	}
	uint64_t const length = gk->clock / 60, end = (M.now / length + 1) * length;
	while (M.now < end) {
		uint64_t const before = M.now;
		if ((gk->cpu.waiting || gk->cpu.stopped) && !gk->cpu.irq) {
			M.now = gk->next < end ? (gk->next > M.now ? gk->next : M.now + 1) : end;
			soundTo(gk, (int) (M.now - before));
		} else {
			M.now += (uint64_t) w65c02Step(&gk->cpu);
			soundTo(gk, (int) (M.now - before));
		}
		if (M.now >= gk->next) {
			events(gk);
		}
	}
	draw(gk);
	machineFromCpu(gk);
}

size_t gkStateSize(void) {
	return sizeof(struct GkMachine);
}

void gkSave(const struct GameKing* gk, void* out) {
	memcpy(out, &gk->m, sizeof(gk->m));
}

// A state from a file or a netplay host may hold anything: what is waited for is brought into the range the machine
// gives it, so the state can't hold the machine up for good; a state this core saved stays as it was.
static __attribute__((cold)) void machineLoaded(struct GameKing* gk) {
	// The furthest off any event is, in cycles
	enum { FURTHEST = 1 << 27 };
	M.now &= UINT64_MAX >> 2;
	uint64_t* const at[4] = { &M.timer[0], &M.timer[1], &M.psgNext, &M.lcdNext };
	for (int i = 0; i < 4; i++) {
		if (*at[i] && (*at[i] <= M.now || *at[i] > M.now + FURTHEST)) {
			*at[i] = M.now + 1;
		}
	}
	if (!M.lcdPeriod || M.lcdPeriod > FURTHEST) {
		M.lcdPeriod = 0;
		M.lcdNext = 0;
	}
	M.prescalerStarted = M.prescalerStarted < M.now ? M.prescalerStarted : M.now;
	M.baseEnable &= 0x1f;
	for (int n = 0; n < 5; n++) {
		uint64_t const t = M.baseStart[n] <= M.now ? baseTime(gk, n) : 0;
		if ((M.baseEnable >> n & 1) && (t <= M.now || t > M.now + FURTHEST)) {
			M.baseStart[n] = M.now;
			M.baseCount[n] = 1;
		}
	}
	M.waiting = M.waiting != 0;
	M.stopped = M.stopped != 0;
	M.serving = M.serving != 0;
	M.level = M.level < 12 ? M.level : 0xff;
	M.dacCycles &= GK_SOUND_DIVIDER - 1;
	int32_t const most = 128 * M.dacCycles;
	M.dacSum = M.dacSum < -most ? -most : M.dacSum > most ? most : M.dacSum;
}

bool gkLoadState(struct GameKing* gk, const void* in, size_t size) {
	if (size < sizeof(gk->m)) {
		return false;
	}
	memcpy(&gk->m, in, sizeof(gk->m));
	machineLoaded(gk);
	cpuFromMachine(gk);
	return true;
}
