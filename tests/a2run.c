/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "apple2/apple2.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// a2run <folder of ROMs> <disk, or -> [frames] [picture.ppm] [keys]: runs the Apple II Plus headless and
// prints the text screen, where it stopped and a hash of the picture. keys are typed from frame 600 on, one
// every 20 frames (~ is Return, ^ waits 60). The ROMs are the files of MAME's apple2p and diskii13 sets.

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
	static const char* const parts[6] = { "341-0011.d0", "341-0012.d8", "341-0013.e0", "341-0014.e8", "341-0015.f0", "341-0020-00.f8" };
	bool ok = true;
	for (int i = 0; i < 6; i++) {
		ok &= readInto(argv[1], parts[i], a2.roms.system + i * 0x800, 0x800) == 0x800;
	}
	ok &= readInto(argv[1], "341-0036.chr", a2.roms.chars, 0x800) == 0x800;
	ok &= readInto(argv[1], "341-0027-a.p5", a2.roms.boot, 0x100) == 0x100;
	ok &= readInto(argv[1], "341-0028-a.rom", a2.roms.logic, 0x100) == 0x100;
	if (!ok) {
		fprintf(stderr, "ROMs missing from %s\n", argv[1]);
		return 2;
	}
	if (strcmp(argv[2], "-")) {
		static uint8_t image[4 << 20];
		size_t const size = readInto(NULL, argv[2], image, sizeof(image));
		if (!a2DiskOpen(&a2.disks[0], image, size, argv[2])) {
			printf("NOT LOADED\n");
			return 3;
		}
	}
	int const frames = argc > 3 ? atoi(argv[3]) : 600;
	const char* keys = argc > 5 ? argv[5] : "";
	int nextKey = 600;
	a2Power(&a2);
	struct A2Input input = { { 128, 128, 128, 128 }, { false, false, false } };
	uint32_t flips = 0;
	for (int f = 0; f < frames; f++) {
		if (*keys && f >= nextKey) {
			nextKey = f + (*keys == '^' ? 60 : 20);
			if (*keys != '^') {
				a2Key(&a2, *keys == '~' ? 13 : (uint8_t) *keys);
			}
			keys++;
		}
		a2RunFrame(&a2, &input);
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
			uint8_t const c = a2.m.ram[0x400 + (y & 7) * 0x80 + (y >> 3) * 40 + x] & 0x7F;
			line[x] = (char) (c < 0x20 ? c + 0x40 : c);
			any |= line[x] != ' ';
		}
		if (any && a2.m.text) {
			printf("| %s\n", line);
		}
	}
	printf("pc %04x track %.2f motor %d text %d mixed %d hires %d page2 %d sound %u picture %016llx\n", a2.m.cpu.pc,
		a2.m.drives[0].quarter / 4.0, a2.m.motor, a2.m.text, a2.m.mixed, a2.m.hires, a2.m.page2, flips, (unsigned long long) hash);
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
