/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef UZEBOX_H
#define UZEBOX_H

// The Uzebox: an ATmega644 at eight times NTSC's colour clock, whose program makes the picture and the
// sound itself, with two SNES pads.

#include <stdbool.h>
#include <stdint.h>

#define UZEBOX_HZ (315000000.0 / 11)
// A line of NTSC is 227.5 colour clocks, and a frame 262 lines without interlace
#define UZEBOX_LINE 1820
#define UZEBOX_LINES 262
#define UZEBOX_FRAME (UZEBOX_LINE * UZEBOX_LINES)
#define UZEBOX_WIDTH 720
#define UZEBOX_HEIGHT 224
#define UZEBOX_SAMPLES (UZEBOX_LINES * 3)
// Registers and I/O, then 4K of RAM
#define UZEBOX_DATA 0x1100
#define UZEBOX_RAM 0x100
#define UZEBOX_EEPROM 0x800

// All that changes as it runs, saved as it stands
struct UzeboxState {
	uint64_t cycles;
	uint8_t data[UZEBOX_DATA];
	uint8_t eeprom[UZEBOX_EEPROM];
};

struct Uzebox {
	const uint8_t* flash;
	struct UzeboxState s;
	uint8_t picture[UZEBOX_HEIGHT][UZEBOX_WIDTH];  // as the port has it: blue 2 bits, green 3, red 3
	int16_t sound[UZEBOX_SAMPLES];
};

// Puts the game in, its EEPROM erased, and resets.
void uzeboxInit(struct Uzebox* u, const uint8_t* flash);
// The reset button: the EEPROM stays.
void uzeboxReset(struct Uzebox* u);
// Runs a frame with these buttons down on each pad, bit n the nth the pad shifts out (B, Y, Select,
// Start, up, down, left, right, A, X, L, R).
void uzeboxRun(struct Uzebox* u, const uint16_t pads[2]);

#endif
