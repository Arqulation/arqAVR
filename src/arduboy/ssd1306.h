/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef SSD1306_H
#define SSD1306_H

#include <stdbool.h>
#include <stdint.h>

// Solomon Systech's SSD1306, the 128x64 one-bit display controller, by its data sheet (Rev 1.1).

struct Ssd1306 {
	uint8_t ram[8][128];  // by page and segment: a byte is 8 dots down, bit 0 first
	uint8_t command, need, got;  // the command waiting for its arguments
	uint8_t args[6];
	uint8_t addressing;   // 0 horizontal, 1 vertical, 2 by page
	uint8_t column, page, columnStart, columnEnd, pageStart, pageEnd;
	uint8_t startLine, offset, multiplex, contrast, clock, precharge;
	bool on, allOn, inverted, remapColumns, remapRows;
};

void ssdReset(struct Ssd1306* d);
void ssdCommand(struct Ssd1306* d, uint8_t v);
void ssdData(struct Ssd1306* d, uint8_t v);
// The picture as the panel shows it, a byte for each dot: 0, or 255 for a lit one. COM0 and SEG0 are at
// the panel's lower right, as the Arduboy has it.
void ssdPicture(const struct Ssd1306* d, uint8_t out[64][128]);
// A loaded state's fields brought into the range the chip can hold
void ssdLoaded(struct Ssd1306* d);

#endif
