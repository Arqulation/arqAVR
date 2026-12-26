/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef ARDUBOY_H
#define ARDUBOY_H

// The Arduboy: an ATmega32U4 at 16 MHz with a 128x64 one-bit display, six buttons and a piezo speaker.

#include <stdbool.h>
#include <stdint.h>

#define ARDUBOY_HZ 16000000
#define ARDUBOY_WIDTH 128
#define ARDUBOY_HEIGHT 64
// The display runs on its own and games keep time with the chip's timers, so nothing in the machine
// says what a frame is: one here is a 60th of a second, to the nearest cycle.
#define ARDUBOY_FRAME 266667
#define ARDUBOY_SAMPLES 800
// Registers and I/O, then 2.5K of RAM
#define ARDUBOY_DATA 0xB00
#define ARDUBOY_EEPROM 0x400

enum ArduboyButton {
	ARDUBOY_UP = 1,
	ARDUBOY_DOWN = 2,
	ARDUBOY_LEFT = 4,
	ARDUBOY_RIGHT = 8,
	ARDUBOY_A = 16,
	ARDUBOY_B = 32,
};

// All that changes as it runs, saved as it stands
struct ArduboyState {
	uint64_t cycles;
	uint8_t data[ARDUBOY_DATA];
	uint8_t eeprom[ARDUBOY_EEPROM];
	uint8_t screen[ARDUBOY_WIDTH * ARDUBOY_HEIGHT / 8];  // the display's RAM: a byte is 8 dots down, bit 0 on top
};

struct Arduboy {
	const uint8_t* flash;
	struct ArduboyState s;
	int16_t sound[ARDUBOY_SAMPLES];
};

// Puts the game in, its EEPROM erased, and resets.
void arduboyInit(struct Arduboy* a, const uint8_t* flash);
// The reset button: the EEPROM stays.
void arduboyReset(struct Arduboy* a);
// Runs a frame with these buttons down (enum ArduboyButton), leaving its sound in sound.
void arduboyRun(struct Arduboy* a, uint8_t buttons);

#endif
