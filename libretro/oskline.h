/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#ifndef ARQ_MOS_OSKLINE_H
#define ARQ_MOS_OSKLINE_H

// The on-screen keyboard over a machine's picture, with the line being typed kept in sight: when the keyboard would
// cover it, the picture moves up (or down, for a keyboard at the top) by what's needed.

#include "osk.h"

// The keyboard's options that every machine's has: how two thumbs type, with which buttons, its opacity and its place
void oskReadOptions(retro_environment_t environ_cb);
// `line` is where the line being typed ends, in rows of the picture, or 0 for none; `draw` draws the picture anew
void oskDrawBeside(uint16_t* video, unsigned width, unsigned height, unsigned line, void (*draw)(unsigned width, unsigned height));

#endif
