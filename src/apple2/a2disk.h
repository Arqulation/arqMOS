/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef ARQ_MOS_A2DISK_H
#define ARQ_MOS_A2DISK_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// A 5.25-inch Apple II disk as its drive's head reads it: for each quarter track, a ring of bits. Opens
// .woz (both versions), .nib, .dsk, .do and .po, and .2mg around the last three. The image itself is never
// changed: what a machine writes stays here, and goes out and comes back as the changed tracks.
//
// A 3.5-inch disk, from the same kinds of file, is its blocks instead, as its drive gives them to the computer.

enum { A2_QUARTER_TRACKS = 160, A2_TRACKS = 35, A2_TRACK_BYTES = 6656, A2_SECTORS_SIZE = 143360 };
// The room a track has, and how many tracks can be changed: more than any format has
enum { A2_TRACK_ROOM = 8192, A2_CHANGES = 40, A2_BLANK_BITS = 51200 };

// A 3.5-inch disk's
enum { A2_BLOCKS = 1600, A2_BLOCK_SIZE = 512, A2_MARKS = 6, A2_ODD_BLOCKS = 16 };
// The bytes before a sector's number and before its data, as an ordinary disk has them
extern const uint8_t a2UsualMarks[A2_MARKS];

enum { A2_FOR_II = 1, A2_FOR_II_PLUS = 2, A2_FOR_IIE = 4, A2_FOR_IIC = 8, A2_FOR_IIE_ENHANCED = 16 };

struct A2Track {
	uint8_t* bits;   // the first in bit 7 of the first byte
	uint32_t count;
	bool changed;
};

struct A2Disk {
	struct A2Track tracks[A2_QUARTER_TRACKS];
	uint8_t map[A2_QUARTER_TRACKS];  // which of tracks is under each quarter track; 0xFF for none
	uint8_t bitTime;                 // a bit's length in 125 ns units, 32 on an ordinary disk
	bool writeProtected;
	uint16_t machines;               // the models it's for, as .woz has them (A2_FOR_*); 0 when it doesn't say
	bool sectors13;                  // DOS 3.2's format, which only its own boot ROM starts
	uint8_t* memory;                 // A2_TRACK_ROOM for each of tracks
	// A 3.5-inch disk's blocks (else NULL), those that can't be read, and those written
	uint8_t* blocks;
	uint32_t blockCount;
	uint8_t badBlocks[A2_BLOCKS / 8], blocksChanged[A2_BLOCKS / 8];
	// Those of the bad ones that can be read once the drive looks for their own marks
	struct {
		uint16_t block;
		uint8_t marks[A2_MARKS];
	} oddBlocks[A2_ODD_BLOCKS];
	unsigned oddCount;
	struct A2Disk* opened;           // as it was opened, once it's been changed
	uint32_t hash;                   // of the disk as opened
};

// name's extension tells sector orders apart. False if it isn't a disk of either size.
bool a2DiskOpen(struct A2Disk* disk, const uint8_t* data, size_t size, const char* name);
void a2DiskClose(struct A2Disk* disk);
// The track under a quarter track, to be written: a blank one where there was none. NULL when it can't be.
struct A2Track* a2DiskWritten(struct A2Disk* disk, unsigned quarter);
// The byte on a disk that stands for six bits
uint8_t a2DiskCode(unsigned six);
// A block of a 3.5-inch disk; false when it can't be read or written. marks are those the drive looks for.
bool a2DiskReadBlock(const struct A2Disk* disk, uint32_t block, const uint8_t* marks, uint8_t* out);
bool a2DiskWriteBlock(struct A2Disk* disk, uint32_t block, const uint8_t* in);
bool a2DiskChanged(const struct A2Disk* disk);
// The changed tracks or blocks as bytes: their size now (0 with none), the most they can take, and out into and in from that
// many. Loading puts the rest back as they were opened. False for another disk's or damaged ones, and nothing is
// changed then.
size_t a2DiskChangesSize(const struct A2Disk* disk);
size_t a2DiskChangesMost(const struct A2Disk* disk);
bool a2DiskChangesSave(const struct A2Disk* disk, uint8_t* out, size_t size);
bool a2DiskChangesLoad(struct A2Disk* disk, const uint8_t* in, size_t size);

#endif
