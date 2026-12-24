/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "a2disk.h"

#include <stdlib.h>
#include <string.h>
#include <strings.h>

// Disk images, from Applesauce's description of .woz and Apple's of DOS 3.3's track format.

static uint32_t le16(const uint8_t* p) {
	return p[0] | (uint32_t) p[1] << 8;
}

static uint32_t le32(const uint8_t* p) {
	return le16(p) | le16(p + 2) << 16;
}

static bool wozOpen(struct A2Disk* disk, const uint8_t* data, size_t size) {
	int const version = data[3] - '0';
	const uint8_t* info = NULL;
	const uint8_t* map = NULL;
	const uint8_t* tracks = NULL;
	size_t tracksSize = 0;
	for (size_t at = 12; at + 8 <= size;) {
		size_t const length = le32(data + at + 4);
		const uint8_t* chunk = data + at + 8;
		if (length > size - at - 8) {
			break;
		}
		if (!memcmp(data + at, "INFO", 4) && length >= 60) {
			info = chunk;
		} else if (!memcmp(data + at, "TMAP", 4) && length >= A2_QUARTER_TRACKS) {
			map = chunk;
		} else if (!memcmp(data + at, "TRKS", 4)) {
			tracks = chunk;
			tracksSize = length;
		}
		at += 8 + length;
	}
	// Type 1 is a 5.25-inch disk, 2 a 3.5-inch one
	if (!info || !map || !tracks || info[1] != 1) {
		return false;
	}
	disk->writeProtected = info[2] != 0;
	if (info[0] >= 2 && info[39] >= 16 && info[39] <= 64) {
		disk->bitTime = info[39];
	}
	disk->memory = malloc(size);
	if (!disk->memory) {
		return false;
	}
	memcpy(disk->memory, data, size);
	for (unsigned t = 0; t < A2_QUARTER_TRACKS; t++) {
		size_t from, count;
		if (version == 1) {
			// Fixed records: 6,646 bytes of bits, then the bytes used and the bits
			from = (size_t) (tracks - data) + t * A2_TRACK_BYTES;
			if ((t + 1) * (size_t) A2_TRACK_BYTES > tracksSize) {
				break;
			}
			count = le16(data + from + 6648);
			if (count > 6646 * 8) {
				continue;
			}
		} else {
			if ((t + 1) * (size_t) 8 > tracksSize) {
				break;
			}
			from = le16(tracks + t * 8) * (size_t) 512;
			count = le32(tracks + t * 8 + 4);
		}
		if (count && from < size && count <= (size - from) * 8) {
			disk->tracks[t].bits = disk->memory + from;
			disk->tracks[t].count = (uint32_t) count;
		}
	}
	for (int q = 0; q < A2_QUARTER_TRACKS; q++) {
		disk->map[q] = map[q] < A2_QUARTER_TRACKS && disk->tracks[map[q]].count ? map[q] : 0xFF;
	}
	return true;
}

// Bits written one after another into a track
struct Writer {
	struct A2Track* track;
	uint32_t room;
};

static void putBits(struct Writer* w, unsigned value, int bits) {
	while (bits--) {
		if (w->track->count < w->room) {
			if (value >> bits & 1) {
				w->track->bits[w->track->count >> 3] |= (uint8_t) (0x80 >> (w->track->count & 7));
			}
			w->track->count++;
		}
	}
}

static void putByte(struct Writer* w, unsigned value) {
	putBits(w, value, 8);
}

// A self-synchronizing byte: ten bits, so the controller falls into step with the bytes after a few
static void putSync(struct Writer* w, int count) {
	while (count--) {
		putBits(w, 0xFF << 2, 10);
	}
}

static void put44(struct Writer* w, unsigned value) {
	putByte(w, value >> 1 | 0xAA);
	putByte(w, value | 0xAA);
}

static void putSector(struct Writer* w, unsigned track, unsigned sector, const uint8_t* data) {
	static const uint8_t codes[64] = {
		0x96, 0x97, 0x9A, 0x9B, 0x9D, 0x9E, 0x9F, 0xA6, 0xA7, 0xAB, 0xAC, 0xAD, 0xAE, 0xAF, 0xB2, 0xB3,
		0xB4, 0xB5, 0xB6, 0xB7, 0xB9, 0xBA, 0xBB, 0xBC, 0xBD, 0xBE, 0xBF, 0xCB, 0xCD, 0xCE, 0xCF, 0xD3,
		0xD6, 0xD7, 0xD9, 0xDA, 0xDB, 0xDC, 0xDD, 0xDE, 0xDF, 0xE5, 0xE6, 0xE7, 0xE9, 0xEA, 0xEB, 0xEC,
		0xED, 0xEE, 0xEF, 0xF2, 0xF3, 0xF4, 0xF5, 0xF6, 0xF7, 0xF9, 0xFA, 0xFB, 0xFC, 0xFD, 0xFE, 0xFF,
	};
	unsigned const volume = 254;
	putSync(w, 16);
	putByte(w, 0xD5), putByte(w, 0xAA), putByte(w, 0x96);
	put44(w, volume), put44(w, track), put44(w, sector), put44(w, volume ^ track ^ sector);
	putByte(w, 0xDE), putByte(w, 0xAA), putByte(w, 0xEB);
	putSync(w, 6);
	putByte(w, 0xD5), putByte(w, 0xAA), putByte(w, 0xAD);
	// Six bits of each byte, after 86 values holding the low two bits of three bytes each, swapped
	uint8_t six[342] = { 0 };
	for (int i = 0; i < 256; i++) {
		unsigned const low = (data[i] & 1) << 1 | (data[i] >> 1 & 1);
		six[i % 86] |= (uint8_t) (low << i / 86 * 2);
		six[86 + i] = data[i] >> 2;
	}
	unsigned last = 0;
	for (int i = 0; i < 342; i++) {
		putByte(w, codes[six[i] ^ last]);
		last = six[i];
	}
	putByte(w, codes[last]);
	putByte(w, 0xDE), putByte(w, 0xAA), putByte(w, 0xEB);
}

