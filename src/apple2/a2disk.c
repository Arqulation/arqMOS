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

static bool blockBit(const uint8_t* bits, uint32_t block) {
	return bits[block >> 3] >> (block & 7) & 1;
}

static void setBlockBit(uint8_t* bits, uint32_t block, bool on) {
	bits[block >> 3] = (uint8_t) ((bits[block >> 3] & ~(1u << (block & 7))) | (unsigned) on << (block & 7));
}

// Reads the bytes of a ring of bits: each begins at the next 1
struct Reader {
	const uint8_t* bits;
	uint32_t count, at;
	uint32_t left;  // bits until it's been far enough
};

static uint8_t nextByte(struct Reader* r) {
	unsigned value = 0;
	while (r->left && !(value & 0x80)) {
		value = value << 1 | (r->bits[r->at >> 3] >> (~r->at & 7) & 1);
		r->at = r->at + 1 == r->count ? 0 : r->at + 1;
		r->left--;
	}
	return (uint8_t) value;
}

static const uint8_t diskCodes[64] = {
	0x96, 0x97, 0x9A, 0x9B, 0x9D, 0x9E, 0x9F, 0xA6, 0xA7, 0xAB, 0xAC, 0xAD, 0xAE, 0xAF, 0xB2, 0xB3,
	0xB4, 0xB5, 0xB6, 0xB7, 0xB9, 0xBA, 0xBB, 0xBC, 0xBD, 0xBE, 0xBF, 0xCB, 0xCD, 0xCE, 0xCF, 0xD3,
	0xD6, 0xD7, 0xD9, 0xDA, 0xDB, 0xDC, 0xDD, 0xDE, 0xDF, 0xE5, 0xE6, 0xE7, 0xE9, 0xEA, 0xEB, 0xEC,
	0xED, 0xEE, 0xEF, 0xF2, 0xF3, 0xF4, 0xF5, 0xF6, 0xF7, 0xF9, 0xFA, 0xFB, 0xFC, 0xFD, 0xFE, 0xFF,
};

uint8_t a2DiskCode(unsigned six) {
	return diskCodes[six & 63];
}

// The six bits a byte on the disk stands for, 64 for a byte that isn't one of theirs
static uint8_t nextSix(struct Reader* r) {
	uint8_t const value = nextByte(r);
	uint8_t six = 0;
	while (six < 64 && diskCodes[six] != value) {
		six++;
	}
	return six;
}

// A 3.5-inch sector's 524 bytes (12 of tags, then the block's 512) after its number, with three sums that each
// scramble the next byte. False when they don't come out.
static bool sector35(struct Reader* r, uint8_t* block) {
	unsigned c1 = 0, c2 = 0, c3 = 0;
	for (int i = 0; i < 524;) {
		unsigned six[4] = { 0 };
		for (int n = 0; n < (i == 522 ? 3 : 4); n++) {
			six[n] = nextSix(r);
			if (six[n] > 63) {
				return false;
			}
		}
		unsigned out[3];
		c1 &= 0xFF;
		c1 = c1 << 1 | c1 >> 7;
		out[0] = ((six[1] | (six[0] << 2 & 0xC0)) ^ c1) & 0xFF;
		c3 += out[0] + (c1 >> 8);
		c1 &= 0xFF;
		out[1] = ((six[2] | (six[0] << 4 & 0xC0)) ^ c3) & 0xFF;
		c2 += out[1] + (c3 >> 8);
		c3 &= 0xFF;
		out[2] = ((six[3] | (six[0] << 6 & 0xC0)) ^ c2) & 0xFF;
		if (i < 522) {
			c1 += out[2] + (c2 >> 8);
			c2 &= 0xFF;
		}
		for (int n = 0; n < 3 && i < 524; n++, i++) {
			if (i >= 12) {
				block[i - 12] = (uint8_t) out[n];
			}
		}
	}
	unsigned const top = nextSix(r), a = nextSix(r), b = nextSix(r), c = nextSix(r);
	return top < 64 && a < 64 && b < 64 && c < 64 && (a | (top << 2 & 0xC0)) == (c3 & 0xFF) &&
		(b | (top << 4 & 0xC0)) == (c2 & 0xFF) && (c | (top << 6 & 0xC0)) == (c1 & 0xFF);
}

const uint8_t a2UsualMarks[A2_MARKS] = { 0xD5, 0xAA, 0x96, 0xD5, 0xAA, 0xAD };

// Whether the last three bytes are a mark, or one with a single byte changed
static bool nearMark(uint32_t last, const uint8_t* mark) {
	return (last >> 16 == mark[0]) + ((last >> 8 & 0xFF) == mark[1]) + ((last & 0xFF) == mark[2]) >= 2;
}

