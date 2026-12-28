/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "apple2gs.h"

#include <stddef.h>
#include <string.h>

// The one that's running: w65816.inc's functions take no machine
static struct Apple2Gs* gs;

enum { IRQ_FRAME = 1, IRQ_QUARTER = 2, IRQ_SECOND = 4, IRQ_LINE = 8, IRQ_KEYS = 16, IRQ_SOUND = 32 };
// The shadow register: what's not copied to the slow side, and whether I/O and the language card are out
enum { NO_TEXT1 = 1, NO_HIRES1 = 2, NO_HIRES2 = 4, NO_SUPER = 8, NO_AUX_HIRES = 16, NO_TEXT2 = 32, NO_IO = 64 };

// Time

// The slow side goes round 65 times a line, 14 clocks each but the last with 16; the CPU waits for the next to begin
static void slowCycle(void) {
	struct GsMachine* m = &gs->m;
	unsigned const into = m->clock % GS_LINE_CLOCKS, line = m->clock - into;
	unsigned const next = (into + 13) / 14;
	m->clock = line + (next >= 64 ? next > 64 ? GS_LINE_CLOCKS + 14 : GS_LINE_CLOCKS : (next + 1) * 14);
}

static inline void fastCycle(void) {
	if (gs->m.speed & 0x80) {
		gs->m.clock += 5;
	} else {
		slowCycle();
	}
}

// The fast memory is refreshed for a cycle in every ten, which one that goes there waits for
static inline void ramCycle(void) {
	fastCycle();
	if (gs->m.clock >= gs->m.refresh) {
		gs->m.refresh = gs->m.clock + 50;
		gs->m.clock += 5;
	}
}

// Memory

// Whether a page of bank 0 is bank 1's just now, by the IIe's switches
static bool auxPage(const struct GsMachine* m, unsigned page, bool write) {
	if (page < 2 || page >= 0xD0) {
		return m->auxZero;
	}
	if (m->store80 && ((page >= 4 && page < 8) || (m->hires && page >= 0x20 && page < 0x40))) {
		return m->page2;
	}
	return write ? m->auxWrite : m->auxRead;
}

static bool shadowed(const struct GsMachine* m, unsigned bank, unsigned page) {
	uint8_t const no = m->shadow;
	bool const super = bank && !(no & NO_SUPER);
	if (page >= 4 && page < 8) {
		return !(no & NO_TEXT1);
	}
	if (page >= 8 && page < 12) {
		return !(no & NO_TEXT2) && !gs->rom01;
	}
	if (page >= 0x20 && page < 0x40) {
		return super || (!(no & NO_HIRES1) && (!bank || !(no & NO_AUX_HIRES)));
	}
	if (page >= 0x40 && page < 0x60) {
		return super || (!(no & NO_HIRES2) && (!bank || !(no & NO_AUX_HIRES)));
	}
	return super && page >= 0x60 && page < 0xA0;
}

// The language card's $D000 has two banks, the first of them where $C000 is
static unsigned cardPage(const struct GsMachine* m, unsigned page) {
	return page < 0xE0 && !m->cardBank2 ? page - 0x10 : page;
}

static void mapMemory(void) {
	struct GsMachine* m = &gs->m;
	bool const io = !(m->shadow & NO_IO);
	for (unsigned bank = 0; bank < 2; bank++) {
		for (unsigned page = 0; page < 256; page++) {
			const uint8_t* from = NULL;
			uint8_t* to = NULL;
			unsigned const fromBank = bank || auxPage(m, page, false), toBank = bank || auxPage(m, page, true);
			if (page < 0xC0 || !io) {
				from = m->ram[fromBank] + page * 256;
				to = shadowed(m, toBank, page) ? NULL : m->ram[toBank] + page * 256;
			} else if (page >= 0xD0) {
				unsigned const at = cardPage(m, page) * 256;
				from = m->cardRead ? m->ram[fromBank] + at : gs->rom + 0x30000 + page * 256;
				to = m->cardWrite ? m->ram[toBank] + at : NULL;
			}
			gs->readPage[bank][page] = from;
			gs->writePage[bank][page] = to;
		}
	}
}

static uint8_t io(unsigned address, bool write, uint8_t value);

// $C100 to $CFFF: the ROM's own for each slot, or a card, of which there are none
static uint8_t slotRom(unsigned address) {
	unsigned const slot = address >> 8 & 15;
	struct GsMachine* m = &gs->m;
	if (!m->internal && slot < 8 && (slot == 3 ? m->slot3 : m->slotRoms >> slot & 1)) {
		return 0xFF;
	}
	return gs->rom[0x30000 + address];
}

static uint8_t switchArea(unsigned address, bool write, uint8_t value) {
	if (address < 0xC100) {
		return io(address, write, value);
	}
	fastCycle();
	return slotRom(address);
}

static uint8_t readElsewhere(uint32_t address) {
	struct GsMachine* m = &gs->m;
	unsigned const bank = address >> 16, low = address & 0xFFFF, page = low >> 8;
	if (bank >= 0xFC) {
		fastCycle();
		return gs->rom[address - 0xFC0000];
	}
	if (bank < 2) {
		return switchArea(low, false, 0);
	}
	if (bank == 0xE0 || bank == 0xE1) {
		if (page >= 0xC0 && page < 0xD0) {
			return switchArea(low, false, 0);
		}
		if (page >= 0xD0 && !m->cardRead) {
			fastCycle();
			return gs->rom[0x30000 + low];
		}
		slowCycle();
		return m->slow[(bank & 1) || auxPage(m, page, false)][page >= 0xD0 ? cardPage(m, page) << 8 | (low & 0xFF) : low];
	}
	fastCycle();
	return (uint8_t) bank;
}

static void writeElsewhere(uint32_t address, uint8_t value) {
	struct GsMachine* m = &gs->m;
	unsigned const bank = address >> 16, low = address & 0xFFFF, page = low >> 8;
	if (bank < 2) {
		if (page >= 0xC0 && page < 0xD0) {
			switchArea(low, true, value);
			return;
		}
		if (page >= 0xD0) {
			fastCycle();
			return;
		}
		unsigned const to = bank || auxPage(m, page, true);
		m->ram[to][low] = value;
		slowCycle();
		m->slow[to][low] = value;
		return;
	}
	if (bank == 0xE0 || bank == 0xE1) {
		if (page >= 0xC0 && page < 0xD0) {
			switchArea(low, true, value);
			return;
		}
		slowCycle();
		if (page < 0xD0 || m->cardWrite) {
			m->slow[(bank & 1) || auxPage(m, page, true)][page >= 0xD0 ? cardPage(m, page) << 8 | (low & 0xFF) : low] = value;
		}
		return;
	}
	fastCycle();
}

static inline __attribute__((always_inline)) uint8_t read(uint32_t address) {
	unsigned const bank = address >> 16 & 0xFF;
	if (bank < 2) {
		const uint8_t* const page = gs->readPage[bank][address >> 8 & 0xFF];
		if (page) {
			ramCycle();
			return page[address & 0xFF];
		}
	} else if (bank < GS_BANKS) {
		ramCycle();
		return gs->m.ram[bank][address & 0xFFFF];
	}
	return readElsewhere(address & 0xFFFFFF);
}

