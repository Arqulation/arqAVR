/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "uzebox/spiram.h"

#include <string.h>

enum { WRITE_MODE = 1, WRITE = 2, READ = 3, READ_MODE = 5 };
enum { MODE_BYTE = 0, MODE_SEQUENTIAL = 0x40, MODE_PAGE = 0x80 };

void spiRamReset(struct SpiRam* r) {
	memset(r, 0, sizeof(*r));
	r->mode = MODE_SEQUENTIAL;
}

void spiRamSelect(struct SpiRam* r, bool selected) {
	if (selected && !r->selected) {
		r->count = 0;
	}
	r->selected = selected;
}

uint8_t spiRamByte(struct SpiRam* r, uint8_t in) {
	if (!r->count) {
		r->command = in;
		r->count = 1;
		return 0xFF;
	}
	if (r->command == READ_MODE) {
		return r->mode;
	}
	if (r->command == WRITE_MODE) {
		if (r->count == 1) {
			r->mode = in & 0xC0;
			r->count = 2;
		}
		return 0xFF;
	}
	if (r->command != READ && r->command != WRITE) {
		return 0xFF;
	}
	if (r->count < 4) {
		r->address = (r->address << 8 | in) & (SPIRAM_SIZE - 1);
		r->count++;
		return 0xFF;
	}
	uint32_t const at = r->address & (SPIRAM_SIZE - 1);
	uint8_t const out = r->command == READ ? r->bytes[at] : 0xFF;
	if (r->command == WRITE) {
		r->bytes[at] = in;
	}
	if (r->mode == MODE_PAGE) {
		r->address = (at & ~31u) | ((at + 1) & 31);
	} else if (r->mode != MODE_BYTE) {
		r->address = (at + 1) & (SPIRAM_SIZE - 1);
	}
	return out;
}
