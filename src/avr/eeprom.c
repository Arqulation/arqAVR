/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "avr/eeprom.h"

#include <stdbool.h>

unsigned eepromControl(struct Eeprom* e, uint8_t* memory, unsigned size, uint8_t* r, uint8_t v, uint64_t now, uint32_t hz) {
	unsigned const at = (unsigned) (r[2] | r[3] << 8) & (size - 1);
	bool const busy = now < e->done;
	unsigned halted = 0;
	r[0] = busy ? (uint8_t) ((r[0] & 0x30) | (v & 8)) : v & 0x38;
	if (v & 2 && !busy && now < e->armed) {
		// Erased and written, only erased, or only written (which can but clear bits)
		unsigned const mode = v >> 4 & 3;
		memory[at] = mode == 1 ? 0xFF : mode == 2 ? memory[at] & r[1] : r[1];
		e->done = now + (uint64_t) hz * (mode ? 18 : 34) / 10000;  // 1.8 and 3.4 ms
		e->armed = 0;
		halted = 2;
	} else if (v & 4) {
		e->armed = now + 5;
	}
	if (v & 1 && !busy) {
		r[1] = memory[at];
		halted += 4;
	}
	return halted;
}

uint8_t eepromStatus(const struct Eeprom* e, uint8_t control, uint64_t now) {
	return (uint8_t) (control | (now < e->done ? 2 : 0) | (now < e->armed ? 4 : 0));
}