static inline __attribute__((always_inline)) void write(uint32_t address, uint8_t value) {
	unsigned const bank = address >> 16 & 0xFF;
	if (bank < 2) {
		uint8_t* const page = gs->writePage[bank][address >> 8 & 0xFF];
		if (page) {
			ramCycle();
			page[address & 0xFF] = value;
			return;
		}
	} else if (bank < GS_BANKS) {
		ramCycle();
		gs->m.ram[bank][address & 0xFFFF] = value;
		return;
	}
	writeElsewhere(address & 0xFFFFFF, value);
}

// The vectors are the ROM's whatever the language card has, unless I/O is out
static uint8_t vectorRead(uint16_t address) {
	if (gs->m.shadow & NO_IO) {
		return read(address);
	}
	fastCycle();
	return gs->rom[0x30000 + address];
}

#define R (gs->m.cpu)
#define idle() fastCycle()
#define lastCycle()
#define interruptPending() (gs->m.irq && !R.i)
#define readVector(address) vectorRead((uint16_t) (address))
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#include "w65816.inc"
#pragma GCC diagnostic pop
#undef R
#undef A
#undef X
#undef Y
#undef Z
#undef S
#undef D
#undef B
#undef U
#undef V
#undef W

// Interrupts

static void raise(uint8_t which) {
	gs->m.irq |= which;
}

static void drop(uint8_t which) {
	gs->m.irq &= (uint8_t) ~which;
}

// The video chip's: a second gone by, or a line that asks for it. The top bit says one of those let through came.
enum { VGC_LINE_ON = 2, VGC_SECOND_ON = 4, VGC_LINE = 0x20, VGC_SECOND = 0x40, VGC_ANY = 0x80 };

static void vgcEvent(uint8_t which) {
	struct GsMachine* m = &gs->m;
	m->vgcInt |= which;
	if (m->vgcInt & which >> 4) {
		m->vgcInt |= VGC_ANY;
		raise(which == VGC_LINE ? IRQ_LINE : IRQ_SECOND);
	}
}

static void vgcClear(uint8_t keep) {
	struct GsMachine* m = &gs->m;
	if (!(keep & VGC_SECOND)) {
		m->vgcInt &= (uint8_t) ~VGC_SECOND;
		drop(IRQ_SECOND);
	}
	if (!(keep & VGC_LINE)) {
		m->vgcInt &= (uint8_t) ~VGC_LINE;
		drop(IRQ_LINE);
	}
	if (!(m->vgcInt & (VGC_SECOND | VGC_LINE))) {
		m->vgcInt &= (uint8_t) ~VGC_ANY;
	}
}

// Sound

static void voicesUpdateIrq(void) {
	for (unsigned i = 0; i <= gs->m.voicesOn; i++) {
		if (gs->m.voices[i].irq) {
			raise(IRQ_SOUND);
			return;
		}
	}
	drop(IRQ_SOUND);
}

enum { VOICE_HALT = 1, VOICE_IRQ = 8 };
enum { MODE_LOOP, MODE_ONCE, MODE_SYNC, MODE_SWAP };

// A voice came to the end of its wave, or to a 0 in it
static void voiceEnd(unsigned n, bool zero, uint32_t back) {
	struct GsVoice* v = &gs->m.voices[n];
	struct GsVoice* const other = &gs->m.voices[n ^ 1];
	unsigned const mode = v->control >> 1 & 3;
	if (zero || mode == MODE_ONCE || mode == MODE_SWAP) {
		v->control |= VOICE_HALT;
	} else {
		v->at -= back;
	}
	if (mode == MODE_SYNC && !(n & 1) && n && !(gs->m.voices[n - 1].control & VOICE_HALT)) {
		gs->m.voices[n - 1].at = 0;
	}
	if (mode == MODE_SWAP) {
		other->control &= (uint8_t) ~VOICE_HALT;
		other->at = 0;
	} else if (!(n & 1) && (other->control >> 1 & 3) == MODE_SWAP) {
		// Beside one that swaps, an even voice begins again whatever its mode
		v->control &= (uint8_t) ~VOICE_HALT;
		if (mode == MODE_ONCE) {
			v->at -= back;
		}
	}
	if (v->control & VOICE_IRQ) {
		v->irq = true;
		raise(IRQ_SOUND);
	}
}

// Every voice moves on once
static void voicesStep(void) {
	struct GsMachine* m = &gs->m;
	int32_t level[2] = { 0, 0 };
	for (unsigned i = 0; i <= m->voicesOn; i++) {
		struct GsVoice* v = &m->voices[i];
		if (v->control & VOICE_HALT) {
			continue;
		}
		unsigned const size = v->size >> 3 & 7, shift = 9 + (v->size & 7) - size;
		uint32_t const length = 256u << size, at = v->at >> shift;
		uint32_t const base = (uint32_t) v->pointer << 8 & ~(length - 1);
		v->data = m->waves[(base + (at & (length - 1))) & 0xFFFF];
		v->at += v->freq;
		if (!v->data) {
			voiceEnd(i, true, 0);
			continue;
		}
		int32_t const out = ((int) v->data - 128) * v->volume;
		if ((v->control >> 1 & 3) == MODE_SYNC && (i & 1)) {
			// An odd one in this mode isn't heard: it's the next one's volume
			if (i < 31 && !(m->voices[i + 1].control & VOICE_HALT)) {
				m->voices[i + 1].volume = v->data;
			}
		} else {
			// Channel 0 is on the right, and channel 1 the left, with a stereo card on the connector
			level[~v->control >> 4 & 1] += out;
		}
		if (v->at >> shift >= length) {
			voiceEnd(i, false, length << shift);
		}
	}
	m->voicesLevel[0] = level[0];
	m->voicesLevel[1] = level[1];
}

static void soundRun(uint32_t until) {
	struct GsMachine* m = &gs->m;
	while (m->soundAt < until) {
		uint32_t span = until - m->soundAt;
		span = span < m->voicesAt ? span : m->voicesAt;
		span = span < GS_SAMPLE_CLOCKS - m->soundGot ? span : GS_SAMPLE_CLOCKS - m->soundGot;
		int32_t const click = m->speaker ? 6000 : -6000;
		int32_t const volume = m->soundControl & 15;
		for (int i = 0; i < 2; i++) {
			m->soundSum[i] += (int32_t) span * ((m->voicesLevel[i] / 8 + click) * volume / 15);
		}
		m->soundAt += span;
		m->voicesAt -= span;
		m->soundGot += span;
		if (!m->voicesAt) {
			voicesStep();
			m->voicesAt = 16u * (m->voicesOn + 3u);
		}
		if (m->soundGot == GS_SAMPLE_CLOCKS) {
			if (gs->soundFrames < GS_FRAME_SAMPLES) {
				for (int i = 0; i < 2; i++) {
					// The speaker rests wherever it's left, so the level settles back to the middle, in about 20 ms
					int32_t const in = m->soundSum[i] / (int32_t) GS_SAMPLE_CLOCKS;
					int32_t const level = in - m->soundRest[i] / 1024;
					m->soundRest[i] += level;
					// The machine starts at volume 5 of 15 and most games leave it there: that's made as loud as other
					// machines are
					int32_t const out = level * 3;
					gs->sound[2 * gs->soundFrames + i] = (int16_t) (out > 32767 ? 32767 : out < -32768 ? -32768 : out);
				}
				gs->soundFrames++;
			}
			m->soundGot = 0;
			m->soundSum[0] = m->soundSum[1] = 0;
		}
	}
}

