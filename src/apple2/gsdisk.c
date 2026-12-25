/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "gsdisk.h"

#include "a2disk.h"

#include <stdlib.h>
#include <string.h>

struct Bits {
	uint8_t* out;
	uint32_t at;
};

static uint32_t le(const uint8_t* p, int bytes) {
	uint32_t value = 0;
	while (bytes--) {
		value = value << 8 | p[bytes];
	}
	return value;
}

static void putBits(struct Bits* b, unsigned value, int count) {
	while (count--) {
		b->out[b->at >> 3] |= (uint8_t) ((value >> count & 1) << (~b->at & 7));
		b->at++;
	}
}

// A track kept as the time from each change of the magnetism to the next, in eighths of a us; a byte of 255 goes on into
// the next. A bit is 16 of them, and what's left over from one goes to the next in part, as the disk's speed wavers.
static bool fluxTrack(struct GsTrack* track, const uint8_t* times, size_t size) {
	uint32_t total = 0;
	for (size_t i = 0; i < size; i++) {
		total += times[i];
	}
	struct Bits b = { calloc(1, total / 64 + 16), 0 };
	if (!b.out) {
		return false;
	}
	uint32_t const room = (total / 64 + 16) * 8;
	int time = 0;
	for (size_t i = 0; i < size; i++) {
		time += times[i];
		if (times[i] == 255) {
			continue;
		}
		int const bits = time < 24 ? 1 : (time + 8) / 16;
		if (b.at + (uint32_t) bits > room) {
			break;
		}
		b.at += (uint32_t) bits - 1;
		putBits(&b, 1, 1);
		time = (time - bits * 16) / 2;
	}
	track->bits = b.out;
	track->count = b.at;
	return true;
}

static bool wozTracks(struct GsDisk* disk, const uint8_t* data, size_t size) {
	const uint8_t* info = NULL;
	const uint8_t* map = NULL;
	const uint8_t* flux = NULL;
	const uint8_t* tracks = NULL;
	for (size_t at = 12; at + 8 <= size;) {
		size_t const length = le(data + at + 4, 4);
		if (length > size - at - 8) {
			break;
		}
		const uint8_t* const body = data + at + 8;
		if (!memcmp(data + at, "INFO", 4) && length >= 60) {
			info = body;
		} else if (!memcmp(data + at, "TMAP", 4) && length >= GS_TRACKS) {
			map = body;
		} else if (!memcmp(data + at, "FLUX", 4) && length >= GS_TRACKS) {
			flux = body;
		} else if (!memcmp(data + at, "TRKS", 4) && length >= GS_TRACKS * 8) {
			tracks = body;
		}
		at += 8 + length;
	}
	if (!info || !map || !tracks || info[1] != 2) {
		return false;
	}
	disk->writeProtected = info[2];
	disk->twoSides = info[37] != 1;
	bool any = false;
	for (unsigned t = 0; t < GS_TRACKS; t++) {
		bool const timed = flux && flux[t] < GS_TRACKS;
		uint8_t const which = timed ? flux[t] : map[t];
		if (which >= GS_TRACKS) {
			continue;
		}
		const uint8_t* const entry = tracks + which * 8;
		size_t const from = le(entry, 2) * (size_t) 512, count = le(entry + 4, 4);
		if (!count || from >= size || count > (size - from) * (timed ? 1 : 8)) {
			continue;
		}
		if (timed) {
			if (!fluxTrack(&disk->tracks[t], data + from, count)) {
				return false;
			}
			any = true;
			continue;
		}
		disk->tracks[t].bits = malloc((count + 7) / 8);
		if (!disk->tracks[t].bits) {
			return false;
		}
		memcpy(disk->tracks[t].bits, data + from, (count + 7) / 8);
		disk->tracks[t].count = (uint32_t) count;
		any = true;
	}
	return any;
}

static void putSync(struct Bits* b, int count) {
	while (count--) {
		putBits(b, 0x3FC, 10);
	}
}

static void putSix(struct Bits* b, unsigned value) {
	putBits(b, a2DiskCode(value), 8);
}

