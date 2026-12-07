/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "supervision/supervision.h"
#include "gamate/gamate.h"
#include "creativision/creativision.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <zlib.h>

// mosrun <game> [frames]: runs a game headless, with no buttons pressed, and prints a CRC of the last
// frame's picture and of all the sound. The console is the game's: .sv or .ws the Supervision; a .bin
// the Gamate if it has the Gamate's header, else the CreatiVision, as a .rom is (MOSRUN_BIOS=<file>
// the BIOS of either, MOSRUN_NTSC=1 the CreatiVision's Japanese TMS9918A). MOSRUN_PGM=<file> writes
// the last frame: a greyscale PGM for the handhelds, a PPM for the CreatiVision.

static uint8_t* readFile(const char* path, size_t* size) {
	FILE* f = fopen(path, "rb");
	if (!f) {
		return NULL;
	}
	fseek(f, 0, SEEK_END);
	long length = ftell(f);
	fseek(f, 0, SEEK_SET);
	uint8_t* data = length > 0 ? malloc((size_t) length) : NULL;
	if (data && fread(data, 1, (size_t) length, f) != (size_t) length) {
		free(data);
		data = NULL;
	}
	fclose(f);
	*size = (size_t) length;
	return data;
}

// A four-shade picture (0 lightest) as a greyscale PGM
static void writeShades(const char* path, const uint8_t* picture, int width, int height) {
	FILE* f = fopen(path, "wb");
	if (!f) {
		return;
	}
	fprintf(f, "P5\n%d %d\n255\n", width, height);
	for (int i = 0; i < width * height; i++) {
		fputc(255 - picture[i] * 85, f);
	}
	fclose(f);
}

int main(int argc, char** argv) {
	if (argc < 2) {
		fprintf(stderr, "usage: mosrun <game> [frames]\n");
		return 2;
	}
	size_t size;
	uint8_t* data = readFile(argv[1], &size);
	if (!data) {
		fprintf(stderr, "can't read %s\n", argv[1]);
		return 2;
	}
	int const frames = argc > 2 ? atoi(argv[2]) : 600;
	const char* dot = strrchr(argv[1], '.');
	uLong pictureCrc = crc32(0, NULL, 0), soundCrc = crc32(0, NULL, 0);
	if (dot && (!strcasecmp(dot, ".sv") || !strcasecmp(dot, ".ws"))) {
		static struct Supervision sv;
		if (!svLoad(&sv, data, size)) {
			printf("NOT LOADED\n");
			return 3;
		}
		for (int f = 0; f < frames; f++) {
			svRunFrame(&sv, 0);
			soundCrc = crc32(soundCrc, (const Bytef*) sv.sound, (uInt) (sv.soundFrames * 2 * sizeof(int16_t)));
		}
		pictureCrc = crc32(pictureCrc, sv.picture, sizeof(sv.picture));
		if (getenv("MOSRUN_PGM")) {
			writeShades(getenv("MOSRUN_PGM"), sv.picture, SV_WIDTH, SV_HEIGHT);
		}
	} else if (dot && (!strcasecmp(dot, ".rom") || (!strcasecmp(dot, ".bin") &&
		!(size >= 30 && !memcmp(data + 5, "COPYRIGHT BIT CORPORATION", 25)) && crvIsCartSize(size)))) {
		size_t biosSize = 0;
		uint8_t* bios = getenv("MOSRUN_BIOS") ? readFile(getenv("MOSRUN_BIOS"), &biosSize) : NULL;
		if (!bios || biosSize != CRV_BIOS_SIZE) {
			fprintf(stderr, "the CreatiVision needs MOSRUN_BIOS=<its 2 KiB BIOS>\n");
			return 2;
		}
		static struct Creativision crv;
		if (!crvLoad(&crv, bios, data, size, !getenv("MOSRUN_NTSC"))) {
			printf("NOT LOADED\n");
			return 3;
		}
		static const bool none[CRV_INPUTS];
		for (int f = 0; f < frames; f++) {
			crvRunFrame(&crv, none);
			soundCrc = crc32(soundCrc, (const Bytef*) crv.sound, (uInt) (crv.soundFrames * 2 * sizeof(int16_t)));
		}
		pictureCrc = crc32(pictureCrc, crv.picture, sizeof(crv.picture));
		FILE* f = getenv("MOSRUN_PGM") ? fopen(getenv("MOSRUN_PGM"), "wb") : NULL;
		if (f) {
			fprintf(f, "P6\n%d %d\n255\n", CRV_WIDTH, CRV_HEIGHT);
			for (int i = 0; i < CRV_WIDTH * CRV_HEIGHT; i++) {
				uint32_t const color = crvColor(crv.picture[i]);
				fputc(color >> 16 & 0xFF, f);
				fputc(color >> 8 & 0xFF, f);
				fputc(color & 0xFF, f);
			}
			fclose(f);
		}
	} else if (dot && !strcasecmp(dot, ".bin")) {
		size_t biosSize = 0;
		uint8_t* bios = getenv("MOSRUN_BIOS") ? readFile(getenv("MOSRUN_BIOS"), &biosSize) : NULL;
		if (!bios || biosSize != GM_BIOS_SIZE) {
			fprintf(stderr, "the Gamate needs MOSRUN_BIOS=<its 4 KiB BIOS>\n");
			return 2;
		}
		static struct Gamate gm;
		if (!gmLoad(&gm, bios, data, size)) {
			printf("NOT LOADED\n");
			return 3;
		}
		for (int f = 0; f < frames; f++) {
			gmRunFrame(&gm, 0);
			soundCrc = crc32(soundCrc, (const Bytef*) gm.sound, (uInt) (gm.soundFrames * 2 * sizeof(int16_t)));
		}
		pictureCrc = crc32(pictureCrc, gm.picture, sizeof(gm.picture));
		if (getenv("MOSRUN_PGM")) {
			writeShades(getenv("MOSRUN_PGM"), gm.picture, GM_WIDTH, GM_HEIGHT);
		}
	} else {
		fprintf(stderr, "%s: a Supervision game is a .sv or .ws, a Gamate or CreatiVision game a .bin\n", argv[1]);
		return 2;
	}
	printf("picture %08lx sound %08lx\n", pictureCrc, soundCrc);
	return 0;
}