static uint8_t voicesRead(uint8_t which) {
	struct GsMachine* m = &gs->m;
	struct GsVoice* v = &m->voices[which & 31];
	switch (which >> 5) {
	case 0: return (uint8_t) v->freq;
	case 1: return (uint8_t) (v->freq >> 8);
	case 2: return v->volume;
	case 3: return v->data;
	case 4: return v->pointer;
	case 5: return v->control;
	case 6: return v->size;
	}
	if (which == 0xE0) {
		// The first voice that asked for an interrupt, which that answers
		for (unsigned i = 0; i <= m->voicesOn; i++) {
			if (m->voices[i].irq) {
				m->voices[i].irq = false;
				m->voicesIrq = (uint8_t) (0x41 | i << 1);
				voicesUpdateIrq();
				uint8_t const out = m->voicesIrq;
				m->voicesIrq |= 0x80;
				return out;
			}
		}
		return m->voicesIrq | 0xC1;
	}
	return which == 0xE1 ? (uint8_t) (m->voicesOn << 1) : which == 0xE2 ? 0x80 : 0;
}

static void voicesWrite(uint8_t which, uint8_t value) {
	struct GsMachine* m = &gs->m;
	struct GsVoice* v = &m->voices[which & 31];
	switch (which >> 5) {
	case 0: v->freq = (uint16_t) ((v->freq & 0xFF00) | value); break;
	case 1: v->freq = (uint16_t) ((v->freq & 0xFF) | value << 8); break;
	case 2: v->volume = value; break;
	case 4: v->pointer = value; break;
	case 5:
		if ((v->control & VOICE_HALT) && !(value & VOICE_HALT)) {
			v->at = 0;
		}
		v->control = value;
		break;
	case 6: v->size = value; break;
	case 7:
		if (which == 0xE1) {
			m->voicesOn = value >> 1 & 31;
			voicesUpdateIrq();
		}
		break;
	}
}

// The clock, with 256 bytes the battery keeps

static void clockByte(void) {
	struct GsMachine* m = &gs->m;
	bool const reading = m->clockControl & 0x40;
	if (!m->clockStep) {
		uint8_t const command = m->clockCommand = m->clockData;
		m->clockStep = 1;
		if ((command & 0x78) == 0x38) {
			m->clockAddress = (uint8_t) ((command & 7) << 5);
			m->clockStep = 2;
		} else if ((command & 0x73) == 0x01) {
			m->clockAddress = command >> 2 & 3;
		} else if ((command & 0x73) == 0x21) {
			m->clockAddress = (uint8_t) (0x10 | (command >> 2 & 3));
		} else if ((command & 0x43) == 0x41) {
			m->clockAddress = command >> 2 & 15;
		}
		return;
	}
	if (m->clockStep == 2) {
		m->clockAddress |= m->clockData >> 2 & 31;
		m->clockStep = 3;
		return;
	}
	bool const seconds = (m->clockCommand & 0x73) == 0x01 && m->clockStep == 1;
	bool const setting = (m->clockCommand & 0x73) == 0x31;
	unsigned const shift = 8u * (m->clockAddress & 3u);
	if (reading) {
		m->clockData = seconds ? (uint8_t) (m->seconds >> shift) : m->battery[m->clockAddress];
	} else if (seconds) {
		m->seconds = (m->seconds & ~(0xFFu << shift)) | (uint32_t) m->clockData << shift;
	} else if (!setting) {
		m->battery[m->clockAddress] = m->clockData;
	}
	m->clockStep = 0;
}

// The keyboard and mouse's controller, as the computer sees it

enum { KEYS_MOUSE = 0x80, KEYS_MOUSE_ON = 0x40, KEYS_DATA = 0x20, KEYS_DATA_ON = 0x10, KEYS_KEY = 8, KEYS_KEY_ON = 4, KEYS_MOUSE_Y = 2, KEYS_BUSY = 1 };

static void keysIrq(void) {
	const struct GsMachine* m = &gs->m;
	bool const any = ((m->adbStatus & KEYS_MOUSE_ON) && m->mouseFull) || ((m->adbStatus & KEYS_DATA_ON) && m->adbOutAt < m->adbOutCount) ||
		((m->adbStatus & KEYS_KEY_ON) && (m->key & 0x80));
	if (any) {
		raise(IRQ_KEYS);
	} else {
		drop(IRQ_KEYS);
	}
}

static void adbAnswer(const uint8_t* bytes, unsigned count) {
	memcpy(gs->m.adbOut, bytes, count);
	gs->m.adbOutCount = (uint8_t) count;
	gs->m.adbOutAt = 0;
	keysIrq();
}

static void adbDone(void) {
	struct GsMachine* m = &gs->m;
	const uint8_t* const in = m->adbIn;
	uint8_t out[4] = { 0 };
	switch (m->adbCommand) {
	case 0x02: m->keysHeld[0] = 0; break;
	case 0x04: m->adbMode |= in[0]; break;
	case 0x05: m->adbMode &= (uint8_t) ~in[0]; break;
	case 0x07: m->adbMode = in[0]; memcpy(m->adbConfig, in + 1, 3); break;
	case 0x06: memcpy(m->adbConfig, in, 3); break;
	case 0x08: m->adbMemory[in[0]] = in[1]; break;
	case 0x09: out[0] = in[1] ? 0 : m->adbMemory[in[0]]; adbAnswer(out, 1); break;
	case 0x0A: adbAnswer(&m->adbMode, 1); break;
	case 0x0B: adbAnswer(m->adbConfig, 3); break;
	case 0x0C: adbAnswer(out, 1); break;
	case 0x0D: out[0] = gs->rom01 ? 5 : 6; adbAnswer(out, 1); break;
	case 0x0E: case 0x0F: out[0] = 1; adbAnswer(out, 2); break;
	default:
		if (m->adbCommand >= 0xC0) {
			// Talk to a device on the bus: the first byte says how many come. The keyboard is 2 and the mouse 3.
			unsigned const device = m->adbCommand & 15, reg = m->adbCommand >> 4 & 3;
			out[0] = 0x80;
			if (reg == 3 && (device == 2 || device == 3)) {
				out[0] = 0x81, out[1] = (uint8_t) (0x60 | device), out[2] = 1;
				adbAnswer(out, 3);
			} else {
				adbAnswer(out, 1);
			}
		}
		break;
	}
}

static void adbWrite(uint8_t value) {
	struct GsMachine* m = &gs->m;
	if (m->adbNeeds) {
		m->adbIn[m->adbGot++] = value;
		if (m->adbGot < m->adbNeeds) {
			return;
		}
		m->adbNeeds = 0;
	} else {
		static const uint8_t needs[0x14] = { [4] = 1, [5] = 1, [6] = 3, [7] = 8, [8] = 2, [9] = 2, [0x11] = 1, [0x12] = 2, [0x13] = 2 };
		m->adbCommand = value;
		m->adbGot = 0;
		m->adbNeeds = value < 0x14 ? needs[value] : value >= 0x80 && value < 0xC0 ? 2 : 0;
		if (gs->rom01 && value == 7) {
			m->adbNeeds = 4;
		}
		if (m->adbNeeds) {
			return;
		}
	}
	adbDone();
}