static bool madeTracks(struct A2Disk* disk, const uint8_t* data, bool nibbles, bool prodos) {
	enum { ROOM = 8192 };
	disk->memory = calloc(A2_TRACKS, ROOM);
	if (!disk->memory) {
		return false;
	}
	for (unsigned t = 0; t < A2_TRACKS; t++) {
		disk->tracks[t].bits = disk->memory + t * ROOM;
		struct Writer w = { &disk->tracks[t], ROOM * 8 };
		if (nibbles) {
			// The image has lost which bytes were ten bits long: runs of FF are taken for them
			const uint8_t* from = data + t * A2_TRACK_BYTES;
			for (unsigned i = 0; i < A2_TRACK_BYTES;) {
				unsigned run = 0;
				while (i + run < A2_TRACK_BYTES && from[i + run] == 0xFF) {
					run++;
				}
				if (run >= 4) {
					putSync(&w, (int) run);
					i += run;
				} else {
					putByte(&w, from[i++]);
				}
			}
		} else {
			for (unsigned s = 0; s < 16; s++) {
				// Where each physical sector is in the file: DOS's order, or ProDOS's
				unsigned const at = s == 15 ? 15 : s * (prodos ? 8 : 7) % 15;
				putSector(&w, t, s, data + (t * 16 + at) * 256);
			}
			putSync(&w, 24);
		}
		// The head reads a track from a quarter track either side too
		for (unsigned q = t ? t * 4 - 1 : 0; q <= t * 4 + 1; q++) {
			disk->map[q] = (uint8_t) t;
		}
	}
	return true;
}

// Whether track 0 has DOS 3.2's address marks (D5 AA B5) and none of DOS 3.3's (D5 AA 96)
static bool has13Sectors(const struct A2Disk* disk) {
	if (disk->map[0] == 0xFF) {
		return false;
	}
	const struct A2Track* track = &disk->tracks[disk->map[0]];
	uint32_t last = 0;
	bool found = false;
	for (uint32_t i = 0; i < track->count + 23; i++) {
		uint32_t const at = i % track->count;
		last = (last << 1 | (track->bits[at >> 3] >> (~at & 7) & 1)) & 0xFFFFFF;
		if (last == 0xD5AA96) {
			return false;
		}
		found |= last == 0xD5AAB5;
	}
	return found;
}

bool a2DiskOpen(struct A2Disk* disk, const uint8_t* data, size_t size, const char* name) {
	memset(disk, 0, sizeof(*disk));
	memset(disk->map, 0xFF, sizeof(disk->map));
	disk->bitTime = 32;
	if (size >= 12 && (!memcmp(data, "WOZ1\xFF\n\r\n", 8) || !memcmp(data, "WOZ2\xFF\n\r\n", 8))) {
		if (wozOpen(disk, data, size)) {
			disk->sectors13 = has13Sectors(disk);
			return true;
		}
		a2DiskClose(disk);
		return false;
	}
	const char* dot = name ? strrchr(name, '.') : NULL;
	bool prodos = dot && !strcasecmp(dot, ".po");
	if (size >= 64 && !memcmp(data, "2IMG", 4)) {
		size_t const from = le32(data + 24);
		uint32_t const format = le32(data + 12);
		if (from > size || format > 2) {
			return false;
		}
		prodos = format == 1;
		data += from;
		size -= from;
	}
	if (size == (size_t) A2_TRACKS * A2_TRACK_BYTES) {
		return madeTracks(disk, data, true, false);
	}
	// Some images have a few bytes after the sectors
	if (size >= A2_SECTORS_SIZE && size < A2_SECTORS_SIZE + 512) {
		return madeTracks(disk, data, false, prodos);
	}
	return false;
}

void a2DiskClose(struct A2Disk* disk) {
	free(disk->memory);
	memset(disk, 0, sizeof(*disk));
	memset(disk->map, 0xFF, sizeof(disk->map));
}
