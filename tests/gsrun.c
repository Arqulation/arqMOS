/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "apple2/apple2gs.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// gsrun <folder of ROMs> <disk, or -> <frames> [picture.ppm] [keys]: runs an Apple IIGS headless and prints the text screen,
// where it stopped and a hash of the picture. The ROMs are the files of MAME's apple2gs set, with apple2ee's characters.

static size_t readInto(const char* folder, const char* name, uint8_t* out, size_t size) {
	char path[4096];
	snprintf(path, sizeof(path), "%s/%s", folder, name);
	FILE* f = fopen(path, "rb");
	size_t const got = f ? fread(out, 1, size, f) : 0;
	if (f) {
		fclose(f);
	}
	return got;
}

int main(int argc, char** argv) {
	if (argc < 4) {
		fprintf(stderr, "usage: gsrun <roms> <disk or -> <frames> [picture.ppm] [keys]\n");
		return 2;
	}
	static struct Apple2Gs gs;
	static uint8_t last[0x20000];
	bool ok = true;
	gs.rom01 = getenv("GSRUN_ROM01");
	if (gs.rom01) {
		memset(gs.rom, 0xFF, 0x20000);
		ok = readInto(argv[1], "342-0077-b", gs.rom + 0x20000, 0x20000) == 0x20000;
	} else {
		ok = readInto(argv[1], "341-0728", gs.rom, 0x20000) == 0x20000;
		ok &= readInto(argv[1], "341-0748", last, 0x20000) == 0x20000;
		// This one's halves are the other way round
		memcpy(gs.rom + 0x30000, last, 0x10000);
		memcpy(gs.rom + 0x20000, last + 0x10000, 0x10000);
	}
	ok &= readInto(argv[1], "342-0265-a.chr", gs.chars, GS_CHARS_SIZE) == GS_CHARS_SIZE;
	if (!ok) {
		fprintf(stderr, "ROMs missing from %s\n", argv[1]);
		return 2;
	}
	gsPower(&gs);
	static struct GsDisk disk;
	if (strcmp(argv[2], "-")) {
		static uint8_t image[4 << 20];
		size_t const size = readInto(".", argv[2], image, sizeof(image));
		if (!gsDiskOpen(&disk, image, size, argv[2])) {
			printf("NOT LOADED\n");
			return 3;
		}
		gsInsert(&gs, 0, &disk);
	}
	int const frames = atoi(argv[3]);
	const char* keys = argc > 5 ? argv[5] : "";
	int next = 300;
	struct A2Input input = { { 128, 128, 128, 128 }, { false, false, false }, { 0 }, false, false, false, 0, 0, false };
	bool const trace = getenv("GSRUN_TRACE");
	uint32_t flips = 0;
	uint8_t* const states = getenv("GSRUN_STATES") ? malloc(gsStateSize()) : NULL;
	uint64_t all = 14695981039346656037ull;
	int peak = 0;
	uint64_t loudest = 0;
	for (int f = 0; f < frames; f++) {
		if (*keys && f >= next) {
			next = f + (*keys == '^' ? 60 : 8);
			if (*keys != '^') {
				uint8_t const key = a2KeyFor(*keys == '~' ? 13 : (uint8_t) *keys, &input.shift);
				input.keys[key >> 3] = (uint8_t) (1 << (key & 7));
			}
			keys++;
		}
		if (states) {
			// Into a machine that has been somewhere else since
			gsSave(&gs, states);
			memset(&gs.m, 0x55, sizeof(gs.m));
			if (!gsLoadState(&gs, states, gsStateSize())) {
				printf("STATE REFUSED\n");
				return 4;
			}
		}
		gsRunFrame(&gs, &input);
		for (int y = 0; y < gs.height; y++) {
			for (int x = 0; x < gs.width; x++) {
				all = (all ^ gs.picture[y][x]) * 1099511628211ull;
			}
		}
		for (int i = 0; i < 2 * gs.soundFrames; i++) {
			all = (all ^ (uint16_t) gs.sound[i]) * 1099511628211ull;
		}
		memset(input.keys, 0, sizeof(input.keys));
		uint64_t power = 0;
		for (int i = 0; i < 2 * gs.soundFrames; i++) {
			int const v = abs(gs.sound[i]);
			peak = v > peak ? v : peak;
			power += (uint64_t) ((int64_t) v * v);
		}
		loudest = power > loudest ? power : loudest;
		for (int i = 1; i < gs.soundFrames; i++) {
			flips += (gs.sound[2 * i] > 0) != (gs.sound[2 * i - 2] > 0);
		}
		if (trace) {
			printf("%d pc %06x a %04x x %04x y %04x s %04x irq %02x\n", f, gs.m.cpu.pc.d, gs.m.cpu.a.w, gs.m.cpu.x.w, gs.m.cpu.y.w, gs.m.cpu.s.w, gs.m.irq);
		}
	}
	for (int y = 0; y < 24; y++) {
		char line[81] = { 0 };
		bool any = false;
		int const wide = gs.m.columns80 ? 2 : 1;
		for (int x = 0; x < 40 * wide; x++) {
			unsigned const at = 0x400 + (y & 7) * 0x80 + (y >> 3) * 40 + x / wide;
			uint8_t const c = gs.m.slow[wide == 2 && !(x & 1)][at] & 0x7F;
			line[x] = (char) (c < 0x20 ? c + 0x40 : c);
			any |= line[x] != ' ';
		}
		if (any && gs.m.text) {
			printf("| %s\n", line);
		}
	}
	uint64_t hash = 14695981039346656037ull;
	for (int y = 0; y < gs.height; y++) {
		for (int x = 0; x < gs.width; x++) {
			hash = (hash ^ gs.picture[y][x]) * 1099511628211ull;
		}
	}
	printf("track %d pc %06x text %d newvideo %02x %dx%d sound %u picture %016llx\n", gs.m.drives[0].track, gs.m.cpu.pc.d, gs.m.text, gs.m.newVideo, gs.width, gs.height, flips, (unsigned long long) hash);
	printf("sound peak %d, loudest frame's mean square %.0f, volume %d\n", peak, loudest / 1572.0, gs.m.soundControl & 15);
	printf("every frame and its sound %016llx\n", (unsigned long long) all);
	FILE* out = argc > 4 && *argv[4] ? fopen(argv[4], "wb") : NULL;
	if (out) {
		fprintf(out, "P6\n%d %d\n255\n", gs.width, gs.height * 2);
		for (int y = 0; y < gs.height * 2; y++) {
			for (int x = 0; x < gs.width; x++) {
				uint32_t const c = gs.picture[y / 2][x];
				fputc(c >> 16 & 0xFF, out), fputc(c >> 8 & 0xFF, out), fputc(c & 0xFF, out);
			}
		}
		fclose(out);
	}
	return 0;
}
