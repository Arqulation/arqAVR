/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef AVR_LOADED_H
#define AVR_LOADED_H

#include "avr/avr.h"

#include <string.h>

// For a state that was just loaded, and may be damaged.

// A bool of any byte but 0 and 1 isn't one C can read: 1 for all of those
static inline void loadedBool(bool* b) {
	uint8_t v;
	memcpy(&v, b, 1);
	*b = v != 0;
}

static inline int32_t loadedWithin(int32_t v, int32_t most) {
	return v > most ? most : v < -most ? -most : v;
}

static inline void avrLoaded(struct Avr* c) {
	loadedBool(&c->hold);
	loadedBool(&c->asleep);
	// Far beyond any play, and far enough from the end for sums with it
	c->cycles &= ((uint64_t) 1 << 56) - 1;
}

#endif
