/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#ifndef ARQ_MOS_OSKLINE_H
#define ARQ_MOS_OSKLINE_H

// The on-screen keyboard over a computer's picture, with the line being typed kept in sight above it: when the keyboard
// would cover it, the picture moves up by what's needed. `line` is where that line ends, in rows of the picture, or 0.

#include "osk.h"

#include <string.h>

static inline void oskDrawBelow(uint16_t* video, unsigned width, unsigned height, unsigned line, void (*draw)(unsigned width, unsigned height)) {
	unsigned const top = oskDraw(video, width, width, height);
	if (line <= top || line > height) {
		return;
	}
	unsigned const up = line - top;
	draw(width, height);
	memmove(video, video + (size_t) up * width, (size_t) (height - up) * width * sizeof(*video));
	memset(video + (size_t) (height - up) * width, 0, (size_t) up * width * sizeof(*video));
	oskDraw(video, width, width, height);
}

#endif
