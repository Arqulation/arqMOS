/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "electron/electron.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// electronrun <os_basic ROM> <frames> [picture.ppm] [keys]: runs an Acorn Electron headless, and prints where it stopped
// and a hash of every frame and its sound. keys are typed from frame 150 on, one each eight frames (~ is Return, ^ waits).
// ELKRUN_DISK=file and ELKRUN_DISKROM=file put a Plus 3 in with a disk, which Shift, held at first or with Break, starts.
// ELKRUN_TAPE=file puts a cassette in and types what starts it, and ELKRUN_FAST=n runs it n times as fast.

static void press(struct Electron* m, char c) {
	static const char* const columns[ELK_KEY_COLUMNS] = {
		"\1\1\1 ", "\1\1~\1", "-\1:\1", "0P;/", "9OL.", "8IK,", "7UJM", "6YHN", "5TGB", "4RFV", "3EDC", "2WSX", "1QAZ", "\1\1\1\1",
	};
	static const char shifted[] = "!1\"2#3$4%5&6'7(8)9@0*:+;<,>.?/=-";
	memset(m->keys, 0, sizeof(m->keys));
	if (!c || c == '^') {
		return;
	}
	const char* const s = strchr(shifted, c);
	bool const shift = s && !((s - shifted) & 1);
	c = shift ? s[1] : c;
	for (int i = 0; i < ELK_KEY_COLUMNS; i++) {
		for (int j = 0; j < 4; j++) {
			m->keys[i] |= (uint8_t) ((columns[i][j] == c) << j);
		}
	}
	m->keys[13] |= shift ? 8 : 0;
}

// The text on the screen, by the shapes of the OS's own letters
static void text(const struct Electron* m) {
	static const uint16_t sizes[8] = { 0x5000, 0x5000, 0x5000, 0x4000, 0x2800, 0x2800, 0x2000, 0x2000 };
	unsigned const mode = m->control >> 3 & 7, bits = mode == 1 || mode == 5 ? 2 : mode == 2 ? 4 : 1, bytes = mode & 4 ? 40 : 80;
	unsigned const rows = mode == 3 || mode > 5 ? 25 : 32;
	for (unsigned y = 0; y < rows; y++) {
		char line[81] = { 0 };
		unsigned end = 0;
		for (unsigned x = 0; x < bytes / bits; x++) {
			uint8_t shape[8];
			for (unsigned r = 0; r < 8; r++) {
				unsigned v = 0;
				for (unsigned b = 0; b < bits; b++) {
					uint32_t a = m->start + (y * bytes + x * bits + b) * 8 + r;
					while (a >= 0x8000) {
						a -= sizes[mode];
					}
					uint8_t const d = m->ram[a];
					for (unsigned i = 0; i < 8 / bits; i++) {
						unsigned const dot = d << i;
						v = v << 1 | !!(bits == 1 ? dot & 0x80 : bits == 2 ? dot & 0x88 : dot & 0xAA);
					}
				}
				shape[r] = (uint8_t) v;
			}
			line[x] = ' ';
			for (unsigned c = 33; c < 127; c++) {
				if (!memcmp(&m->roms.os[(c - 32) * 8], shape, 8)) {
					line[x] = (char) c;
					end = x + 1;
				}
			}
		}
		line[end] = 0;
		if (end) {
			printf("|%s\n", line);
		}
	}
}