// A sector's 12 bytes of tags, all 0, and 512 of data, each scrambled by three sums that go along
static void putSector(struct Bits* b, const uint8_t* block) {
	unsigned c1 = 0, c2 = 0, c3 = 0;
	for (int i = 0; i < 524; i += 3) {
		unsigned in[3];
		for (int n = 0; n < 3; n++) {
			in[n] = i + n >= 12 && i + n < 524 ? block[i + n - 12] : 0;
		}
		c1 = (c1 & 0xFF) << 1 | (c1 >> 7 & 1);
		unsigned const x = (in[0] ^ c1) & 0xFF;
		c3 += in[0] + (c1 >> 8);
		c1 &= 0xFF;
		unsigned const y = (in[1] ^ c3) & 0xFF;
		c2 += in[1] + (c3 >> 8);
		c3 &= 0xFF;
		unsigned const z = (in[2] ^ c2) & 0xFF;
		bool const last = i == 522;
		if (!last) {
			c1 += in[2] + (c2 >> 8);
			c2 &= 0xFF;
		}
		putSix(b, x >> 6 << 4 | y >> 6 << 2 | (last ? 0 : z >> 6));
		putSix(b, x & 63);
		putSix(b, y & 63);
		if (!last) {
			putSix(b, z & 63);
		}
	}
	c1 &= 0xFF, c2 &= 0xFF, c3 &= 0xFF;
	putSix(b, c3 >> 6 << 4 | c2 >> 6 << 2 | c1 >> 6);
	putSix(b, c3 & 63);
	putSix(b, c2 & 63);
	putSix(b, c1 & 63);
}

static bool blockTracks(struct GsDisk* disk, const struct A2Disk* from) {
	disk->twoSides = from->blockCount > A2_BLOCKS / 2;
	disk->writeProtected = from->writeProtected;
	uint32_t first = 0;
	for (unsigned t = 0; t < GS_TRACKS; t += disk->twoSides ? 1 : 2) {
		unsigned const track = t / 2, side = t & 1, sectors = 12 - track / 16;
		uint32_t const room = sectors * 6400u;
		struct Bits b = { calloc(1, room / 8), 0 };
		if (!b.out) {
			return false;
		}
		for (unsigned i = 0; i < sectors; i++) {
			// Two apart, so there's time between one and the next
			unsigned const sector = i / 2 + (i & 1 ? (sectors + 1) / 2 : 0);
			unsigned const number[4] = { track & 63, sector, side << 5 | track >> 6, disk->twoSides ? 0x22 : 0x12 };
			putSync(&b, 36);
			putBits(&b, 0xD5AA96, 24);
			for (int n = 0; n < 4; n++) {
				putSix(&b, number[n]);
			}
			putSix(&b, number[0] ^ number[1] ^ number[2] ^ number[3]);
			putBits(&b, 0xDEAA, 16);
			putSync(&b, 6);
			putBits(&b, 0xD5AAAD, 24);
			putSix(&b, sector);
			putSector(&b, from->blocks + (first + sector) * (size_t) A2_BLOCK_SIZE);
			putBits(&b, 0xDEAAFF, 24);
		}
		disk->tracks[t].bits = b.out;
		disk->tracks[t].count = b.at;
		first += sectors;
	}
	return true;
}

bool gsDiskOpen(struct GsDisk* disk, const uint8_t* data, size_t size, const char* name) {
	memset(disk, 0, sizeof(*disk));
	bool ok = false;
	if (size > 12 && !memcmp(data, "WOZ2", 4)) {
		ok = wozTracks(disk, data, size);
	} else {
		struct A2Disk blocks;
		if (a2DiskOpen(&blocks, data, size, name)) {
			ok = blocks.blocks && blockTracks(disk, &blocks);
			a2DiskClose(&blocks);
		}
	}
	if (!ok) {
		gsDiskClose(disk);
		return false;
	}
	uint32_t hash = 2166136261u;
	for (size_t i = 0; i < size; i++) {
		hash = (hash ^ data[i]) * 16777619u;
	}
	disk->hash = hash;
	return true;
}