static void takeMark(uint32_t last, uint8_t* mark) {
	mark[0] = (uint8_t) (last >> 16), mark[1] = (uint8_t) (last >> 8), mark[2] = (uint8_t) last;
}

static bool keepBlock(struct A2Disk* disk, uint32_t at, const uint8_t* marks, const uint8_t* block) {
	bool const usual = !memcmp(marks, a2UsualMarks, A2_MARKS);
	if (!blockBit(disk->badBlocks, at)) {
		return true;
	}
	if (!usual) {
		for (unsigned i = 0; i < disk->oddCount; i++) {
			if (disk->oddBlocks[i].block == at) {
				return true;
			}
		}
		if (disk->oddCount == A2_ODD_BLOCKS) {
			return false;
		}
		disk->oddBlocks[disk->oddCount].block = (uint16_t) at;
		memcpy(disk->oddBlocks[disk->oddCount++].marks, marks, A2_MARKS);
	}
	memcpy(disk->blocks + at * (size_t) A2_BLOCK_SIZE, block, A2_BLOCK_SIZE);
	setBlockBit(disk->badBlocks, at, !usual);
	return true;
}

// The blocks of a 3.5-inch .woz: 80 tracks a side, with 12 sectors on each of the outer 16 down to 8 on the
// inner ones. One that can't be read stays bad, as it was in the drive: some games look for it.
static bool wozBlocks(struct A2Disk* disk, const uint8_t* data, size_t size, bool oneSide, const uint8_t* map, const uint8_t* tracks, size_t tracksSize) {
	disk->blocks = calloc(A2_BLOCKS, A2_BLOCK_SIZE);
	if (!disk->blocks) {
		return false;
	}
	disk->blockCount = oneSide ? A2_BLOCKS / 2 : A2_BLOCKS;
	memset(disk->badBlocks, 0xFF, sizeof(disk->badBlocks));
	uint32_t first = 0;
	bool any = false;
	for (unsigned t = 0; t < 160; t += oneSide ? 2 : 1) {
		unsigned const track = t / 2, side = t & 1, sectors = 12 - track / 16;
		size_t const entry = map[t] * (size_t) 8;
		if (map[t] != 0xFF && entry + 8 <= tracksSize) {
			size_t const from = le16(tracks + entry) * (size_t) 512, count = le32(tracks + entry + 4);
			if (count && from < size && count <= (size - from) * 8) {
				struct Reader r = { data + from, (uint32_t) count, 0, (uint32_t) count + 12000 };
				uint32_t last = 0;
				unsigned sector = sectors;
				uint8_t marks[A2_MARKS];
				while (r.left) {
					last = (last << 8 | nextByte(&r)) & 0xFFFFFF;
					struct Reader const after = r;
					if (sector < sectors && last != 0xD5AA96 && nearMark(last, a2UsualMarks + 3)) {
						uint8_t block[A2_BLOCK_SIZE];
						if (nextSix(&r) == sector && sector35(&r, block)) {
							takeMark(last, marks + 3);
							any |= keepBlock(disk, first + sector, marks, block);
							sector = sectors;
							continue;
						}
					} else if (nearMark(last, a2UsualMarks)) {
						unsigned const low = nextSix(&r), number = nextSix(&r), high = nextSix(&r), format = nextSix(&r), sum = nextSix(&r);
						if (number < sectors && sum == (low ^ number ^ high ^ format) && low == (track & 63) && (high & 1) == track >> 6 && high >> 5 == side) {
							takeMark(last, marks);
							sector = number;
							continue;
						}
						if (last == 0xD5AA96) {
							sector = sectors;
						}
					}
					r = after;
				}
			}
		}
		first += sectors;
	}
	return any;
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
	if (!info || !map || !tracks || info[1] < 1 || info[1] > 2) {
		return false;
	}
	disk->writeProtected = info[2] != 0;
	if (info[1] == 2) {
		return version >= 2 && wozBlocks(disk, data, size, info[37] == 1, map, tracks, tracksSize);
	}
	if (info[0] >= 2 && info[39] >= 16 && info[39] <= 64) {
		disk->bitTime = info[39];
	}
	disk->machines = info[0] >= 2 ? (uint16_t) le16(info + 40) : 0;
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
		if (count && from < size && count <= (size - from) * 8 && count <= A2_TRACK_ROOM * 8) {
			memcpy(disk->tracks[t].bits, data + from, (count + 7) / 8);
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
		putByte(w, diskCodes[six[i] ^ last]);
		last = six[i];
	}
	putByte(w, diskCodes[last]);
	putByte(w, 0xDE), putByte(w, 0xAA), putByte(w, 0xEB);
}

