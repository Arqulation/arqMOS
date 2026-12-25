/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "apple2/apple2.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// a2run <folder of ROMs> <disk, or -> [frames] [picture.ppm] [keys]: runs an Apple II headless and
// prints the text screen, where it stopped and a hash of the picture. keys are typed from frame 600 on, one
// as each is read (~ is Return, ! the Reset key, ^ waits 60). The ROMs are the files of
// MAME's apple2p, apple2ee and a2diskiing sets. A2RUN_IIE=1 runs the enhanced IIe instead,
// and A2RUN_II=1 the first Apple II (apple2's files); A2RUN_NOCARDS=1 takes out the Mockingboard and the
// mouse, or =voices or =mouse just that one.

static size_t readInto(const char* folder, const char* name, uint8_t* out, size_t size) {
	char path[4096];
	snprintf(path, sizeof(path), "%s%s%s", folder ? folder : "", folder ? "/" : "", name);
	FILE* f = fopen(path, "rb");
	size_t const got = f ? fread(out, 1, size, f) : 0;
	if (f) {
		fclose(f);
	}
	return got;
}

int main(int argc, char** argv) {
	if (argc < 3) {
		fprintf(stderr, "usage: a2run <roms> <disk or -> [frames] [picture.ppm] [keys]\n");
		return 2;
	}
	static struct Apple2 a2;
	static struct A2Disk disk;
	static const char* const parts[6] = { "341-0011.d0", "341-0012.d8", "341-0013.e0", "341-0014.e8", "341-0015.f0", "341-0020-00.f8" };
	bool ok = true;
	static const char* const integer[6] = { "", "", "341-0001-00.e0", "341-0002-00.e8", "341-0003-00.f0", "341-0020-00.f8" };
	a2.model = getenv("A2RUN_IIE") ? A2_IIE : getenv("A2RUN_II") ? A2_II : A2_II_PLUS;
	if (a2.model == A2_IIE) {
		ok &= readInto(argv[1], "342-0304-a.e10", a2.roms.system, 0x2000) == 0x2000;
		ok &= readInto(argv[1], "342-0303-a.e8", a2.roms.system + 0x2000, 0x2000) == 0x2000;
		ok &= readInto(argv[1], "342-0265-a.chr", a2.roms.chars, 0x1000) == 0x1000;
	} else {
		memset(a2.roms.system, 0xFF, sizeof(a2.roms.system));
		for (int i = a2.model == A2_II ? 2 : 0; i < 6; i++) {
			ok &= readInto(argv[1], (a2.model == A2_II ? integer : parts)[i], a2.roms.system + 0x1000 + i * 0x800, 0x800) == 0x800;
		}
		ok &= readInto(argv[1], "341-0036.chr", a2.roms.chars, 0x800) == 0x800;
	}
	ok &= readInto(argv[1], "341-0027-a.p5", a2.roms.boot, 0x100) == 0x100;
	readInto(argv[1], "341-0009.bin", a2.roms.boot13, 0x100);
	ok &= readInto(argv[1], "341-0028-a.rom", a2.roms.logic, 0x100) == 0x100;
	if (!ok) {
		fprintf(stderr, "ROMs missing from %s\n", argv[1]);
		return 2;
	}
	if (strcmp(argv[2], "-")) {
		static uint8_t image[4 << 20];
		size_t const size = readInto(NULL, argv[2], image, sizeof(image));
		if (!a2DiskOpen(&disk, image, size, argv[2])) {
			printf("NOT LOADED\n");
			return 3;
		}
		a2Insert(&a2, 0, &disk);
		unsigned bad = 0;
		for (unsigned b = 0; b < disk.blockCount; b++) {
			bad += disk.badBlocks[b >> 3] >> (b & 7) & 1;
		}
		if (disk.blocks) {
			printf("3.5-inch, %u blocks, %u of them unreadable\n", disk.blockCount, bad);
		}
	}
	int const frames = argc > 3 ? atoi(argv[3]) : 600;
	const char* keys = argc > 5 ? argv[5] : "";
	int nextKey = 600;
	char const* const gone = getenv("A2RUN_NOCARDS");
	a2.voicesCard = !gone || !strcmp(gone, "mouse");
	a2.mouseCard = !gone || !strcmp(gone, "voices");
	a2Power(&a2);
	struct A2Input input = { { 128, 128, 128, 128 }, { false, false, false }, { 0 }, false, false, false, 0, 0, false };
	uint32_t flips = 0, voices = 0, mouse = 0;
	uint64_t heard = 14695981039346656037ull;
	for (int f = 0; f < frames; f++) {
		if (*keys && f >= nextKey) {
			// A key waits until the one before it has been read
			nextKey = f + (*keys == '^' ? 60 : 6);
			bool taken = true;
			if (*keys == '!') {
				a2ResetKey(&a2);
			} else if (*keys != '^') {
				taken = !(a2.m.key & 0x80);
				if (taken) {
					uint8_t const key = a2KeyFor(*keys == '~' ? 13 : (uint8_t) *keys, &input.shift);
					input.keys[key >> 3] = (uint8_t) (1 << (key & 7));
				}
			}
			keys += taken;
		}
		if (getenv("A2RUN_STATES")) {
			// Every frame from a state of the one before it: the same results, or something isn't in the state
			static uint8_t state[sizeof(struct A2Machine)], changes[8 + A2_BLOCKS * (2 + A2_BLOCK_SIZE)];
			size_t const used = a2DiskChangesSize(&disk);
			a2Save(&a2, state);
			a2DiskChangesSave(&disk, changes, sizeof(changes));
			struct A2Input other = input;
			other.keys[12] ^= 0x42;
			other.button[0] = true;
			a2RunFrame(&a2, &other);
			if (!a2DiskChangesLoad(&disk, changes, used) || !a2LoadState(&a2, state, sizeof(state))) {
				printf("STATE REFUSED at %d\n", f);
				return 4;
			}
		}
		a2RunFrame(&a2, &input);
		memset(input.keys, 0, sizeof(input.keys));
		for (int i = 0; i < 2; i++) {
			voices |= (uint32_t) ((a2.m.voices[i].psg.regs[8] | a2.m.voices[i].psg.regs[9] | a2.m.voices[i].psg.regs[10]) != 0) << i;
		}
		mouse |= a2.m.mouseMode;
		for (int i = 0; i < 2 * a2.soundFrames; i++) {
			heard = (heard ^ (uint16_t) a2.sound[i]) * 1099511628211ull;
		}
		for (int i = 1; i < a2.soundFrames; i++) {
			flips += (a2.sound[2 * i] > 0) != (a2.sound[2 * i - 2] > 0);
		}
	}
	uint64_t hash = 14695981039346656037ull;
	for (size_t i = 0; i < sizeof(a2.picture); i++) {
		hash = (hash ^ a2.picture[i]) * 1099511628211ull;
	}
	for (int y = 0; y < 24; y++) {
		char line[41] = { 0 };
		bool any = false;
		for (int x = 0; x < 40; x++) {
			uint8_t const c = a2.m.ram[0][0x400 + (y & 7) * 0x80 + (y >> 3) * 40 + x] & 0x7F;
			line[x] = (char) (c < 0x20 ? c + 0x40 : c);
			any |= line[x] != ' ';
		}
		if (any && a2.m.text) {
			printf("| %s\n", line);
		}
	}
	printf("pc %04x track %.2f motor %d text %d mixed %d hires %d page2 %d cols80 %d dhires %d sound %u picture %016llx heard %016llx music %u mouse %u\n", a2.m.cpu.pc,
		a2.m.drives[0].quarter / 4.0, a2.m.motor, a2.m.text, a2.m.mixed, a2.m.hires, a2.m.page2, a2.m.columns80, a2.m.dhires, flips, (unsigned long long) hash,
		(unsigned long long) heard, voices, mouse);
	if (a2DiskChanged(&disk)) {
		printf("disk written: %zu bytes\n", a2DiskChangesSize(&disk));
	}
	FILE* out = argc > 4 && *argv[4] ? fopen(argv[4], "wb") : NULL;
	if (out) {
		fprintf(out, "P6\n%d %d\n255\n", A2_WIDTH, A2_HEIGHT * 2);
		for (int y = 0; y < A2_HEIGHT * 2; y++) {
			for (int x = 0; x < A2_WIDTH; x++) {
				uint32_t const c = a2Color(a2.picture[y / 2 * A2_WIDTH + x]);
				fputc(c >> 16 & 0xFF, out), fputc(c >> 8 & 0xFF, out), fputc(c & 0xFF, out);
			}
		}
		fclose(out);
	}
	return 0;
}
