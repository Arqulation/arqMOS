/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#include "oskline.h"
#include "options.h"

#include <stdlib.h>
#include <string.h>

void oskReadOptions(retro_environment_t environ_cb) {
	oskPadThumbs(optionIs(environ_cb, "arq_mos_osk_thumbs", "buttons"));
	const char* const opacity = optionValue(environ_cb, "arq_mos_osk_opacity");
	int const percent = opacity ? atoi(opacity) : 0;
	oskOpacity(percent >= 10 && percent <= 100 ? (unsigned) percent : 50);
	oskAtTop(optionIs(environ_cb, "arq_mos_osk_place", "top"));
	oskTypeWith(optionIs(environ_cb, "arq_mos_osk_type", "l_r") ? OSK_TYPE_L_R
		: optionIs(environ_cb, "arq_mos_osk_type", "l2_r2") ? OSK_TYPE_L2_R2 : OSK_TYPE_AUTO);
}

void oskDrawBeside(uint16_t* video, unsigned width, unsigned height, unsigned line, void (*draw)(unsigned width, unsigned height)) {
	// The tallest line of text, in rows
	enum { LINE_MOST = 20 };
	unsigned const edge = oskDraw(video, width, width, height);
	if (!line || line > height || !oskOpen()) {
		return;
	}
	bool const atTop = oskIsAtTop();
	unsigned const start = line > LINE_MOST ? line - LINE_MOST : 0;
	unsigned const by = atTop ? (start < edge ? edge - start : 0) : line > edge ? line - edge : 0;
	if (!by) {
		return;
	}
	draw(width, height);
	size_t const kept = (size_t) (height - by) * width, moved = (size_t) by * width;
	memmove(atTop ? video + moved : video, atTop ? video : video + moved, kept * sizeof(*video));
	memset(atTop ? video : video + kept, 0, moved * sizeof(*video));
	oskDraw(video, width, width, height);
}