static void madeTracks(struct A2Disk* disk, const uint8_t* data, bool nibbles, bool prodos) {
	for (unsigned t = 0; t < A2_TRACKS; t++) {
		struct Writer w = { &disk->tracks[t], A2_TRACK_ROOM * 8 };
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

static bool readImage(struct A2Disk* disk, const uint8_t* data, size_t size, const char* name) {
	if (size >= 12 && (!memcmp(data, "WOZ1\xFF\n\r\n", 8) || !memcmp(data, "WOZ2\xFF\n\r\n", 8))) {
		return wozOpen(disk, data, size);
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
		madeTracks(disk, data, true, false);
		return true;
	}
	// Some images have a few bytes after the sectors
	if (size >= A2_SECTORS_SIZE && size < A2_SECTORS_SIZE + 512) {
		madeTracks(disk, data, false, prodos);
		return true;
	}
	// 400K or 800K of blocks
	if (size == A2_BLOCKS / 2 * A2_BLOCK_SIZE || (size >= A2_BLOCKS * A2_BLOCK_SIZE && size < A2_BLOCKS * A2_BLOCK_SIZE + 512)) {
		disk->blockCount = (uint32_t) (size / A2_BLOCK_SIZE);
		disk->blocks = malloc(disk->blockCount * (size_t) A2_BLOCK_SIZE);
		if (disk->blocks) {
			memcpy(disk->blocks, data, disk->blockCount * (size_t) A2_BLOCK_SIZE);
		}
		return disk->blocks != NULL;
	}
	return false;
}

// Its own memory, with a room for every track there could be
static bool makeRoom(struct A2Disk* disk) {
	memset(disk, 0, sizeof(*disk));
	memset(disk->map, 0xFF, sizeof(disk->map));
	disk->memory = calloc(A2_QUARTER_TRACKS, A2_TRACK_ROOM);
	for (int t = 0; disk->memory && t < A2_QUARTER_TRACKS; t++) {
		disk->tracks[t].bits = disk->memory + t * A2_TRACK_ROOM;
	}
	return disk->memory;
}

bool a2DiskOpen(struct A2Disk* disk, const uint8_t* data, size_t size, const char* name) {
	if (!makeRoom(disk)) {
		return false;
	}
	disk->bitTime = 32;
	if (!readImage(disk, data, size, name)) {
		a2DiskClose(disk);
		return false;
	}
	disk->sectors13 = has13Sectors(disk);
	disk->hash = 2166136261u;
	for (size_t i = 0; i < size; i++) {
		disk->hash = (disk->hash ^ data[i]) * 16777619u;
	}
	return true;
}

void a2DiskClose(struct A2Disk* disk) {
	if (disk->opened) {
		free(disk->opened->memory);
		free(disk->opened->blocks);
		free(disk->opened);
	}
	free(disk->memory);
	free(disk->blocks);
	memset(disk, 0, sizeof(*disk));
	memset(disk->map, 0xFF, sizeof(disk->map));
}

// Copies everything but the memory and the copy as opened
static void copyDisk(struct A2Disk* to, const struct A2Disk* from) {
	memcpy(to->memory, from->memory, (size_t) A2_QUARTER_TRACKS * A2_TRACK_ROOM);
	memcpy(to->map, from->map, sizeof(to->map));
	for (int t = 0; t < A2_QUARTER_TRACKS; t++) {
		to->tracks[t].count = from->tracks[t].count;
		to->tracks[t].changed = from->tracks[t].changed;
	}
}

static bool keepOpened(struct A2Disk* disk) {
	if (disk->opened) {
		return true;
	}
	struct A2Disk* copy = malloc(sizeof(*copy));
	if (!copy || !makeRoom(copy)) {
		free(copy);
		return false;
	}
	copyDisk(copy, disk);
	if (disk->blocks) {
		size_t const size = disk->blockCount * (size_t) A2_BLOCK_SIZE;
		copy->blocks = malloc(size);
		if (!copy->blocks) {
			free(copy->memory);
			free(copy);
			return false;
		}
		memcpy(copy->blocks, disk->blocks, size);
		memcpy(copy->badBlocks, disk->badBlocks, sizeof(copy->badBlocks));
	}
	disk->opened = copy;
	return true;
}

static uint32_t changedBlocks(const struct A2Disk* disk) {
	uint32_t count = 0;
	for (uint32_t b = 0; b < disk->blockCount; b++) {
		count += blockBit(disk->blocksChanged, b);
	}
	return count;
}

bool a2DiskReadBlock(const struct A2Disk* disk, uint32_t block, const uint8_t* marks, uint8_t* out) {
	if (block >= disk->blockCount) {
		return false;
	}
	const uint8_t* own = a2UsualMarks;
	if (blockBit(disk->badBlocks, block)) {
		unsigned i = 0;
		while (i < disk->oddCount && disk->oddBlocks[i].block != block) {
			i++;
		}
		if (i == disk->oddCount) {
			return false;
		}
		own = disk->oddBlocks[i].marks;
	}
	if (memcmp(marks, own, A2_MARKS)) {
		return false;
	}
	memcpy(out, disk->blocks + block * (size_t) A2_BLOCK_SIZE, A2_BLOCK_SIZE);
	return true;
}

bool a2DiskWriteBlock(struct A2Disk* disk, uint32_t block, const uint8_t* in) {
	if (disk->writeProtected || block >= disk->blockCount || !keepOpened(disk)) {
		return false;
	}
	memcpy(disk->blocks + block * (size_t) A2_BLOCK_SIZE, in, A2_BLOCK_SIZE);
	setBlockBit(disk->badBlocks, block, false);
	setBlockBit(disk->blocksChanged, block, true);
	return true;
}

static int changedCount(const struct A2Disk* disk) {
	int count = 0;
	for (int t = 0; t < A2_QUARTER_TRACKS; t++) {
		count += disk->tracks[t].changed;
	}
	return count;
}

struct A2Track* a2DiskWritten(struct A2Disk* disk, unsigned quarter) {
	if (!disk->memory || disk->writeProtected || quarter >= A2_QUARTER_TRACKS) {
		return NULL;
	}
	if (disk->map[quarter] != 0xFF && disk->tracks[disk->map[quarter]].changed) {
		return &disk->tracks[disk->map[quarter]];
	}
	if (changedCount(disk) >= A2_CHANGES || !keepOpened(disk)) {
		return NULL;
	}
	if (disk->map[quarter] == 0xFF) {
		unsigned slot = 0;
		while (slot < A2_QUARTER_TRACKS && disk->tracks[slot].count) {
			slot++;
		}
		if (slot == A2_QUARTER_TRACKS) {
			return NULL;
		}
		disk->tracks[slot].count = A2_BLANK_BITS;
		// The head reads it from a quarter track either side too
		for (unsigned q = quarter ? quarter - 1 : 0; q <= quarter + 1 && q < A2_QUARTER_TRACKS; q++) {
			if (disk->map[q] == 0xFF) {
				disk->map[q] = (uint8_t) slot;
			}
		}
	}
	struct A2Track* track = &disk->tracks[disk->map[quarter]];
	track->changed = true;
	return track;
}

bool a2DiskChanged(const struct A2Disk* disk) {
	return changedCount(disk) || changedBlocks(disk);
}

static void put32(uint8_t* p, uint32_t value) {
	for (int i = 0; i < 4; i++) {
		p[i] = (uint8_t) (value >> 8 * i);
	}
}

size_t a2DiskChangesMost(const struct A2Disk* disk) {
	return 8 + (disk->blocks ? disk->blockCount * (size_t) (2 + A2_BLOCK_SIZE) : (size_t) A2_CHANGES * (8 + A2_TRACK_ROOM));
}

size_t a2DiskChangesSize(const struct A2Disk* disk) {
	if (disk->blocks) {
		uint32_t const count = changedBlocks(disk);
		return count ? 8 + count * (size_t) (2 + A2_BLOCK_SIZE) : 0;
	}
	size_t size = 0;
	for (int t = 0; t < A2_QUARTER_TRACKS; t++) {
		if (disk->tracks[t].changed) {
			size += 8 + (disk->tracks[t].count + 7) / 8;
		}
	}
	return size ? 8 + size : 0;
}

// The disk's hash and how many tracks; then for each its number, the first quarter track it's under and how
// many, its count of bits, and them; or for each block its number and its bytes
bool a2DiskChangesSave(const struct A2Disk* disk, uint8_t* out, size_t size) {
	if (size < a2DiskChangesSize(disk)) {
		return false;
	}
	memset(out, 0, size);
	if (!a2DiskChanged(disk)) {
		return true;
	}
	put32(out, disk->hash);
	uint8_t* at = out + 8;
	if (disk->blocks) {
		put32(out + 4, changedBlocks(disk));
		for (uint32_t b = 0; b < disk->blockCount; b++) {
			if (blockBit(disk->blocksChanged, b)) {
				at[0] = (uint8_t) b;
				at[1] = (uint8_t) (b >> 8);
				memcpy(at + 2, disk->blocks + b * (size_t) A2_BLOCK_SIZE, A2_BLOCK_SIZE);
				at += 2 + A2_BLOCK_SIZE;
			}
		}
		return true;
	}
	for (int t = 0; t < A2_QUARTER_TRACKS; t++) {
		if (!disk->tracks[t].changed) {
			continue;
		}
		int first = 0, under = 0;
		while (first < A2_QUARTER_TRACKS && disk->map[first] != t) {
			first++;
		}
		while (first + under < A2_QUARTER_TRACKS && disk->map[first + under] == t) {
			under++;
		}
		at[0] = (uint8_t) t;
		at[1] = (uint8_t) first;
		at[2] = (uint8_t) under;
		put32(at + 4, disk->tracks[t].count);
		size_t const bytes = (disk->tracks[t].count + 7) / 8;
		memcpy(at + 8, disk->tracks[t].bits, bytes);
		at += 8 + bytes;
		out[4]++;
	}
	return true;
}

static bool blocksLoad(struct A2Disk* disk, const uint8_t* in, size_t size) {
	uint32_t const count = size >= 8 ? le32(in + 4) : 0;
	size_t const each = 2 + A2_BLOCK_SIZE;
	if (count && (le32(in) != disk->hash || count > disk->blockCount || (size - 8) / each < count)) {
		return false;
	}
	for (uint32_t i = 0; i < count; i++) {
		if (le16(in + 8 + i * each) >= disk->blockCount) {
			return false;
		}
	}
	if (count && !keepOpened(disk)) {
		return false;
	}
	for (uint32_t b = 0; disk->opened && b < disk->blockCount; b++) {
		if (blockBit(disk->blocksChanged, b)) {
			memcpy(disk->blocks + b * (size_t) A2_BLOCK_SIZE, disk->opened->blocks + b * (size_t) A2_BLOCK_SIZE, A2_BLOCK_SIZE);
			setBlockBit(disk->badBlocks, b, blockBit(disk->opened->badBlocks, b));
		}
	}
	memset(disk->blocksChanged, 0, sizeof(disk->blocksChanged));
	for (uint32_t i = 0; i < count; i++) {
		const uint8_t* const at = in + 8 + i * each;
		uint32_t const b = le16(at);
		memcpy(disk->blocks + b * (size_t) A2_BLOCK_SIZE, at + 2, A2_BLOCK_SIZE);
		setBlockBit(disk->badBlocks, b, false);
		setBlockBit(disk->blocksChanged, b, true);
	}
	return true;
}

bool a2DiskChangesLoad(struct A2Disk* disk, const uint8_t* in, size_t size) {
	if (disk->blocks) {
		return blocksLoad(disk, in, size);
	}
	unsigned const count = size >= 8 ? in[4] : 0;
	if (count && (le32(in) != disk->hash || count > A2_CHANGES)) {
		return false;
	}
	// All looked at before any is taken
	bool taken[A2_QUARTER_TRACKS] = { false };
	const uint8_t* at = in + 8;
	size_t left = count ? size - 8 : 0;
	for (unsigned i = 0; i < count; i++) {
		if (left < 8) {
			return false;
		}
		uint32_t const bits = le32(at + 4);
		size_t const bytes = ((size_t) bits + 7) / 8;
		if (at[0] >= A2_QUARTER_TRACKS || taken[at[0]] || at[1] + at[2] > A2_QUARTER_TRACKS || !bits || bits > A2_TRACK_ROOM * 8 || left - 8 < bytes) {
			return false;
		}
		taken[at[0]] = true;
		at += 8 + bytes;
		left -= 8 + bytes;
	}
	if (count && !keepOpened(disk)) {
		return false;
	}
	if (disk->opened) {
		memcpy(disk->map, disk->opened->map, sizeof(disk->map));
		for (int t = 0; t < A2_QUARTER_TRACKS; t++) {
			if (disk->tracks[t].changed && !taken[t]) {
				disk->tracks[t].count = disk->opened->tracks[t].count;
				disk->tracks[t].changed = false;
				memcpy(disk->tracks[t].bits, disk->opened->tracks[t].bits, A2_TRACK_ROOM);
			}
		}
	}
	at = in + 8;
	for (unsigned i = 0; i < count; i++) {
		struct A2Track* track = &disk->tracks[at[0]];
		track->count = le32(at + 4);
		track->changed = true;
		size_t const bytes = (track->count + 7) / 8;
		memcpy(track->bits, at + 8, bytes);
		memset(disk->map + at[1], at[0], at[2]);
		at += 8 + bytes;
	}
	return true;
}
