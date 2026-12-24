/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef ARQ_MOS_A2DISK_H
#define ARQ_MOS_A2DISK_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// A 5.25-inch Apple II disk as its drive's head reads it: for each quarter track, a ring of bits. Opens
// .woz (both versions), .nib, .dsk, .do and .po, and .2mg around the last three. The image is copied and
// never changed.

enum { A2_QUARTER_TRACKS = 160, A2_TRACKS = 35, A2_TRACK_BYTES = 6656, A2_SECTORS_SIZE = 143360 };

struct A2Track {
	uint8_t* bits;   // the first in bit 7 of the first byte
	uint32_t count;
};

struct A2Disk {
	struct A2Track tracks[A2_QUARTER_TRACKS];
	uint8_t map[A2_QUARTER_TRACKS];  // which of tracks is under each quarter track; 0xFF for none
	uint8_t bitTime;                 // a bit's length in 125 ns units, 32 on an ordinary disk
	bool writeProtected;
	bool sectors13;                  // DOS 3.2's format, which only its own boot ROM starts
	uint8_t* memory;
};

// name's extension tells sector orders apart. False if it isn't a 5.25-inch disk.
bool a2DiskOpen(struct A2Disk* disk, const uint8_t* data, size_t size, const char* name);
void a2DiskClose(struct A2Disk* disk);

#endif
