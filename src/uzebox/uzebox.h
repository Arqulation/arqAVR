/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef UZEBOX_H
#define UZEBOX_H

// The Uzebox: an ATmega644 at eight times NTSC's colour clock, whose program makes the picture and the
// sound itself, with two SNES pads or mice, or a keyboard.

#include "avr/avr.h"
#include "avr/debug.h"
#include "avr/eeprom.h"
#include "avr/timer.h"
#include "uzebox/sdcard.h"
#include "uzebox/snesmouse.h"
#include "uzebox/keyboard.h"
#include "uzebox/esp8266.h"
#include "uzebox/usart.h"
#include "uzebox/spiram.h"

#include <stdbool.h>
#include <stdint.h>

#define UZEBOX_HZ (315000000.0 / 11)
// A line of NTSC is 227.5 colour clocks, and a frame 262 lines without interlace
#define UZEBOX_LINE 1820
#define UZEBOX_LINES 262
#define UZEBOX_FRAME (UZEBOX_LINE * UZEBOX_LINES)
// The picture: a dot for every 2 cycles
#define UZEBOX_WIDTH 732
#define UZEBOX_HEIGHT 224
#define UZEBOX_SAMPLES (UZEBOX_LINES * 3)
// A frame ends where the program's vertical sync begins, or here if it doesn't come
#define UZEBOX_FRAME_MOST (UZEBOX_FRAME + UZEBOX_FRAME / 4)
#define UZEBOX_SAMPLES_MOST (UZEBOX_SAMPLES + UZEBOX_SAMPLES / 4 + 2)
// Registers and I/O, then 4K of RAM
#define UZEBOX_DATA 0x1100
#define UZEBOX_RAM 0x100
#define UZEBOX_EEPROM 0x800

enum { UZEBOX_T0, UZEBOX_T1, UZEBOX_T2, UZEBOX_TIMERS };

// All that changes as it runs, saved as it stands
struct UzeboxState {
	struct Avr cpu;
	uint8_t data[UZEBOX_DATA];
	struct Timer timers[UZEBOX_TIMERS];
	uint8_t temp;
	struct Eeprom rom;
	uint64_t frameStart;
	uint64_t spiDone, adcDone, watchdogAt;
	uint64_t syncFell, line, vertical;  // the cycles of the sync's last fall, the line's start and the frame's
	uint64_t shown;      // the picture is drawn up to this cycle
	uint64_t soundTo;    // and the sound
	uint64_t sampleEnd;  // in thirds of a cycle
	uint32_t noise;
	int32_t soundSum, soundLevel;
	uint16_t pads[2];    // what each pad has yet to send
	uint16_t buttons[2];
	bool spiFlagRead;
	uint8_t spiIn;       // the byte coming in: SPDR has the one before until it is whole
	bool broad;          // in the vertical sync's broad pulses
	struct SpiRam ram;
	struct SdCard card;
	// The save: with a card, what was written to it follows the EEPROM. Without one the state ends there.
	uint8_t eeprom[UZEBOX_EEPROM];
	struct SdChanges cardChanged;
};

struct Uzebox {
	const uint8_t* flash;
	struct AvrCode code[0x8000];  // the flash taken apart
	struct SdImage cardImage;
	struct UzeboxState s;
	// Also part of a saved state, after all of s: the mice came later than the first states
	struct SnesMouse mice[2];
	struct UzeKeyboard keyboard;
	struct Usart serial;
	struct Esp8266 wifi;
	const struct EspNet* net;  // the Wi-Fi adapter's network, or NULL without one; not saved
	bool moused[2];    // whether the port has a mouse in place of a pad; not saved
	bool keyed;        // whether port 2 has the keyboard; nor that
	uint8_t picture[UZEBOX_HEIGHT][UZEBOX_WIDTH];  // as the port has it: blue 2 bits, green 3, red 3
	int16_t sound[UZEBOX_SAMPLES_MOST];
	unsigned samples;  // how many of them this frame made
	bool frameDone;
	struct AvrDebug* debug;  // NULL without a debugger
	bool midFrame;           // it stopped the frame part way: Run goes on with it
	bool hidden;       // the frame won't be shown, so the picture is left as it was; the state is the same
	// Tests: told of each change of the sync pin
	void (*sync)(struct Uzebox* u, uint64_t cycle, bool high);
};

// Puts the game in, its EEPROM erased, and resets.
void uzeboxInit(struct Uzebox* u, const uint8_t* flash);
// Puts a card in, before the first frame: its first bytes, which stay the caller's, and its size.
void uzeboxCard(struct Uzebox* u, const uint8_t* bytes, size_t size, uint32_t sectors);
size_t uzeboxStateSize(const struct Uzebox* u);
size_t uzeboxSaveSize(const struct Uzebox* u);
// The reset button: the EEPROM stays.
void uzeboxReset(struct Uzebox* u);
// Runs a frame with these buttons down on each pad, bit n the nth the pad shifts out (B, Y, Select,
// Start, up, down, left, right, A, X, L, R).
void uzeboxRun(struct Uzebox* u, const uint16_t pads[2]);
// Puts the keyboard in port 2 in place of a pad or mouse, or takes it out
void uzeboxPlugKeyboard(struct Uzebox* u, bool keyboard);
// Puts the Wi-Fi adapter in, with that network, or with NULL takes it out
void uzeboxPlugWifi(struct Uzebox* u, const struct EspNet* net);
// Puts a mouse or a pad in a port
void uzeboxPlugMouse(struct Uzebox* u, unsigned port, bool mouse);
// After a state is put back: every field brought into the range the machine can hold
void uzeboxLoaded(struct Uzebox* u);

#endif