int main(int argc, char** argv) {
	if (argc < 3) {
		fprintf(stderr, "usage: electronrun <ROM> <frames> [picture.ppm] [keys]\n");
		return 2;
	}
	static struct Electron m;
	memset(m.roms.banks, 0xFF, sizeof(m.roms.banks));
	FILE* f = fopen(argv[1], "rb");
	if (!f || fread(m.roms.banks[10], 1, ELK_BANK, f) != ELK_BANK || fread(m.roms.os, 1, ELK_BANK, f) != ELK_BANK) {
		fprintf(stderr, "no ROM\n");
		return 2;
	}
	fclose(f);
	memcpy(m.roms.banks[11], m.roms.banks[10], ELK_BANK);
	bool const disk = getenv("ELKRUN_DISK") && getenv("ELKRUN_DISKROM");
	if (disk) {
		static uint8_t image[1 << 20];
		f = fopen(getenv("ELKRUN_DISKROM"), "rb");
		m.plus3 = f && fread(m.roms.banks[4], 1, ELK_BANK, f) == ELK_BANK;
		f = fopen(getenv("ELKRUN_DISK"), "rb");
		m.drives.disk[0] = arqDiskOpenAcorn(image, f ? fread(image, 1, sizeof(image), f) : 0);
		if (!m.plus3 || !m.drives.disk[0]) {
			fprintf(stderr, "no disk\n");
			return 2;
		}
		m.drives.heads[0] = 2;
		m.drives.cylinders = 82;
		m.drives.kind = WD179X_1770;
		m.plus3Ram = getenv("ELKRUN_DISKRAM");
	}
	electronPower(&m);
	const char* keys = argc > 4 ? argv[4] : "";
	// The sound: 16-bit, one channel, 50 kHz
	FILE* const pcm = getenv("ELKRUN_PCM") ? fopen(getenv("ELKRUN_PCM"), "wb") : NULL;
	static char start[64];
	if (getenv("ELKRUN_TAPE")) {
		static uint8_t image[1 << 23];
		f = fopen(getenv("ELKRUN_TAPE"), "rb");
		size_t const size = f ? fread(image, 1, sizeof(image), f) : 0;
		struct ArqTape* const tape = arqTapeOpen(image, size);
		if (!tape) {
			fprintf(stderr, "no tape\n");
			return 2;
		}
		electronInsertTape(&m, tape);
		m.tapeSpeed = (uint8_t) (getenv("ELKRUN_FAST") ? atoi(getenv("ELKRUN_FAST")) : 1);
		char command[ACORN_TAPE_COMMAND];
		acornTapeCommand(tape, command);
		snprintf(start, sizeof(start), "%s%s", command, keys);
		if (strchr(start, '\r')) {
			*strchr(start, '\r') = '~';
		}
		keys = start;
	}
	size_t const typed = strlen(keys);
	uint64_t hash = 0xCBF29CE484222325, samples = 0;
	int const frames = atoi(argv[2]);
	for (int n = 0; n < frames; n++) {
		unsigned const at = n >= 150 ? (unsigned) (n - 150) / 8 : ~0u;
		press(&m, at < typed && (n - 150) % 8 < 4 ? keys[at] : 0);
		// ELKRUN_SHIFT=from,to,break: when Shift is held instead, and a frame that Break is pressed in
		static int from, to = 60, breakAt = -1;
		if (!n && getenv("ELKRUN_SHIFT")) {
			sscanf(getenv("ELKRUN_SHIFT"), "%d,%d,%d", &from, &to, &breakAt);
		}
		m.keys[13] |= disk && n >= from && n < to ? 8 : 0;
		if (n == breakAt) {
			electronBreak(&m);
		}
		electronRunFrame(&m);
		samples += m.samples;
		for (size_t i = 0; i < sizeof(m.picture); i += 7) {
			hash = (hash ^ ((uint8_t*) m.picture)[i]) * 0x100000001B3;
		}
		for (unsigned i = 0; i < m.samples; i++) {
			hash = (hash ^ (uint16_t) m.sound[i]) * 0x100000001B3;
			if (pcm) {
				fwrite(&m.sound[i], 2, 1, pcm);
			}
		}
	}
	if (argc > 3 && *argv[3] && (f = fopen(argv[3], "wb"))) {
		fprintf(f, "P6\n%d %d\n255\n", ELK_WIDTH, ELK_HEIGHT);
		for (size_t i = 0; i < sizeof(m.picture); i++) {
			uint8_t const c = ((uint8_t*) m.picture)[i];
			uint8_t const rgb[3] = { c & 1 ? 255 : 0, c & 2 ? 255 : 0, c & 4 ? 255 : 0 };
			fwrite(rgb, 1, 3, f);
		}
		fclose(f);
	}
	text(&m);
	if (m.tape) {
		printf("tape: block %u of %u, control %02x, interrupts %02x\n", m.tapeAt.at.block, m.tape->count, m.control, m.status);
	}
	printf("pc %04X, %llu cycles, mode %u, %llu samples, hash %016llx\n", m.cpu.pc, (unsigned long long) m.cycles, m.control >> 3 & 7, (unsigned long long) samples, (unsigned long long) hash);
	return 0;
}
