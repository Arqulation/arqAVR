/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef SSD1306_H
#define SSD1306_H

#include <stdbool.h>
#include <stdint.h>

// Solomon Systech's SSD1306, the 128x64 one-bit display controller, by its data sheet (Rev 1.1), and two others that
// home-made Arduboys have in its place: Solomon Systech's SSD1309 (Rev 1.1) and Sino Wealth's SH1106 (V2.3). The
// SH1106's RAM is 132 columns wide, of which a 128-dot panel shows the middle, and it is addressed by page only.
enum ScreenChip { SCREEN_SSD1306, SCREEN_SSD1309, SCREEN_SH1106 };

// The panel is driven a row at a time, each with what the RAM holds then, so a picture that changes faster
// than the eye follows is seen as greys. The rows driven lately are kept for that.
#define SSD1306_SCANS 8

struct Ssd1306 {
	uint8_t ram[8][128];  // by page and segment: a byte is 8 dots down, bit 0 first
	uint8_t command, need, got;  // the command waiting for its arguments
	uint8_t args[6];
	uint8_t addressing;   // 0 horizontal, 1 vertical, 2 by page
	uint8_t column, page, columnStart, columnEnd, pageStart, pageEnd;
	uint8_t startLine, offset, multiplex, contrast, clock, precharge;
	bool on, allOn, inverted, remapColumns, remapRows;
	bool scrolling;
	int8_t scrollColumns;  // 1 right, -1 left
	uint8_t scrollFirst, scrollLast, scrollEvery, scrollRows;  // pages, the interval's code, rows a step
	uint8_t areaTop, areaRows, scrolled;  // the rows that scroll up, and by how many now
	uint16_t scrollWait;   // scans since the last step
	uint8_t row, scan;     // the row driven next, and which of scans it goes to
	uint64_t next;         // the cycle it is driven at
	uint8_t scans[SSD1306_SCANS][64][16];  // by COM and segment, a bit for each dot
	uint8_t light[SSD1306_SCANS][64];      // and the contrast each row was driven with
};

void ssdReset(struct Ssd1306* d, enum ScreenChip chip);
// Drives the rows due before now, a cycle of a clock of hz. To be called before anything is sent.
void ssdRun(struct Ssd1306* d, enum ScreenChip chip, uint64_t now, uint32_t hz);
void ssdCommand(struct Ssd1306* d, enum ScreenChip chip, uint8_t v);
void ssdData(struct Ssd1306* d, enum ScreenChip chip, uint8_t v);
// The picture, a byte for each dot from black to white, as a screen's levels (gamma 2.2). White is a dot lit
// at contrast CFh, which the Arduboy's library sets, or above. COM0 and SEG0 are at the panel's lower right,
// as the Arduboy has it. With blend 0 it is what the RAM holds; else each dot's mean light over the last blend
// (at most SSD1306_SCANS) times its row was driven.
void ssdPicture(const struct Ssd1306* d, unsigned blend, uint8_t out[64][128]);
// The dots that changed at least three times in the last seven scans: many while a game flickers for greys
unsigned ssdFlicker(const struct Ssd1306* d);
// Once a picture: the blend a game needs, 4 while it flickers and else 0. score is kept between calls, 0 at
// first: bit 7 while it blends, and 0 to 60.
unsigned ssdAutoBlend(const struct Ssd1306* d, uint8_t* score);
// A loaded state's fields brought into the range the chip can hold
void ssdLoaded(struct Ssd1306* d, enum ScreenChip chip, uint64_t now);

#endif
