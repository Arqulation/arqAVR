/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "arduboy/ssd1306.h"

#include <string.h>

// The reset values are the data sheet's, section 10.1; the RAM keeps what it had.
void ssdReset(struct Ssd1306* d) {
	uint8_t ram[8][128];
	memcpy(ram, d->ram, sizeof(ram));
	memset(d, 0, sizeof(*d));
	memcpy(d->ram, ram, sizeof(ram));
	d->addressing = 2;
	d->columnEnd = 127;
	d->pageEnd = 7;
	d->multiplex = 63;
	d->contrast = 0x7F;
	d->clock = 0x80;
	d->precharge = 0x22;
}

static uint8_t arguments(uint8_t command) {
	switch (command) {
	case 0x20: case 0x81: case 0x8D: case 0xA8: case 0xD3: case 0xD5: case 0xD9: case 0xDA: case 0xDB:
		return 1;
	case 0x21: case 0x22: case 0xA3:
		return 2;
	case 0x29: case 0x2A:
		return 5;
	case 0x26: case 0x27:
		return 6;
	default:
		return 0;
	}
}

static void act(struct Ssd1306* d, uint8_t c) {
	const uint8_t* const a = d->args;
	if (c < 0x10) {
		d->column = (d->column & 0x70) | c;
	} else if (c < 0x20) {
		d->column = (uint8_t) ((d->column & 15) | (c & 7) << 4);
	} else if (c >= 0x40 && c < 0x80) {
		d->startLine = c & 63;
	} else if (c >= 0xB0 && c < 0xB8) {
		d->page = c & 7;
	} else if (c >= 0xC0 && c < 0xD0) {
		d->remapRows = c & 8;
	} else {
		switch (c) {
		case 0x20:
			d->addressing = (a[0] & 3) > 2 ? 2 : a[0] & 3;
			break;
		case 0x21:
			d->column = d->columnStart = a[0] & 127;
			d->columnEnd = a[1] & 127;
			break;
		case 0x22:
			d->page = d->pageStart = a[0] & 7;
			d->pageEnd = a[1] & 7;
			break;
		case 0x81: d->contrast = a[0]; break;
		case 0xA0: case 0xA1: d->remapColumns = c & 1; break;
		case 0xA4: case 0xA5: d->allOn = c & 1; break;
		case 0xA6: case 0xA7: d->inverted = c & 1; break;
		case 0xA8: d->multiplex = (a[0] & 63) < 15 ? d->multiplex : a[0] & 63; break;
		case 0xAE: case 0xAF: d->on = c & 1; break;
		case 0xD3: d->offset = a[0] & 63; break;
		case 0xD5: d->clock = a[0]; break;
		case 0xD9: d->precharge = a[0]; break;
		default: break;  // scrolling is to come; the rest changes nothing seen
		}
	}
}

void ssdCommand(struct Ssd1306* d, uint8_t v) {
	if (!d->need) {
		d->command = v;
		d->need = arguments(v);
		d->got = 0;
	} else {
		d->args[d->got++] = v;
		d->need--;
	}
	if (!d->need) {
		act(d, d->command);
	}
}

void ssdData(struct Ssd1306* d, uint8_t v) {
	// The column's remapping is made as the data is written: what is there already stays
	d->ram[d->page][d->remapColumns ? 127 - d->column : d->column] = v;
	bool const lastColumn = d->column == d->columnEnd, lastPage = d->page == d->pageEnd;
	if (d->addressing == 2) {
		d->column = (d->column + 1) & 127;
	} else if (d->addressing == 0) {
		d->column = lastColumn ? d->columnStart : (d->column + 1) & 127;
		if (lastColumn) {
			d->page = lastPage ? d->pageStart : (d->page + 1) & 7;
		}
	} else {
		d->page = lastPage ? d->pageStart : (d->page + 1) & 7;
		if (lastPage) {
			d->column = lastColumn ? d->columnStart : (d->column + 1) & 127;
		}
	}
}

void ssdPicture(const struct Ssd1306* d, uint8_t out[64][128]) {
	for (unsigned com = 0; com < 64; com++) {
		uint8_t* const line = out[63 - com];
		if (!d->on || com > d->multiplex) {
			memset(line, 0, 128);
			continue;
		}
		// The row this COM shows: scanned from the last with remapping, moved by the offset and start line
		unsigned const scan = ((d->remapRows ? d->multiplex - com : com) + d->offset) & 63;
		unsigned const row = (scan + d->startLine) & 63;
		const uint8_t* const ram = d->ram[row >> 3];
		for (unsigned x = 0; x < 128; x++) {
			bool const lit = d->allOn || (ram[127 - x] >> (row & 7) & 1) != d->inverted;
			line[x] = lit ? 255 : 0;
		}
	}
}

void ssdLoaded(struct Ssd1306* d) {
	d->column &= 127;
	d->columnStart &= 127;
	d->columnEnd &= 127;
	d->page &= 7;
	d->pageStart &= 7;
	d->pageEnd &= 7;
	d->startLine &= 63;
	d->offset &= 63;
	d->multiplex &= 63;
	d->addressing = d->addressing > 2 ? 2 : d->addressing;
	if (d->need && (d->got >= 6 || d->need > 6 - d->got)) {
		d->need = d->got = 0;
	}
}