static uint8_t adbRead(void) {
	struct GsMachine* m = &gs->m;
	if (m->adbOutAt < m->adbOutCount) {
		uint8_t const value = m->adbOut[m->adbOutAt++];
		keysIrq();
		return value;
	}
	return 0;
}

static uint8_t mouseRead(void) {
	struct GsMachine* m = &gs->m;
	if (!m->mouseSecond) {
		m->mouseSecond = true;
		return m->mouseX;
	}
	m->mouseSecond = m->mouseFull = false;
	keysIrq();
	return m->mouseY;
}

// The disk controller (Apple's IWM) and its 3.5-inch drives

enum { DISK_MOTOR = 1, DISK_SECOND = 2, DISK_Q6 = 4, DISK_Q7 = 8 };

static struct GsDrive* diskDrive(void) {
	struct GsMachine* m = &gs->m;
	return m->diskActive && (m->diskReg & 0x40) ? &m->drives[m->diskSwitches & DISK_SECOND ? 1 : 0] : NULL;
}

static struct GsDisk* diskIn(const struct GsDrive* drive) {
	return drive ? gs->disks[drive - gs->m.drives] : NULL;
}

static struct GsTrack* diskTrack(const struct GsDrive* drive) {
	struct GsDisk* const disk = diskIn(drive);
	return disk && drive->spinning ? &disk->tracks[drive->track * 2 + (gs->m.diskReg >> 7)] : NULL;
}

// What the drive answers on its one line, asked by its other lines and which head is chosen
static bool diskSense(void) {
	const struct GsMachine* m = &gs->m;
	const struct GsDrive* const drive = diskDrive();
	const struct GsDisk* const disk = diskIn(drive);
	if (!drive) {
		// Nothing is there to pull the line down
		return true;
	}
	switch ((m->diskLines & 7) | (m->diskReg >> 7) << 3) {
	case 0: return drive->outward;
	case 1: return true;                    // done stepping
	case 2: return !drive->spinning;
	case 3: return drive->changed;
	case 6: return true;                    // has two heads
	case 8: return !disk;
	case 9: return disk && !disk->writeProtected;
	case 10: return drive->track != 0;
	case 11: return drive->spinning && disk && (m->line / 4 & 1);   // 60 pulses a turn
	case 14: return !drive->spinning;
	default: return false;
	}
}

static void diskCommand(void) {
	struct GsMachine* m = &gs->m;
	struct GsDrive* const drive = diskDrive();
	if (!drive) {
		return;
	}
	switch ((m->diskLines & 7) | (m->diskReg >> 7) << 3) {
	case 0: drive->outward = 0; break;
	case 4: drive->outward = 1; break;
	case 1:
		if (drive->outward) {
			drive->track -= drive->track > 0;
		} else {
			drive->track += drive->track < 79;
		}
		break;
	case 2: drive->spinning = 1; break;
	case 6: drive->spinning = 0; break;
	case 12: drive->changed = 0; break;
	}
}

static void diskBit(struct GsDrive* drive, struct GsTrack* track) {
	struct GsMachine* m = &gs->m;
	bool bit = false;
	uint32_t at = 0;
	if (track && track->count) {
		at = drive->at < track->count ? drive->at : drive->at % track->count;
		bit = track->bits[at >> 3] >> (~at & 7) & 1;
		drive->at = at + 1 == track->count ? 0 : at + 1;
	}
	if (m->diskSwitches & DISK_Q7) {
		if (!m->diskWriting) {
			return;
		}
		if (!m->diskBits) {
			if (m->diskHand & 0x80) {
				// Nothing came in time
				m->diskHand &= (uint8_t) ~0x40;
				m->diskWriting = 0;
				return;
			}
			m->diskShift = m->diskData;
			m->diskHand |= 0x80;
			m->diskBits = 8;
		}
		if (track && track->count && !diskIn(drive)->writeProtected && gsDiskWrite(track)) {
			uint8_t const mask = (uint8_t) (0x80 >> (at & 7));
			track->bits[at >> 3] = (uint8_t) ((track->bits[at >> 3] & ~mask) | (m->diskShift & 0x80 ? mask : 0));
		}
		m->diskShift = (uint8_t) (m->diskShift << 1);
		m->diskBits--;
		return;
	}
	// The head finds something in a long run of 0s
	m->diskZeros = bit ? 0 : m->diskZeros < 4 ? m->diskZeros + 1 : 4;
	if (m->diskZeros == 4) {
		m->random = m->random * 1103515245u + 12345;
		bit = (m->random >> 16 & 7) < 2;
	}
	m->diskShift = (uint8_t) (m->diskShift << 1 | bit);
	if (m->diskShift & 0x80) {
		m->diskData = m->diskShift;
		m->diskShift = 0;
		m->diskGone = 0;
	}
}

// A bit goes by every 2 us, or 4 as the older drives have it
static void diskRun(uint32_t until) {
	struct GsMachine* m = &gs->m;
	if (until <= m->diskAt) {
		return;
	}
	uint32_t const span = until - m->diskAt;
	m->diskAt = until;
	if (m->diskGone) {
		if (m->diskGone <= span) {
			m->diskData = 0;
			m->diskGone = 0;
		} else {
			m->diskGone -= span;
		}
	}
	if (!m->diskActive) {
		return;
	}
	struct GsDrive* const drive = diskDrive();
	struct GsTrack* const track = diskTrack(drive);
	m->diskPart += span * 11;
	uint32_t const bit = m->diskMode & 8 ? 315 : 630;
	while (m->diskPart >= bit) {
		m->diskPart -= bit;
		diskBit(drive, track);
	}
}

static uint8_t diskAccess(unsigned which, bool write, uint8_t value) {
	struct GsMachine* m = &gs->m;
	diskRun(m->clock);
	bool const on = which & 1;
	if (which < 8) {
		uint8_t const line = (uint8_t) (1 << (which >> 1)), before = m->diskLines;
		m->diskLines = on ? before | line : before & (uint8_t) ~line;
		if (line == 8 && on && !(before & 8)) {
			diskCommand();
		}
	} else {
		uint8_t const line = (uint8_t) (1 << (which >> 1 & 3)), before = m->diskSwitches;
		m->diskSwitches = on ? before | line : before & (uint8_t) ~line;
		if (m->diskSwitches & DISK_MOTOR) {
			m->diskActive = 1;
			m->diskOff = 0;
		} else if (m->diskActive && !m->diskOff) {
			if (m->diskMode & 4) {
				m->diskActive = 0;
			} else {
				m->diskOff = 18396;
			}
		}
		if ((m->diskSwitches ^ before) & DISK_Q7) {
			m->diskWriting = (m->diskSwitches & DISK_Q7) && m->diskActive;
			m->diskShift = m->diskBits = 0;
			m->diskData = 0;
			m->diskHand = m->diskWriting ? 0xC0 : m->diskHand & 0xBF;
		}
	}
	if (write && on && (m->diskSwitches & (DISK_Q6 | DISK_Q7)) == (DISK_Q6 | DISK_Q7)) {
		if (m->diskSwitches & DISK_MOTOR) {
			m->diskData = value;
			m->diskHand &= 0x7F;
		} else {
			m->diskMode = value;
		}
	}
	switch (m->diskSwitches & (DISK_Q6 | DISK_Q7)) {
	case 0: {
		uint8_t const out = m->diskActive ? m->diskData : 0xFF;
		if (m->diskActive && (out & 0x80) && !m->diskGone) {
			m->diskGone = 28;
		}
		return out;
	}
	case DISK_Q6:
		m->diskShift = 0;
		return (uint8_t) ((m->diskMode & 0x1F) | (m->diskActive ? 0x20 : 0) | (diskSense() ? 0x80 : 0));
	case DISK_Q7: return m->diskHand | 0x3F;
	}
	return 0xFF;
}

