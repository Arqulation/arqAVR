/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef UZEBOX_KEYBOARD_H
#define UZEBOX_KEYBOARD_H

// The Uzebox's keyboard adapter in pad port 2, with a PS/2 keyboard in it. It takes the pads' two lines as an SPI
// bus: the clock low with the latch high, then the other way round, starts a transfer; then the latch is the
// console's data and the port's own line the adapter's, both highest bit first, a bit at each fall of the clock. By the
// notes and schematic the console's makers published with the adapter (KeyboardFirmware and Keyboard-Interface V1.2).

#include <stdbool.h>
#include <stdint.h>

#define UZEKEYBOARD_BUFFER 32

// Saved as it stands, so no padding
struct UzeKeyboard {
	uint8_t codes[UZEKEYBOARD_BUFFER];  // scan codes the console hasn't taken, a ring
	uint8_t first, count;
	uint8_t state;      // 0 waiting, 1 a start seen, 2 transferring
	uint8_t bits;       // of the byte under way
	uint8_t in, out;    // the bytes going each way
	uint8_t repeats;    // the key held longest since another was pressed, plus one; 0 for none
	uint8_t wait;       // frames until it repeats
	uint8_t held[16];   // the keys down, by their place in the table
};

// The keys, as libretro's RETROK_ codes in the table's order; the last is 0
extern const uint16_t uzeKeyboardKeys[];
// The keys down this frame, a bit for each of the table: what went down or up is sent as scan codes.
void uzeKeyboardFrame(struct UzeKeyboard* k, const uint8_t held[16]);
// The port's latch and clock lines changed
void uzeKeyboardLines(struct UzeKeyboard* k, bool wasClock, bool latch, bool clock);
// Its data line. The adapter holds it low when it isn't asked, so a program that takes it for a pad sees every button down.
static inline bool uzeKeyboardLine(const struct UzeKeyboard* k) {
	return k->state == 2 && k->out & 0x80;
}
void uzeKeyboardLoaded(struct UzeKeyboard* k);

#endif
