/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef ARDUBOY_H
#define ARDUBOY_H

// The Arduboy: an ATmega32U4 at 16 MHz with a 128x64 one-bit display, six buttons and a piezo speaker.

#include "arduboy/ssd1306.h"
#include "arduboy/w25q.h"
#include "arduboy/twi.h"
#include "avr/avr.h"
#include "avr/debug.h"
#include "avr/eeprom.h"
#include "avr/timer.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define ARDUBOY_HZ 16000000
#define ARDUBOY_WIDTH 128
#define ARDUBOY_HEIGHT 64
// The display runs on its own and games keep time with the chip's timers, so nothing in the machine
// says what a frame is: one here is a 60th of a second, to the nearest cycle.
#define ARDUBOY_CLOCK 16000000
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

enum { ARDUBOY_T0, ARDUBOY_T1, ARDUBOY_T3, ARDUBOY_T4, ARDUBOY_TIMERS };

// All that changes as it runs, saved as it stands
#define FLICKER_KNOWN 0x40
struct ArduboyState {
	struct Avr cpu;
	uint8_t data[ARDUBOY_DATA];
	struct Ssd1306 display;
	struct Timer timers[ARDUBOY_TIMERS];
	uint8_t temp[ARDUBOY_TIMERS];  // the byte that makes a 16-bit register's access whole
	struct Eeprom rom;
	uint64_t frameStart;
	uint64_t spiDone, adcDone, watchdogAt;  // cycles; UINT64_MAX for none
	uint64_t pinSince[2];  // the speaker's pins: high or low since when
	uint32_t noise;        // the ADC's lowest bits
	int32_t soundLevel;    // what the speaker's DC is held at
	uint8_t pinHigh[2];
	uint8_t buttons;
	bool spiFlagRead;
	uint8_t spiIn;  // the byte coming in: SPDR has the one before until it is whole
	bool adcFirst;
	bool kit;  // wired as the development kit (see spiSend)
	uint8_t flicker;  // ssdAutoBlend's score, and FLICKER_KNOWN, which states from before it don't have
	struct W25q fx;
	// What is saved with the game: the EEPROM and, right after it, what the FX's flash has changed
	_Alignas(8) uint8_t eeprom[ARDUBOY_EEPROM];
	// Last, and kept in a state only when the game has the FX's chip (arduboyStateSize)
	struct W25qChanged fxChanged;
};

struct Arduboy {
	const uint8_t* flash;
	struct AvrCode code[0x4000];  // the flash taken apart
	struct W25qImage fxImage;
	struct ArduboyState s;
	enum ScreenChip screen;
	bool mini;              // wired as the Arduboy Mini, whose FX flash leaves the I2C pins free
	struct Arduboy* other;  // the one linked to it, NULL without. With one, twi is part of a saved state too
	struct Twi twi;
	uint64_t stopAt;        // where a turn ends while two run side by side
	uint64_t began;
	struct AvrDebug* debug; // NULL without a debugger
	bool midFrame;          // it stopped the frame part way: Run goes on with it
	int16_t sound[ARDUBOY_SAMPLES];
	uint32_t high[2][ARDUBOY_SAMPLES];  // cycles each speaker pin was high in each sample
	// The light: how much of the last frame its red, green and blue were on, of 255
	uint8_t light[3];
	uint8_t lightNow[3];
	uint64_t lightSince;
	uint64_t lightSum[3];  // cycles times lightNow
};

// Puts the game in, its EEPROM erased, and resets.
void arduboyInit(struct Arduboy* a, const uint8_t* flash);
// Then says what it is built with, SSD1306 and not the Mini unless called
void arduboyBoard(struct Arduboy* a, enum ScreenChip screen, bool mini);
// Links two by their I2C pins, both with their clocks at the same cycle
void arduboyLink(struct Arduboy* a, struct Arduboy* b);
void arduboyRunLinked(struct Arduboy* a, struct Arduboy* b, uint8_t buttons, uint8_t others);
// Then fits the FX's flash chip with the game's data and first save (which may be NULL); the bytes stay the
// caller's, and must stay.
void arduboyFx(struct Arduboy* a, const uint8_t* data, size_t dataSize, const uint8_t* save, size_t saveSize);
size_t arduboyStateSize(const struct Arduboy* a);
// The bytes from eeprom on that are the game's save
size_t arduboySaveSize(const struct Arduboy* a);
// The reset button: the EEPROM stays.
void arduboyReset(struct Arduboy* a);
// Runs a frame with these buttons down (enum ArduboyButton), leaving its sound in sound.
void arduboyRun(struct Arduboy* a, uint8_t buttons);

// After a state is put back: every field brought into the range the machine can hold
void arduboyLoaded(struct Arduboy* a);

#endif