void gsDiskClose(struct GsDisk* disk) {
	for (int t = 0; t < GS_TRACKS; t++) {
		free(disk->tracks[t].bits);
		free(disk->tracks[t].original);
	}
	memset(disk, 0, sizeof(*disk));
}

static size_t bytesOf(const struct GsTrack* track) {
	return ((size_t) track->count + 7) / 8;
}

bool gsDiskWrite(struct GsTrack* track) {
	if (!track->original) {
		track->original = malloc(bytesOf(track));
		if (!track->original) {
			return false;
		}
		memcpy(track->original, track->bits, bytesOf(track));
	}
	return true;
}

bool gsDiskChanged(const struct GsDisk* disk) {
	return gsDiskChangesSize(disk) != 0;
}

// The hash and the count of tracks, and for each its number and its bits

static size_t sizeOf(const struct GsDisk* disk, bool all, uint32_t* count) {
	size_t size = 0;
	*count = 0;
	for (int t = 0; t < GS_TRACKS; t++) {
		const struct GsTrack* const track = &disk->tracks[t];
		if (track->bits && (all || track->original)) {
			size += 4 + bytesOf(track);
			++*count;
		}
	}
	return size ? 8 + size : 0;
}

size_t gsDiskChangesSize(const struct GsDisk* disk) {
	uint32_t count;
	return sizeOf(disk, false, &count);
}

size_t gsDiskChangesMost(const struct GsDisk* disk) {
	uint32_t count;
	return sizeOf(disk, true, &count);
}

static void put32(uint8_t* p, uint32_t value) {
	for (int i = 0; i < 4; i++) {
		p[i] = (uint8_t) (value >> 8 * i);
	}
}

bool gsDiskChangesSave(const struct GsDisk* disk, uint8_t* out, size_t size) {
	uint32_t count;
	if (size < sizeOf(disk, false, &count)) {
		return false;
	}
	memset(out, 0, size);
	if (!count) {
		return true;
	}
	put32(out, disk->hash);
	put32(out + 4, count);
	out += 8;
	for (uint32_t t = 0; t < GS_TRACKS; t++) {
		const struct GsTrack* const track = &disk->tracks[t];
		if (track->original) {
			put32(out, t);
			memcpy(out + 4, track->bits, bytesOf(track));
			out += 4 + bytesOf(track);
		}
	}
	return true;
}

bool gsDiskChangesLoad(struct GsDisk* disk, const uint8_t* in, size_t size) {
	uint32_t const count = size >= 8 ? le(in + 4, 4) : 0;
	if (count > GS_TRACKS || (count && le(in, 4) != disk->hash)) {
		return false;
	}
	// All looked at before any is taken
	size_t at = 8;
	int last = -1;
	for (uint32_t i = 0; i < count; i++) {
		uint32_t const t = size - at >= 4 ? le(in + at, 4) : GS_TRACKS;
		if (t >= GS_TRACKS || (int) t <= last || !disk->tracks[t].bits || size - at - 4 < bytesOf(&disk->tracks[t]) || !gsDiskWrite(&disk->tracks[t])) {
			return false;
		}
		last = (int) t;
		at += 4 + bytesOf(&disk->tracks[t]);
	}
	for (int t = 0; t < GS_TRACKS; t++) {
		struct GsTrack* const track = &disk->tracks[t];
		if (track->original) {
			memcpy(track->bits, track->original, bytesOf(track));
		}
	}
	bool kept[GS_TRACKS] = { false };
	at = 8;
	for (uint32_t i = 0; i < count; i++) {
		uint32_t const t = le(in + at, 4);
		memcpy(disk->tracks[t].bits, in + at + 4, bytesOf(&disk->tracks[t]));
		kept[t] = true;
		at += 4 + bytesOf(&disk->tracks[t]);
	}
	for (int t = 0; t < GS_TRACKS; t++) {
		if (!kept[t]) {
			free(disk->tracks[t].original);
			disk->tracks[t].original = NULL;
		}
	}
	return true;
}
