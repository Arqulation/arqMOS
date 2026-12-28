/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once

#include <stdint.h>
#ifdef __ARM_NEON
#include <arm_neon.h>
#endif

// A picture's colour numbers, 0 to 15 (only their low four bits count), as RGB565
static inline void colorsPut(uint16_t* to, const uint8_t* from, unsigned n, const uint16_t colors[16]) {
	unsigned i = 0;
#ifdef __ARM_NEON
	uint8x8x2_t const t0 = vuzp_u8(vreinterpret_u8_u16(vld1_u16(colors)), vreinterpret_u8_u16(vld1_u16(colors + 4)));
	uint8x8x2_t const t1 = vuzp_u8(vreinterpret_u8_u16(vld1_u16(colors + 8)), vreinterpret_u8_u16(vld1_u16(colors + 12)));
	uint8x8x2_t const low = { { t0.val[0], t1.val[0] } }, high = { { t0.val[1], t1.val[1] } };
	for (; i + 8 <= n; i += 8) {
		uint8x8_t const at = vand_u8(vld1_u8(from + i), vdup_n_u8(15));
		uint8x8x2_t const v = vzip_u8(vtbl2_u8(low, at), vtbl2_u8(high, at));
		vst1_u8((uint8_t*) (to + i), v.val[0]);
		vst1_u8((uint8_t*) (to + i + 4), v.val[1]);
	}
#endif
	for (; i < n; i++) {
		to[i] = colors[from[i] & 15];
	}
}
