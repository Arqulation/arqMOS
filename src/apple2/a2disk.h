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

enum { A2_QUARTER_TRACKS = 160, A2_TRACKS = 35, A2_TRACK_BYTES = 6656, A2_SECTORS_SIZE = 143360 };
// The room a track has, and how many tracks can be changed: more than any format has
enum { A2_TRACK_ROOM = 8192, A2_CHANGES = 40, A2_BLANK_BITS = 51200 };
// The changed tracks as bytes: a fixed size, for save states
enum { A2_CHANGES_SIZE = 8 + A2_CHANGES * (8 + A2_TRACK_ROOM) };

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
	bool sectors13;                  // DOS 3.2's format, which only its own boot ROM starts
	uint8_t* memory;                 // A2_TRACK_ROOM for each of tracks
	struct A2Disk* opened;           // as it was opened, once it's been changed
	uint32_t hash;                   // of the disk as opened
};

// name's extension tells sector orders apart. False if it isn't a 5.25-inch disk.
bool a2DiskOpen(struct A2Disk* disk, const uint8_t* data, size_t size, const char* name);
void a2DiskClose(struct A2Disk* disk);
// The track under a quarter track, to be written: a blank one where there was none. NULL when it can't be.
struct A2Track* a2DiskWritten(struct A2Disk* disk, unsigned quarter);
bool a2DiskChanged(const struct A2Disk* disk);
// The changed tracks out, and in again over the disk as it was opened. False for another disk's or damaged ones,
// and the disk is then as it was opened.
void a2DiskSave(const struct A2Disk* disk, uint8_t out[A2_CHANGES_SIZE]);
bool a2DiskLoad(struct A2Disk* disk, const uint8_t in[A2_CHANGES_SIZE]);

#endif
