/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "arduboy/ssd1306.h"
#include "avr/loaded.h"

#include <math.h>
#include <string.h>

// The reset values are the data sheet's, section 10.1; the RAM keeps what it had,
// and what was driven stays driven.
void ssdReset(struct Ssd1306* d) {
	struct Ssd1306 const was = *d;
	memset(d, 0, sizeof(*d));
	memcpy(d->ram, was.ram, sizeof(d->ram));
	memcpy(d->scans, was.scans, sizeof(d->scans));
	memcpy(d->light, was.light, sizeof(d->light));
	d->next = was.next;
	d->scan = was.scan;
	d->row = was.row;
	d->areaRows = 64;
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

// Which row of the RAM a COM shows: scanned from the last with remapping, moved by the offset and start
// line, and by what the scroll area has gone
static unsigned rowOf(const struct Ssd1306* d, unsigned com) {
	unsigned const scan = ((d->remapRows ? d->multiplex - com : com) + d->offset) & 63;
	unsigned const row = (scan + d->startLine) & 63, in = row - d->areaTop;
	return d->scrolled && in < d->areaRows ? (d->areaTop + (in + d->scrolled) % d->areaRows) & 63 : row;
}

static void drive(struct Ssd1306* d, unsigned com) {
	uint8_t* const out = d->scans[d->scan][com];
	memset(out, 0, 16);
	d->light[d->scan][com] = d->contrast;
	if (!d->on || com > d->multiplex) {
		return;
	}
	unsigned const row = rowOf(d, com);
	const uint8_t* const ram = d->ram[row >> 3];
	if (d->allOn) {
		memset(out, 0xFF, 16);
		return;
	}
	for (unsigned x = 0; x < 16; x++) {
		// Eight segments' bits of the row, brought together by a multiplication
		uint64_t eight = 0;
		for (unsigned i = 0; i < 8; i++) {
			eight |= (uint64_t) ram[x * 8 + i] << 8 * i;
		}
		eight = eight >> (row & 7) & 0x0101010101010101;
		out[x] = (uint8_t) ((eight * 0x0102040810204080 >> 56) ^ (d->inverted ? 0xFF : 0));
	}
}

static void scrollStep(struct Ssd1306* d) {
	for (unsigned page = d->scrollFirst; page <= d->scrollLast; page++) {
		uint8_t* const p = d->ram[page];
		if (d->scrollColumns > 0) {
			uint8_t const last = p[127];
			memmove(p + 1, p, 127);
			p[0] = last;
		} else {
			uint8_t const first = p[0];
			memmove(p, p + 1, 127);
			p[127] = first;
		}
	}
	d->scrolled = d->areaRows ? (uint8_t) ((d->scrolled + d->scrollRows) % d->areaRows) : 0;
}

// The oscillator by command D5h. The data sheet has 370 kHz for its reset setting, 8, and only says that
// more is faster. For 15, owners' measurements: three Arduboys at 134.7 to 138.3 refreshes a second (569 to
// 584 kHz, if at the usual precharge), another's at 165 to 170 with a short one (560 to 577). The rest is a
// line through both.
static uint32_t oscillator(uint8_t setting) {
	return (uint32_t) (370000 + (setting - 8) * 200000 / 7);
}

void ssdRun(struct Ssd1306* d, uint64_t now, uint32_t hz) {
	if (now < d->next) {
		return;
	}
	// Section 8.3: a row is phase 1, phase 2 and a pulse of 50 clocks
	unsigned const clocks = ((d->clock & 15) + 1u) * ((d->precharge & 15) + (d->precharge >> 4) + 50u);
	uint32_t const cycles = (uint32_t) ((uint64_t) hz * clocks / oscillator(d->clock >> 4));
	static const uint16_t every[8] = { 5, 64, 128, 256, 3, 4, 25, 2 };
	while (d->next <= now) {
		drive(d, d->row);
		d->next += cycles;
		if (d->row++ < d->multiplex) {
			continue;
		}
		for (unsigned com = d->row; com < 64; com++) {
			memset(d->scans[d->scan][com], 0, 16);
		}
		d->row = 0;
		d->scan = (d->scan + 1) % SSD1306_SCANS;
		if (d->scrolling && ++d->scrollWait >= every[d->scrollEvery]) {
			d->scrollWait = 0;
			scrollStep(d);
		}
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
		case 0x26: case 0x27: case 0x29: case 0x2A:
			d->scrollColumns = c == 0x26 || c == 0x29 ? 1 : -1;
			d->scrollFirst = a[1] & 7;
			d->scrollEvery = a[2] & 7;
			d->scrollLast = a[3] & 7;
			d->scrollRows = c >= 0x29 ? a[4] & 63 : 0;
			break;
		case 0x2E: case 0x2F:
			// Stopped, the rows are back in their places: the data sheet has the RAM rewritten then
			d->scrolling = c & 1;
			d->scrollWait = 0;
			d->scrolled = d->scrolling ? d->scrolled : 0;
			break;
		case 0xA3:
			d->areaTop = a[0] & 63;
			d->areaRows = (a[1] & 127) > 64 ? 64 : a[1] & 127;
			d->scrolled = 0;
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
		default: break;  // the rest changes nothing seen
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

// Section 8.7: a dot's current, and so its light, goes with the contrast. At 0 the panel is dim, not dark.
#define WHITE (0xCF + 1)

static uint8_t level(unsigned light, unsigned blend) {
	static uint8_t levels[WHITE + 1];
	if (!levels[WHITE]) {
		for (unsigned i = 0; i <= WHITE; i++) {
			levels[i] = (uint8_t) lrintf(255 * powf((float) i / WHITE, 1 / 2.2f));
		}
	}
	unsigned const mean = light / blend;
	return levels[mean > WHITE ? WHITE : mean];
}

void ssdPicture(const struct Ssd1306* d, unsigned blend, uint8_t out[64][128]) {
	uint8_t const white = level(d->contrast + 1u, 1);
	for (unsigned com = 0; com < 64; com++) {
		uint8_t* const line = out[63 - com];
		if (blend) {
			// The rows before the next one have been driven in this scan, the others in the one before
			uint16_t light[128] = { 0 };
			unsigned const last = d->scan + SSD1306_SCANS - (com >= d->row);
			for (unsigned i = 0; i < blend; i++) {
				unsigned const scan = (last - i) % SSD1306_SCANS, each = d->light[scan][com] + 1u;
				const uint8_t* const bits = d->scans[scan][com];
				for (unsigned x = 0; x < 128; x++) {
					light[x] = (uint16_t) (light[x] + (bits[x >> 3] >> (x & 7) & 1) * each);
				}
			}
			for (unsigned x = 0; x < 128; x++) {
				line[x] = level(light[127 - x], blend);
			}
			continue;
		}
		if (!d->on || com > d->multiplex) {
			memset(line, 0, 128);
			continue;
		}
		unsigned const row = rowOf(d, com);
		const uint8_t* const ram = d->ram[row >> 3];
		for (unsigned x = 0; x < 128; x++) {
			bool const lit = d->allOn || (ram[127 - x] >> (row & 7) & 1) != d->inverted;
			line[x] = lit ? white : 0;
		}
	}
}

unsigned ssdFlicker(const struct Ssd1306* d) {
	unsigned count = 0;
	for (unsigned com = 0; com < 64; com++) {
		for (unsigned half = 0; half < 16; half += 8) {
			uint64_t last, ones = 0, twos = 0, three = 0;
			memcpy(&last, d->scans[(d->scan + 1) % SSD1306_SCANS][com] + half, 8);
			for (unsigned i = 2; i < SSD1306_SCANS; i++) {
				uint64_t now;
				memcpy(&now, d->scans[(d->scan + i) % SSD1306_SCANS][com] + half, 8);
				// Each dot's changes, counted across the bits
				uint64_t const turned = now ^ last;
				three |= twos & turned;
				twos |= ones & turned;
				ones ^= turned;
				last = now;
			}
			for (; three; three &= three - 1) {
				count++;
			}
		}
	}
	return count;
}

// What moves turns few dots that often: of the library's 547 files, 7 flicker, with 477 dots a frame and more,
// and the next has 68.
unsigned ssdAutoBlend(const struct Ssd1306* d, uint8_t* score) {
	unsigned const on = *score & 0x80, points = *score & 0x7F;
	unsigned const now = ssdFlicker(d) >= 150 ? (points + 2 > 60 ? 60 : points + 2) : points ? points - 1 : 0;
	bool const blend = on ? now > 0 : now >= 20;
	*score = (uint8_t) (now | (blend ? 0x80 : 0));
	return blend ? 4 : 0;
}

void ssdLoaded(struct Ssd1306* d, uint64_t now) {
	d->column &= 127;
	d->columnStart &= 127;
	d->columnEnd &= 127;
	d->page &= 7;
	d->pageStart &= 7;
	d->pageEnd &= 7;
	d->startLine &= 63;
	d->offset &= 63;
	d->multiplex &= 63;
	loadedBool(&d->on);
	loadedBool(&d->allOn);
	loadedBool(&d->inverted);
	loadedBool(&d->remapColumns);
	loadedBool(&d->remapRows);
	loadedBool(&d->scrolling);
	d->row &= 63;
	d->scan %= SSD1306_SCANS;
	d->scrollFirst &= 7;
	d->scrollLast &= 7;
	d->scrollEvery &= 7;
	d->areaTop &= 63;
	d->areaRows = d->areaRows > 64 ? 64 : d->areaRows;
	// At most one row's time ahead: the slowest is 16 * 80 clocks of the slowest oscillator
	if (d->next > now + 1000000 || now > d->next + 1000000) {
		d->next = now;
	}
	d->addressing = d->addressing > 2 ? 2 : d->addressing;
	if (d->need && (d->got >= 6 || d->need > 6 - d->got)) {
		d->need = d->got = 0;
	}
}
