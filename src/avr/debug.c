/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "avr/debug.h"

#include <string.h>

bool avrDebugStops(struct AvrDebug* d, const struct Avr* cpu, const uint8_t* data, const struct AvrCode* code, uint32_t mask) {
	if (d->stopped) {
		return true;
	}
	if (d->pass) {
		d->pass = false;
		return false;
	}
	if (cpu->asleep) {
		return false;
	}
	for (unsigned i = 0; i < d->watchCount; i++) {
		if (memcmp(data + d->watches[i].at, d->watches[i].was, d->watches[i].length)) {
			memcpy(d->watches[i].was, data + d->watches[i].at, d->watches[i].length);
			d->watched = (int) i;
			return d->stopped = true;
		}
	}
	uint16_t const pc = (uint16_t) (cpu->pc & mask >> 1);
	d->stopped = d->stepping || code[pc].op == AVR_BREAK;
	for (unsigned i = 0; i < d->breakCount; i++) {
		d->stopped |= d->breaks[i] == pc;
	}
	return d->stopped;
}

void avrDebugGo(struct AvrDebug* d, const uint8_t* data, bool step) {
	d->stopped = false;
	d->stepping = step;
	d->pass = true;
	d->watched = -1;
	for (unsigned i = 0; i < d->watchCount; i++) {
		memcpy(d->watches[i].was, data + d->watches[i].at, d->watches[i].length);
	}
}