void gsInsert(struct Apple2Gs* machine, unsigned drive, struct GsDisk* disk) {
	machine->disks[drive] = disk;
	machine->m.drives[drive].changed = 1;
}

// $C000 to $C0FF

static uint32_t frameClock(void) {
	return gs->m.line * GS_LINE_CLOCKS + gs->m.clock;
}

static void cardSwitch(unsigned which, bool write) {
	struct GsMachine* m = &gs->m;
	m->cardRead = (which & 3) == 0 || (which & 3) == 3;
	m->cardBank2 = !(which & 8);
	if (!(which & 1)) {
		m->cardWrite = false;
	} else if (m->cardPrewrite && !write) {
		m->cardWrite = true;
	}
	m->cardPrewrite = (which & 1) && !write;
	mapMemory();
}

// Where the beam is as the counters have it: lines from $FA for the first of the blanking's last six
static unsigned beamLine(void) {
	unsigned const line = (gs->m.line + gs->m.clock / GS_LINE_CLOCKS) % A2_LINES;
	return line < 256 ? line + 256 : line - 6 + 0;
}

static uint8_t beamColumn(void) {
	unsigned const cycle = gs->m.clock % GS_LINE_CLOCKS / 14;
	unsigned const h = ((cycle > 64 ? 64 : cycle) + 25) % 65;
	return (uint8_t) (h ? h + 0x3F : 0);
}

static uint8_t bit7(bool on) {
	return on ? 0x80 : 0;
}

static void switches(unsigned which) {
	struct GsMachine* m = &gs->m;
	bool const on = which & 1;
	switch (which) {
	case 0x50: case 0x51: m->text = on; return;
	case 0x52: case 0x53: m->mixed = on; return;
	case 0x54: case 0x55: m->page2 = on; break;
	case 0x56: case 0x57: m->hires = on; break;
	case 0x5E: case 0x5F: m->dhires = !on; return;
	default: return;
	}
	mapMemory();
}

static uint8_t io(unsigned address, bool write, uint8_t value) {
	struct GsMachine* m = &gs->m;
	unsigned const which = address & 0xFF;
	if (which == 0x2D || (which >= 0x35 && which <= 0x37) || which == 0x68 || which >= 0x71) {
		fastCycle();
	} else {
		slowCycle();
	}
	if (which >= 0x71 && which < 0x80) {
		return gs->rom[0x30000 + address];
	}
	if (which >= 0x80 && which < 0x90) {
		cardSwitch(which & 15, write);
		return 0;
	}
	if (which >= 0xE0 && which < 0xF0) {
		return diskAccess(which & 15, write, value);
	}
	if (which >= 0x90) {
		return 0xFF;
	}
	if (write && which < 0x10) {
		bool const on = which & 1;
		switch (which >> 1) {
		case 0: m->store80 = on; break;
		case 1: m->auxRead = on; break;
		case 2: m->auxWrite = on; break;
		case 3: m->internal = on; break;
		case 4: m->auxZero = on; break;
		case 5: m->slot3 = on; break;
		case 6: m->columns80 = on; break;
		case 7: m->altChars = on; break;
		}
		mapMemory();
		return 0;
	}
	switch (which) {
	case 0x11: return bit7(m->cardBank2);
	case 0x12: return bit7(m->cardRead);
	case 0x13: return bit7(m->auxRead);
	case 0x14: return bit7(m->auxWrite);
	case 0x15: return bit7(m->internal);
	case 0x16: return bit7(m->auxZero);
	case 0x17: return bit7(m->slot3);
	case 0x18: return bit7(m->store80);
	case 0x19: return bit7(m->line >= A2_HEIGHT);
	case 0x1A: return bit7(m->text);
	case 0x1B: return bit7(m->mixed);
	case 0x1C: return bit7(m->page2);
	case 0x1D: return bit7(m->hires);
	case 0x1E: return bit7(m->altChars);
	case 0x1F: return bit7(m->columns80);
	case 0x10:
		if (true) {
			uint8_t const last = m->key & 0x7F;
			m->key = last;
			keysIrq();
			return (uint8_t) (last | bit7(m->keyDown));
		}
		break;
	case 0x21:
		if (write) {
			m->monochrome = value;
		}
		return m->monochrome;
	case 0x22:
		if (write) {
			m->textColor = value;
		}
		return m->textColor;
	case 0x23:
		if (write) {
			if (!(m->vgcInt >> 4 & value & (VGC_LINE_ON | VGC_SECOND_ON))) {
				m->vgcInt &= (uint8_t) ~VGC_ANY;
			}
			m->vgcInt = (m->vgcInt & 0xF0) | (value & 7);
		}
		return m->vgcInt;
	case 0x24: return write ? 0 : mouseRead();
	case 0x25: return m->keyMods;
	case 0x26:
		if (write) {
			adbWrite(value);
			return 0;
		}
		return adbRead();
	case 0x27:
		if (write) {
			m->adbStatus = value & (KEYS_MOUSE_ON | KEYS_DATA_ON | KEYS_KEY_ON);
			keysIrq();
			return 0;
		}
		return (uint8_t) (m->adbStatus | (m->mouseFull ? KEYS_MOUSE : 0) | (m->adbOutAt < m->adbOutCount ? KEYS_DATA : 0) |
			(m->key & 0x80 ? KEYS_KEY : 0) | (m->mouseSecond ? KEYS_MOUSE_Y : 0));
	case 0x29:
		if (write) {
			m->newVideo = value & 0xE1;
		}
		return m->newVideo;
	case 0x2B:
		if (write) {
			m->language = value & 0xF8;
		}
		return m->language;
	case 0x2D:
		if (write) {
			m->slotRoms = value & 0xF6;
		}
		return m->slotRoms;
	case 0x2E:
		if (!write) {
			vgcClear((uint8_t) ~VGC_LINE);
		}
		return (uint8_t) (beamLine() >> 1);
	case 0x2F:
		if (!write) {
			vgcClear((uint8_t) ~VGC_LINE);
		}
		return (uint8_t) (beamColumn() | (beamLine() & 1) << 7);
	case 0x30:
		soundRun(m->clock);
		m->speaker ^= 1;
		return 0;
	case 0x31:
		if (write) {
			diskRun(m->clock);
			m->diskReg = value & 0xC0;
		}
		return m->diskReg;
	case 0x32:
		if (write) {
			vgcClear(value);
		}
		return 0;
	case 0x33:
		if (write) {
			m->clockData = value;
		}
		return m->clockData;
	case 0x34:
		if (write) {
			m->border = value & 15;
			m->clockControl = value & 0x60;
			if (value & 0x80) {
				clockByte();
			}
			if (!(value & 0xA0)) {
				m->clockStep = 0;
			}
		}
		return m->clockControl | m->border;
	case 0x35:
		if (write) {
			m->shadow = value;
			mapMemory();
		}
		return m->shadow;
	case 0x36:
		if (write) {
			m->speed = value;
		}
		return m->speed;
	case 0x38: case 0x39: {
		// The serial ports, with nothing on them: ready to send, and nothing came
		uint8_t* const pointer = &m->serial[which & 1];
		uint8_t const reg = *pointer;
		*pointer = write && !reg ? value & 15 : 0;
		return reg == 0 ? 0x2C : reg == 1 ? 7 : 0;
	}
	case 0x3C:
		if (write) {
			soundRun(m->clock);
			m->soundControl = value & 0x7F;
		}
		return m->soundControl;
	case 0x3D: {
		soundRun(m->clock);
		uint16_t const at = m->soundAddress;
		uint8_t const out = m->soundRead;
		if (write) {
			if (m->soundControl & 0x40) {
				m->waves[at] = value;
			} else {
				voicesWrite((uint8_t) at, value);
			}
		} else {
			// What's read is what the last read fetched
			m->soundRead = m->soundControl & 0x40 ? m->waves[at] : voicesRead((uint8_t) at);
		}
		if (m->soundControl & 0x20) {
			m->soundAddress++;
		}
		return out;
	}
	case 0x3E:
		if (write) {
			m->soundAddress = (uint16_t) ((m->soundAddress & 0xFF00) | value);
		}
		return (uint8_t) m->soundAddress;
	case 0x3F:
		if (write) {
			m->soundAddress = (uint16_t) ((m->soundAddress & 0xFF) | value << 8);
		}
		return (uint8_t) (m->soundAddress >> 8);
	case 0x41:
		if (write) {
			m->intEnable = value & 0x1F;
			if (!(value & 0x10)) {
				drop(IRQ_QUARTER);
			}
			if (!(value & 8)) {
				drop(IRQ_FRAME);
			}
		}
		return m->intEnable;
	case 0x46: return (uint8_t) (m->intFlag | (m->dhires ? 0 : 0x20) | (m->irq != 0));
	case 0x47:
		m->intFlag = 0;
		drop(IRQ_FRAME | IRQ_QUARTER);
		return 0;
	case 0x61: case 0x62: case 0x63: return bit7(m->button[which - 0x61]);
	case 0x64: case 0x65: case 0x66: case 0x67: return bit7(frameClock() < m->paddleUntil[which & 3]);
	case 0x68:
		if (write) {
			m->auxZero = value & 0x80, m->page2 = value & 0x40, m->auxRead = value & 0x20, m->auxWrite = value & 0x10;
			m->cardRead = !(value & 8), m->cardBank2 = value & 4, m->state = value & 2, m->internal = value & 1;
			mapMemory();
		}
		return (uint8_t) (m->auxZero << 7 | m->page2 << 6 | m->auxRead << 5 | m->auxWrite << 4 | !m->cardRead << 3 | m->cardBank2 << 2 | m->state | m->internal);
	case 0x70:
		for (int i = 0; i < 4; i++) {
			if (frameClock() >= m->paddleUntil[i]) {
				m->paddleUntil[i] = frameClock() + (m->paddle[i] * 11u + 8) * 14;
			}
		}
		return 0;
	}
	if (which < 0x10) {
		return m->key;
	}
	if (which >= 0x50 && which < 0x60) {
		switches(which);
	}
	return 0;
}

