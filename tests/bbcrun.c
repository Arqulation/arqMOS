/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "bbc/bbc.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// bbcrun <folder of ROMs> <frames> [picture.ppm] [keys]: runs a BBC Micro headless, and prints Mode 7's screen, where it
// stopped and a hash of every frame and its sound. keys are typed from frame 100 on, one each eight frames (~ is Return,
// ^ waits). The ROMs are os12.rom, basic2.rom and saa5050. BBCRUN_ROM=file puts one more in slot 14.
// BBCRUN_TAPE=file puts a cassette in and types what starts it, and BBCRUN_FAST=n runs it n times as fast.
// BBCRUN_DISK=file puts a disk in drive 0, with dnfs120.rom in slot 0; BBCRUN_BOOT=1 holds Shift to start it.
// BBCRUN_MASTER=1 runs a Master 128 instead, with mos320.ic24 and mos320.cmos; a disk starts with D, for DFS, or A, for ADFS.

static bool readInto(const char* folder, const char* name, uint8_t* out, size_t size) {
	char path[4096];
	snprintf(path, sizeof(path), "%s%s%s", folder ? folder : "", folder ? "/" : "", name);
	FILE* f = fopen(path, "rb");
	size_t const got = f ? fread(out, 1, size, f) : 0;
	if (f) {
		fclose(f);
	}
	return got > 0;
}

static void press(struct Bbc* m, char c) {
	memset(m->keys, 0, sizeof(m->keys));
	if (!c || c == '^') {
		return;
	}
	if (c == '~') { m->keys[9] = 1 << 4; return; }
	if (c == ' ') { m->keys[2] = 1 << 6; return; }
	if (c == '-' || c == '=') { m->keys[7] = 1 << 1; m->keys[0] = c == '='; return; }
	static const struct { char c; uint8_t column, row; } fixed[] = {
		{ '0', 7, 2 }, { '7', 4, 2 }, { '9', 6, 2 }, { '3', 1, 1 }, { '4', 2, 1 }, { '5', 3, 1 }, { '8', 5, 1 }, { '1', 0, 3 }, { '2', 1, 3 }, { '6', 4, 3 },
		{ 'Q', 0, 1 }, { 'W', 1, 2 }, { 'E', 2, 2 }, { 'T', 3, 2 }, { 'I', 5, 2 }, { 'D', 2, 3 }, { 'R', 3, 3 }, { 'U', 5, 3 },
		{ 'O', 6, 3 }, { 'P', 7, 3 }, { 'A', 1, 4 }, { 'X', 2, 4 }, { 'F', 3, 4 }, { 'Y', 4, 4 }, { 'J', 5, 4 }, { 'K', 6, 4 },
		{ '@', 7, 4 }, { ':', 8, 4 }, { 'S', 1, 5 }, { 'C', 2, 5 }, { 'G', 3, 5 }, { 'H', 4, 5 }, { 'N', 5, 5 }, { 'L', 6, 5 },
		{ ';', 7, 5 }, { ']', 8, 5 }, { 'Z', 1, 6 }, { 'V', 3, 6 }, { 'B', 4, 6 }, { 'M', 5, 6 }, { ',', 6, 6 }, { '.', 7, 6 }, { '/', 8, 6 },
	};
	static const char shifted[] = "!1\"2#3$4%5&6'7(8)9*:+;<,>.?/";
	const char* s = strchr(shifted, c);
	if (s && !((s - shifted) & 1)) {
		press(m, s[1]);
		m->keys[0] |= 1;
		return;
	}
	for (size_t i = 0; i < sizeof(fixed) / sizeof(*fixed); i++) {
		if (fixed[i].c == c) {
			m->keys[fixed[i].column] |= 1 << fixed[i].row;
		}
	}
}

