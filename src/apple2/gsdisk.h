/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef ARQ_MOS_GSDISK_H
#define ARQ_MOS_GSDISK_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// A 3.5-inch disk as the IIGS's drive reads it: a ring of bits for each side of each track. From a .woz as it is, or
// made from the blocks of the kinds a2disk.h opens. The image itself is never changed.

enum { GS_TRACKS = 160 };

struct GsTrack {
	uint8_t* bits;   // the first in bit 7 of the first byte
	uint32_t count;
	uint8_t* original;   // as the image has them, once something's been written
};

struct GsDisk {
	struct GsTrack tracks[GS_TRACKS];  // the track times two, and the side
	bool writeProtected, twoSides;
	uint32_t hash;                     // of the image
};

bool gsDiskOpen(struct GsDisk* disk, const uint8_t* data, size_t size, const char* name);
void gsDiskClose(struct GsDisk* disk);
// To call before a track's bits are written to; false when there's no memory to keep the image's own
bool gsDiskWrite(struct GsTrack* track);

// What's been written since the image, to keep apart from it: the tracks that aren't as they were, whole
bool gsDiskChanged(const struct GsDisk* disk);
size_t gsDiskChangesSize(const struct GsDisk* disk);
size_t gsDiskChangesMost(const struct GsDisk* disk);
bool gsDiskChangesSave(const struct GsDisk* disk, uint8_t* out, size_t size);
bool gsDiskChangesLoad(struct GsDisk* disk, const uint8_t* in, size_t size);

#endif