// The picture

static uint32_t superColor(const struct GsMachine* m, unsigned index) {
	const uint8_t* const p = m->slow[1] + 0x9E00 + index * 2;
	return (uint32_t) (p[1] & 15) * 0x110000 | (uint32_t) (p[0] >> 4) * 0x1100 | (uint32_t) (p[0] & 15) * 0x11;
}

static void superLine(unsigned line, uint32_t* out) {
	const struct GsMachine* m = &gs->m;
	uint8_t const control = m->slow[1][0x9D00 + line];
	const uint8_t* const bytes = m->slow[1] + 0x2000 + line * 160;
	uint32_t colors[16];
	for (unsigned i = 0; i < 16; i++) {
		colors[i] = superColor(m, (control & 15) << 4 | i);
	}
	if (control & 0x80) {
		// 640 dots: each of a byte's four picks from a quarter of the palette
		static const uint8_t quarter[4] = { 8, 12, 0, 4 };
		for (unsigned x = 0; x < GS_WIDTH; x++) {
			out[x] = colors[quarter[x & 3] + (bytes[x >> 2] >> (6 - 2 * (x & 3)) & 3)];
		}
		return;
	}
	bool const fill = control & 0x20;
	uint32_t last = colors[0];
	for (unsigned x = 0; x < GS_WIDTH / 2; x++) {
		unsigned const dot = bytes[x >> 1] >> (x & 1 ? 0 : 4) & 15;
		// Filling, a 0 goes on with the colour before it
		last = dot || !fill ? colors[dot] : last;
		out[2 * x] = out[2 * x + 1] = last;
	}
}

static uint32_t gsColor(unsigned index) {
	static const uint16_t colors[16] = { 0x000, 0xD03, 0x009, 0xD2D, 0x072, 0x555, 0x22F, 0x6AF, 0x850, 0xF60, 0xAAA, 0xF98, 0x1D0, 0xFF0, 0x4F9, 0xFFF };
	uint32_t const c = colors[index & 15];
	return (c >> 8) * 0x110000 | (c >> 4 & 15) * 0x1100 | (c & 15) * 0x11;
}

static unsigned charDots(uint8_t value, unsigned row) {
	const struct GsMachine* m = &gs->m;
	unsigned code = value;
	if (!m->altChars && value >= 0x40 && value < 0x80) {
		code = (value & 0x3F) | (m->frames & 16 ? 0x80 : 0);
	}
	return ~gs->chars[code << 3 | row] & 0x7F;
}

// Seven bits' dots, lowest first: once each, and twice; and the sixteen colours
static uint8_t dotsOnce[128][8], dotsTwice[128][16];
static uint32_t gsColors[16];

static void makeTables(void) {
	for (unsigned v = 0; v < 128; v++) {
		for (unsigned i = 0; i < 7; i++) {
			dotsTwice[v][2 * i] = dotsTwice[v][2 * i + 1] = dotsOnce[v][i] = v >> i & 1;
		}
	}
	for (unsigned i = 0; i < 16; i++) {
		gsColors[i] = gsColor(i);
	}
}