int main(int argc, char** argv) {
	if (argc < 3) {
		fprintf(stderr, "usage: bbcrun <roms> <frames> [picture.ppm] [keys]\n");
		return 2;
	}
	static struct Bbc m;
	memset(m.roms.banks, 0xFF, sizeof(m.roms.banks));
	m.isMaster = getenv("BBCRUN_MASTER");
	if (m.isMaster) {
		static uint8_t rom[8][BBC_BANK];
		if (!readInto(argv[1], "mos320.ic24", rom[0], sizeof(rom)) || !readInto(argv[1], "mos320.cmos", m.master.clock, sizeof(m.master.clock)) ||
			!readInto(argv[1], "saa5050", m.roms.font, BBC_FONT_SIZE)) {
			fprintf(stderr, "ROMs missing from %s\n", argv[1]);
			return 2;
		}
		memcpy(m.roms.os, rom[0], BBC_BANK);
		memcpy(m.roms.banks[9], rom[1], 7 * BBC_BANK);
	} else if (!readInto(argv[1], "os12.rom", m.roms.os, BBC_BANK) || !readInto(argv[1], "basic2.rom", m.roms.banks[15], BBC_BANK) ||
		!readInto(argv[1], "saa5050", m.roms.font, BBC_FONT_SIZE)) {
		fprintf(stderr, "ROMs missing from %s\n", argv[1]);
		return 2;
	}
	if (getenv("BBCRUN_ROM")) {
		readInto(NULL, getenv("BBCRUN_ROM"), m.roms.banks[14], BBC_BANK);
	}
	if (getenv("BBCRUN_DISK")) {
		static uint8_t image[1 << 20];
		FILE* f = fopen(getenv("BBCRUN_DISK"), "rb");
		size_t const size = f ? fread(image, 1, sizeof(image), f) : 0;
		m.drives.disk[0] = arqDiskOpenAcorn(image, size);
		m.drives.protect[0] = m.drives.disk[0] && arqDiskKind(m.drives.disk[0]) == ARQ_DISK_FSD;  // originals have no notch
		m.masterDrives = (struct Wd179xDrives) { .disk = { m.drives.disk[0] }, .protect = { m.drives.protect[0] }, .heads = { 2 }, .cylinders = 82, .kind = WD179X_1770 };
		if (!m.drives.disk[0] || (!m.isMaster && !readInto(argv[1], getenv("BBCRUN_DFS") ? getenv("BBCRUN_DFS") : "dnfs120.rom", m.roms.banks[0], BBC_BANK))) {
			fprintf(stderr, "no disk or no DFS\n");
			return 2;
		}
	}
	for (int i = 0; i < 4; i++) {
		m.sticks[i] = 0x8000;
	}
	bbcPower(&m);
	const char* keys = argc > 4 ? argv[4] : "";
	// The sound: 16-bit, one channel, 50 kHz
	FILE* const pcm = getenv("BBCRUN_PCM") ? fopen(getenv("BBCRUN_PCM"), "wb") : NULL;
	static char start[64];
	if (getenv("BBCRUN_TAPE")) {
		static uint8_t image[1 << 23];
		FILE* f = fopen(getenv("BBCRUN_TAPE"), "rb");
		size_t const size = f ? fread(image, 1, sizeof(image), f) : 0;
		struct ArqTape* const tape = arqTapeOpen(image, size);
		if (!tape) {
			fprintf(stderr, "no tape\n");
			return 2;
		}
		bbcInsertTape(&m, tape);
		m.tapeSpeed = (uint8_t) (getenv("BBCRUN_FAST") ? atoi(getenv("BBCRUN_FAST")) : 1);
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
	for (int f = 0; f < frames; f++) {
		unsigned const n = f >= 100 ? (unsigned) (f - 100) / 8 : ~0u;
		press(&m, n < typed && (f - 100) % 8 < 4 ? keys[n] : 0);
		if (getenv("BBCRUN_BOOT") && f < 60) {
			m.keys[0] |= 1;
			if (m.isMaster) {
				bool const adfs = arqDiskKind(m.drives.disk[0]) == ARQ_DISK_ADFS;
				m.keys[adfs ? 1 : 2] |= adfs ? 1 << 4 : 1 << 3;
			}
		}
		bbcRunFrame(&m);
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
	if (m.control & 2) {
		for (int y = 0; y < 25; y++) {
			char line[41] = { 0 };
			for (int x = 0; x < 40; x++) {
				uint8_t const c = m.ram[0x7C00 + y * 40 + x] & 0x7F;
				line[x] = c < 0x20 || c == 0x7F ? ' ' : c;
			}
			for (int x = 39; x >= 0 && line[x] == ' '; x--) {
				line[x] = 0;
			}
			if (*line) {
				printf("|%s\n", line);
			}
		}
	}
	if (argc > 3 && *argv[3]) {
		FILE* f = fopen(argv[3], "wb");
		if (f) {
			fprintf(f, "P6\n%d %d\n255\n", BBC_WIDTH, BBC_HEIGHT);
			for (size_t i = 0; i < sizeof(m.picture); i++) {
				uint8_t const c = ((uint8_t*) m.picture)[i];
				uint8_t const rgb[3] = { c & 1 ? 255 : 0, c & 2 ? 255 : 0, c & 4 ? 255 : 0 };
				fwrite(rgb, 1, 3, f);
			}
			fclose(f);
		}
	}
	if (getenv("BBCRUN_DISK")) {
		printf("8271: command %02x (%02x %02x %02x) step %u result %02x, output %02x, tracks %u %u\n", m.fdc.command, m.fdc.params[0], m.fdc.params[1],
			m.fdc.params[2], m.fdc.step, m.fdc.result, m.fdc.output, m.fdc.cylinder[0], m.fdc.cylinder[1]);
	}
	if (m.tape) {
		printf("tape: block %u of %u, ULA %02x, 6850 %02x\n", m.serial.tape.at.block, m.tape->count, m.serial.ula, m.serial.control);
	}
	if (getenv("BBCRUN_RAM")) {
		FILE* f = fopen(getenv("BBCRUN_RAM"), "wb");
		fwrite(m.ram, 1, sizeof(m.ram), f);
		fclose(f);
	}
	printf("pc %04X, %llu cycles, %.3f fps, %llu samples, hash %016llx\n", m.cpu.pc, (unsigned long long) m.cycles,
		frames * (double) BBC_CLOCK / m.cycles, (unsigned long long) samples, (unsigned long long) hash);
	return 0;
}
