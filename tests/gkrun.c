/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
// Runs a GameKing without a frontend: gkrun BIOS CART|- FRAMES. GKRUN_THREE=1 for the GameKing 3, GKRUN_KEYS="frame
// mask,..." holds buttons (hex) from a frame on, GKRUN_SHOTS="frame,..." writes pictures to GKRUN_OUT (a prefix), GKRUN_TRACE=1 counts
// the registers used, GKRUN_WAV the sound (raw 16-bit).
#include "gameking/gameking.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static struct { unsigned reads, writes, values[256]; } seen[0x80];
static unsigned outside;

static void trace(struct GameKing* gk, bool write, uint32_t a, uint8_t data) {
	if (a < 0x80) {
		if (write) {
			seen[a].writes++;
			seen[a].values[data]++;
		} else {
			seen[a].reads++;
		}
	} else if (outside++ < 20) {
		printf("outside %s %06x %02x pc %04x prr %03x drr %03x\n", write ? "write" : "read", a, data, gk->cpu.pc, gk->m.prr, gk->m.drr);
	}
}

static uint8_t* load(const char* path, size_t* size) {
	FILE* f = fopen(path, "rb");
	if (!f) {
		perror(path);
		exit(1);
	}
	fseek(f, 0, SEEK_END);
	*size = (size_t) ftell(f);
	rewind(f);
	uint8_t* data = malloc(*size + 1);
	*size = fread(data, 1, *size, f);
	fclose(f);
	return data;
}

int main(int argc, char** argv) {
	if (argc < 4) {
		return 1;
	}
	static struct GameKing gk;
	size_t biosSize, size = 0;
	uint8_t* bios = load(argv[1], &biosSize);
	uint8_t* rom = strcmp(argv[2], "-") ? load(argv[2], &size) : NULL;
	if (biosSize != GK_BIOS_SIZE || !gkLoad(&gk, getenv("GKRUN_THREE") != NULL, bios, rom, size)) {
		fprintf(stderr, "can't load\n");
		return 1;
	}
	if (getenv("GKRUN_TRACE")) {
		gk.trace = trace;
	}
	FILE* wav = getenv("GKRUN_WAV") ? fopen(getenv("GKRUN_WAV"), "wb") : NULL;
	const char* keys = getenv("GKRUN_KEYS");
	const char* shots = getenv("GKRUN_SHOTS");
	const char* out = getenv("GKRUN_OUT");
	uint8_t held = 0;
	uint64_t hash = 14695981039346656037ull;
	int const width = gk.three ? 160 : GK_WIDTH, height = gk.three ? 80 : GK_HEIGHT;
	for (int f = 0; f < atoi(argv[3]); f++) {
		while (keys && *keys && atoi(keys) == f) {
			held = (uint8_t) strtoul(strchr(keys, ' ') + 1, NULL, 16);
			keys = strchr(keys, ',');
			keys = keys ? keys + 1 : NULL;
		}
		gkRunFrame(&gk, held);
		for (int i = 0; i < width * height; i++) {
			hash = (hash ^ gk.picture[i]) * 1099511628211ull;
		}
		for (int i = 0; i < gk.soundFrames; i++) {
			hash = (hash ^ (uint16_t) gk.sound[i]) * 1099511628211ull;
		}
		if (wav) {
			fwrite(gk.sound, 2, (size_t) gk.soundFrames, wav);
		}
		if (shots && *shots && atoi(shots) == f) {
			char name[1024];
			snprintf(name, sizeof(name), "%s%05d.pgm", out ? out : "gk", f);
			FILE* p = fopen(name, "wb");
			fprintf(p, "P5\n%d %d\n255\n", width, height);
			for (int i = 0; i < width * height; i++) {
				fputc(255 - gk.picture[i] * 85, p);
			}
			fclose(p);
			shots = strchr(shots, ',');
			shots = shots ? shots + 1 : NULL;
		}
	}
	if (gk.trace) {
		for (int a = 0; a < 0x80; a++) {
			if (seen[a].reads | seen[a].writes) {
				printf("%02x r%u w%u:", a, seen[a].reads, seen[a].writes);
				for (int v = 0, n = 0; v < 256 && n < 256; v++) {
					if (seen[a].values[v]) {
						printf(" %02x*%u", v, seen[a].values[v]);
						n++;
					}
				}
				printf("\n");
			}
		}
		printf("pc %04x p %02x waiting %d stopped %d ireq %03x iena %03x lcd period %u lssa %04x clock %llu outside %u\n", gk.cpu.pc, gk.cpu.p,
			gk.cpu.waiting, gk.cpu.stopped, gk.m.ireq, gk.m.iena, gk.m.lcdPeriod, gk.m.lssa, (unsigned long long) gk.m.now, outside);
	}
	printf("%016llx\n", (unsigned long long) hash);
	if (wav) {
		fclose(wav);
	}
	gkUnload(&gk);
	free(bios);
	free(rom);
	return 0;
}