// A line of the IIe's picture, 560 dots. (Each byte's are written with a few more, which the next byte's replace)
static void oldLine(unsigned line, uint32_t* out) {
	const struct GsMachine* m = &gs->m;
	bool const text = m->text || (m->mixed && line >= 160), twice = m->columns80 && (text || m->dhires);
	bool const graphics = !text && m->hires;
	unsigned const row = (line >> 3 & 7) << 7 | (line >> 6) * 40;
	unsigned const from = row + (m->page2 && !m->store80 ? graphics ? 0x4000 : 0x800 : graphics ? 0x2000 : 0x400) + (graphics ? (line & 7) << 10 : 0);
	uint8_t dots[A2_WIDTH + 4];
	for (unsigned x = 0; x < 40; x++) {
		uint8_t const value = m->slow[0][from + x], aux = m->slow[1][from + x];
		uint8_t* const to = dots + x * 14;
		if (text || (graphics && twice)) {
			unsigned const main = text ? charDots(value, line & 7) : value & 0x7F;
			if (twice) {
				memcpy(to, dotsOnce[text ? charDots(aux, line & 7) : aux & 0x7F], 8);
				memcpy(to + 7, dotsOnce[main], 8);
			} else {
				memcpy(to, dotsTwice[main], 16);
			}
		} else if (graphics && value & 0x80) {
			to[0] = x ? to[-1] : 0;
			memcpy(to + 1, dotsTwice[value & 0x7F], 15);
		} else if (graphics) {
			memcpy(to, dotsTwice[value], 16);
		} else {
			unsigned const main = line & 4 ? value >> 4 : value & 15, other = line & 4 ? aux >> 4 : aux & 15;
			for (unsigned i = 0; i < 14; i++) {
				to[i] = (twice && i < 7 ? other : main) >> ((x * 14 + i) & 3) & 1;
			}
		}
	}
	dots[A2_WIDTH] = 0;
	if (text) {
		uint32_t const colors[2] = { gsColors[m->textColor & 15], gsColors[m->textColor >> 4 & 15] };
		for (unsigned x = 0; x < A2_WIDTH; x++) {
			out[x] = colors[dots[x]];
		}
		return;
	}
	if ((m->monochrome & 0x80) || (m->newVideo & 0x20 && twice && graphics)) {
		for (unsigned x = 0; x < A2_WIDTH; x++) {
			out[x] = dots[x] ? 0xFFFFFF : 0;
		}
		return;
	}
	unsigned const phase = twice ? 1 : 0;
	unsigned window = (unsigned) dots[0] << phase;
	for (unsigned x = 0; x < A2_WIDTH; x++) {
		unsigned const next = (x + 1 + phase) & 3;
		window = (window & ~(1u << next)) | (unsigned) dots[x + 1] << next;
		out[x] = gsColors[window];
	}
}

static void drawLine(unsigned line) {
	struct GsMachine* m = &gs->m;
	bool const super = m->newVideo & 0x80;
	if (!line) {
		gs->super = super;
		gs->width = super ? GS_WIDTH : A2_WIDTH;
		gs->height = super ? GS_HEIGHT : A2_HEIGHT;
	}
	uint32_t* const out = gs->picture[line];
	if (super == gs->super) {
		if (super) {
			superLine(line, out);
		} else if (line < A2_HEIGHT) {
			oldLine(line, out);
		}
		return;
	}
	// The other kind of picture partway down: fitted to the first's width
	uint32_t other[GS_WIDTH];
	unsigned const from = super ? GS_WIDTH : A2_WIDTH;
	if (super) {
		superLine(line, other);
	} else if (line < A2_HEIGHT) {
		oldLine(line, other);
	} else {
		for (unsigned x = 0; x < from; x++) {
			other[x] = gsColor(m->border);
		}
	}
	for (unsigned x = 0; x < (unsigned) gs->width; x++) {
		out[x] = other[x * from / (unsigned) gs->width];
	}
}

// Input

static void readKeyboard(const struct A2Input* input) {
	struct GsMachine* m = &gs->m;
	bool const caps = input->caps;
	m->capsOff ^= caps && !m->capsHeld;
	m->capsHeld = caps;
	uint8_t pressed = 0;
	m->keyDown = false;
	for (unsigned k = 1; k < 128; k++) {
		bool const now = input->keys[k >> 3] >> (k & 7) & 1;
		m->keyDown |= now;
		if (now && !(m->keysHeld[k >> 3] >> (k & 7) & 1)) {
			pressed = (uint8_t) k;
		}
	}
	memcpy(m->keysHeld, input->keys, sizeof(m->keysHeld));
	if (pressed) {
		m->keyLast = pressed;
		m->keyRepeat = 45;
	} else if (m->keyDown && (input->keys[m->keyLast >> 3] >> (m->keyLast & 7) & 1) && m->keyRepeat && !--m->keyRepeat) {
		pressed = m->keyLast;
		m->keyRepeat = 5;
	}
	m->keyMods = (uint8_t) (input->shift | input->control << 1 | !m->capsOff << 2 | m->keyDown << 5 | input->button[1] << 6 | input->button[0] << 7);
	if (pressed) {
		uint8_t code = pressed;
		bool const letter = code >= 'a' && code <= 'z';
		if (letter && (input->shift || !m->capsOff)) {
			code -= 32;
		} else if (input->shift && !letter) {
			for (unsigned c = 33; c < 127; c++) {
				bool shift;
				if (a2KeyFor((uint8_t) c, &shift) == code && shift) {
					code = (uint8_t) c;
					break;
				}
			}
		}
		if (input->control && code >= 0x40) {
			code &= 0x1F;
		}
		m->key = code | 0x80;
	}
	// The mouse gives how far it went since it was last read, 63 at most, with its button in the top bit (0 for down)
	m->mouseMoves[0] += input->mouseX;
	m->mouseMoves[1] += input->mouseY;
	if (!m->mouseFull && (m->mouseMoves[0] || m->mouseMoves[1] || m->mouseDown != input->mouseButton)) {
		uint8_t* const to[2] = { &m->mouseX, &m->mouseY };
		m->mouseDown = input->mouseButton;
		for (int i = 0; i < 2; i++) {
			int32_t const move = m->mouseMoves[i] > 63 ? 63 : m->mouseMoves[i] < -63 ? -63 : m->mouseMoves[i];
			m->mouseMoves[i] -= move;
			*to[i] = (uint8_t) ((move & 0x7F) | (m->mouseDown ? 0 : 0x80));
		}
		m->mouseFull = true;
		m->mouseSecond = false;
	}
	keysIrq();
}

// Running

static void endLine(void) {
	struct GsMachine* m = &gs->m;
	soundRun(GS_LINE_CLOCKS);
	m->soundAt = 0;
	diskRun(GS_LINE_CLOCKS);
	m->diskAt = 0;
	if (m->diskOff && !--m->diskOff) {
		m->diskActive = 0;
	}
	if (m->line < GS_HEIGHT) {
		drawLine(m->line);
		if ((m->newVideo & 0x80) && (m->slow[1][0x9D00 + m->line] & 0x40)) {
			vgcEvent(VGC_LINE);
		}
	}
	m->clock -= GS_LINE_CLOCKS;
	m->refresh -= m->refresh > GS_LINE_CLOCKS ? GS_LINE_CLOCKS : m->refresh;
	if (++m->line == A2_HEIGHT) {
		m->intFlag |= 8;
		if (m->intEnable & 8) {
			raise(IRQ_FRAME);
		}
		m->frames++;
		if (!(m->frames & 15)) {
			m->intFlag |= 0x10;
			if (m->intEnable & 0x10) {
				raise(IRQ_QUARTER);
			}
		}
		if (m->frames % 60 == 0) {
			m->seconds++;
			vgcEvent(VGC_SECOND);
		}
	} else if (m->line == A2_LINES) {
		m->line = 0;
		uint32_t const frame = A2_LINES * GS_LINE_CLOCKS;
		for (int i = 0; i < 4; i++) {
			m->paddleUntil[i] -= m->paddleUntil[i] > frame ? frame : m->paddleUntil[i];
		}
		gs->frameDone = true;
	}
}

