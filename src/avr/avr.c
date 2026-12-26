/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "avr/avr.h"

uint8_t avrOps[0x10000];

void avrMakeOps(void) {
	static const struct { uint16_t mask, value; } ops[AVR_OP_COUNT] = {
#define AVR_ROW(name, mask, value) [AVR_##name] = { mask, value },
		AVR_OPS(AVR_ROW)
#undef AVR_ROW
	};
	for (unsigned op = 0; op < 0x10000; op++) {
		avrOps[op] = AVR_RESERVED;
		for (unsigned i = 1; i < AVR_OP_COUNT; i++) {
			if ((op & ops[i].mask) == ops[i].value) {
				avrOps[op] = (uint8_t) i;
				break;
			}
		}
	}
}