static void step(void) {
	struct GsMachine* m = &gs->m;
	if (m->irq) {
		m->cpu.wai = false;
		if (!m->cpu.i) {
			m->cpu.vector = m->cpu.e ? 0xFFFE : 0xFFEE;
			interrupt();
			return;
		}
	}
	if (m->cpu.wai || m->cpu.stp) {
		// Nothing until the line's end can wake it but the sound, which that catches up with
		m->clock = GS_LINE_CLOCKS;
		return;
	}
	instruction();
}

void gsRunFrame(struct Apple2Gs* machine, const struct A2Input* input) {
	gs = machine;
	struct GsMachine* m = &gs->m;
	gs->frameDone = false;
	gs->soundFrames = 0;
	readKeyboard(input);
	memcpy(m->paddle, input->paddle, sizeof(m->paddle));
	for (int i = 0; i < 3; i++) {
		m->button[i] = input->button[i];
	}
	while (!gs->frameDone) {
		while (m->clock < GS_LINE_CLOCKS) {
			step();
		}
		endLine();
	}
}

static void reset(void) {
	struct GsMachine* m = &gs->m;
	m->store80 = m->auxRead = m->auxWrite = m->auxZero = m->internal = m->slot3 = m->columns80 = m->altChars = false;
	m->text = true;
	m->mixed = m->page2 = m->hires = m->dhires = false;
	m->cardRead = false;
	m->cardWrite = m->cardBank2 = true;
	m->cardPrewrite = false;
	m->shadow = 0;
	m->speed = 0x80;
	m->newVideo = 1;
	m->vgcInt = m->intEnable = m->intFlag = m->slotRoms = 0;
	m->irq = 0;
	m->adbStatus = 0;
	m->adbNeeds = m->adbOutCount = m->adbOutAt = 0;
	for (int i = 0; i < GS_VOICES; i++) {
		m->voices[i].control |= VOICE_HALT;
		m->voices[i].irq = false;
	}
	mapMemory();
	w65816Power();
	m->cpu.pc.d = (uint32_t) (gs->rom[0x3FFFC] | gs->rom[0x3FFFD] << 8);
}

void gsPower(struct Apple2Gs* machine) {
	makeTables();
	gs = machine;
	uint8_t battery[256];
	uint32_t const seconds = gs->m.seconds;
	memcpy(battery, gs->m.battery, sizeof(battery));
	memset(&gs->m, 0, sizeof(gs->m));
	memcpy(gs->m.battery, battery, sizeof(battery));
	gs->m.seconds = seconds;
	gs->m.textColor = 0xF6;
	gs->m.border = 6;
	gs->m.voicesAt = 16;
	gs->m.random = 1;
	gs->m.drives[0].changed = gs->m.drives[1].changed = 1;
	gs->width = A2_WIDTH;
	gs->height = A2_HEIGHT;
	reset();
}

void gsResetKey(struct Apple2Gs* machine) {
	gs = machine;
	reset();
}

size_t gsStateSize(void) {
	return sizeof(struct GsMachine);
}

void gsSave(const struct Apple2Gs* machine, void* out) {
	memcpy(out, &machine->m, sizeof(machine->m));
}

static int32_t within(int32_t v, int32_t most) {
	return v < -most ? -most : v > most ? most : v;
}

// A state from a file or a netplay host may hold anything: what's used as an index, a count or a switch is brought into range
// (no change to one this core saved)
static void loaded(void) {
	struct GsMachine* m = &gs->m;
#define AT(name) offsetof(struct GsMachine, name)
	static const size_t switched[] = {
		AT(store80), AT(auxRead), AT(auxWrite), AT(auxZero), AT(internal), AT(slot3), AT(columns80), AT(altChars), AT(text), AT(mixed),
		AT(page2), AT(hires), AT(dhires), AT(cardRead), AT(cardWrite), AT(cardPrewrite), AT(cardBank2), AT(mouseFull), AT(mouseSecond),
		AT(cpu.c), AT(cpu.zf), AT(cpu.i), AT(cpu.df), AT(cpu.xf), AT(cpu.m), AT(cpu.vf), AT(cpu.n), AT(cpu.e), AT(cpu.irq), AT(cpu.wai), AT(cpu.stp),
	};
#undef AT
	for (size_t i = 0; i < sizeof(switched) / sizeof(*switched); i++) {
		uint8_t* const at = (uint8_t*) m + switched[i];
		*at = *at != 0;
	}
	m->cpu.z.w = 0;
	m->line %= A2_LINES;
	m->clock %= 2 * GS_LINE_CLOCKS;
	m->refresh = m->refresh < 3 * GS_LINE_CLOCKS ? m->refresh : 0;
	m->irq &= IRQ_FRAME | IRQ_QUARTER | IRQ_SECOND | IRQ_LINE | IRQ_KEYS | IRQ_SOUND;
	m->clockStep &= 3;
	if (m->adbNeeds > sizeof(m->adbIn) || m->adbGot >= m->adbNeeds) {
		m->adbNeeds = 0;
	}
	m->adbOutCount = m->adbOutCount <= sizeof(m->adbOut) ? m->adbOutCount : 0;
	m->keyLast &= 127;
	m->mouseDown = m->mouseDown != 0;
	for (int i = 0; i < 2; i++) {
		m->mouseMoves[i] = within(m->mouseMoves[i], 1 << 20);
		// (32 voices at their loudest, and what a sample then comes to)
		m->voicesLevel[i] = within(m->voicesLevel[i], GS_VOICES * 128 * 255);
		m->soundSum[i] = within(m->soundSum[i], GS_SAMPLE_CLOCKS * (GS_VOICES * 128 * 255 / 8 + 6000));
		m->soundRest[i] = within(m->soundRest[i], 1024 * (GS_VOICES * 128 * 255 / 8 + 6000));
		m->drives[i].track = m->drives[i].track < 80 ? m->drives[i].track : 0;
	}
	for (int i = 0; i < GS_VOICES; i++) {
		uint8_t* const at = (uint8_t*) &m->voices[i].irq;
		*at = *at != 0;
	}
	m->voicesOn &= GS_VOICES - 1;
	m->voicesAt = m->voicesAt - 1 < 16u * (GS_VOICES + 2) ? m->voicesAt : 1;
	m->soundAt = m->soundAt <= GS_LINE_CLOCKS ? m->soundAt : 0;
	m->soundGot = m->soundGot < GS_SAMPLE_CLOCKS ? m->soundGot : 0;
	m->diskAt = m->diskAt <= GS_LINE_CLOCKS ? m->diskAt : 0;
	m->diskPart %= 630;
	mapMemory();
}

bool gsLoadState(struct Apple2Gs* machine, const void* in, size_t size) {
	if (size != sizeof(machine->m)) {
		return false;
	}
	gs = machine;
	memcpy(&machine->m, in, size);
	loaded();
	return true;
}
