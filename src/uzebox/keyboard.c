/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "uzebox/keyboard.h"
#include "libretro.h"

#include <string.h>

// The PS/2 keyboard's scan code set 2, the one it starts in. With EXTENDED, E0 goes before it.
#define EXTENDED 0x100
#define KEYS(X) \
	X(a, 0x1C) X(b, 0x32) X(c, 0x21) X(d, 0x23) X(e, 0x24) X(f, 0x2B) X(g, 0x34) X(h, 0x33) X(i, 0x43) X(j, 0x3B) \
	X(k, 0x42) X(l, 0x4B) X(m, 0x3A) X(n, 0x31) X(o, 0x44) X(p, 0x4D) X(q, 0x15) X(r, 0x2D) X(s, 0x1B) X(t, 0x2C) \
	X(u, 0x3C) X(v, 0x2A) X(w, 0x1D) X(x, 0x22) X(y, 0x35) X(z, 0x1A) \
	X(0, 0x45) X(1, 0x16) X(2, 0x1E) X(3, 0x26) X(4, 0x25) X(5, 0x2E) X(6, 0x36) X(7, 0x3D) X(8, 0x3E) X(9, 0x46) \
	X(BACKQUOTE, 0x0E) X(MINUS, 0x4E) X(EQUALS, 0x55) X(BACKSLASH, 0x5D) X(BACKSPACE, 0x66) X(SPACE, 0x29) X(TAB, 0x0D) \
	X(CAPSLOCK, 0x58) X(LSHIFT, 0x12) X(LCTRL, 0x14) X(LSUPER, 0x1F | EXTENDED) X(LALT, 0x11) X(RSHIFT, 0x59) \
	X(RCTRL, 0x14 | EXTENDED) X(RSUPER, 0x27 | EXTENDED) X(RALT, 0x11 | EXTENDED) X(MENU, 0x2F | EXTENDED) X(RETURN, 0x5A) \
	X(ESCAPE, 0x76) X(F1, 0x05) X(F2, 0x06) X(F3, 0x04) X(F4, 0x0C) X(F5, 0x03) X(F6, 0x0B) X(F7, 0x83) X(F8, 0x0A) \
	X(F9, 0x01) X(F10, 0x09) X(F11, 0x78) X(F12, 0x07) X(PRINT, 0x7C | EXTENDED) X(SCROLLOCK, 0x7E) X(PAUSE, 0) \
	X(LEFTBRACKET, 0x54) X(INSERT, 0x70 | EXTENDED) X(HOME, 0x6C | EXTENDED) X(PAGEUP, 0x7D | EXTENDED) \
	X(DELETE, 0x71 | EXTENDED) X(END, 0x69 | EXTENDED) X(PAGEDOWN, 0x7A | EXTENDED) X(UP, 0x75 | EXTENDED) \
	X(LEFT, 0x6B | EXTENDED) X(DOWN, 0x72 | EXTENDED) X(RIGHT, 0x74 | EXTENDED) X(NUMLOCK, 0x77) \
	X(KP_DIVIDE, 0x4A | EXTENDED) X(KP_MULTIPLY, 0x7C) X(KP_MINUS, 0x7B) X(KP_PLUS, 0x79) X(KP_ENTER, 0x5A | EXTENDED) \
	X(KP_PERIOD, 0x71) X(KP0, 0x70) X(KP1, 0x69) X(KP2, 0x72) X(KP3, 0x7A) X(KP4, 0x6B) X(KP5, 0x73) X(KP6, 0x74) \
	X(KP7, 0x6C) X(KP8, 0x75) X(KP9, 0x7D) X(RIGHTBRACKET, 0x5B) X(SEMICOLON, 0x4C) X(QUOTE, 0x52) X(COMMA, 0x41) \
	X(PERIOD, 0x49) X(SLASH, 0x4A) X(OEM_102, 0x61)

const uint16_t uzeKeyboardKeys[] = {
#define KEY(name, code) RETROK_##name,
	KEYS(KEY)
#undef KEY
	0
};
static const uint16_t codes[] = {
#define KEY(name, code) code,
	KEYS(KEY)
#undef KEY
};
#define COUNT (sizeof(codes) / sizeof(*codes))
_Static_assert(COUNT <= 128, "held has a bit for each");

// A key's codes go in whole or not at all: half of one would be another key's
static void send(struct UzeKeyboard* k, const uint8_t* bytes, unsigned count) {
	if (k->count + count > UZEKEYBOARD_BUFFER - 1) {
		return;
	}
	for (unsigned i = 0; i < count; i++) {
		k->codes[(k->first + k->count++) % UZEKEYBOARD_BUFFER] = bytes[i];
	}
}

static void sendKey(struct UzeKeyboard* k, unsigned key, bool down) {
	unsigned const code = codes[key];
	if (!code) {
		// Pause has no release
		static const uint8_t pause[] = { 0xE1, 0x14, 0x77, 0xE1, 0xF0, 0x14, 0xF0, 0x77 };
		send(k, pause, down ? sizeof(pause) : 0);
		return;
	}
	uint8_t bytes[3];
	unsigned n = 0;
	if (code & EXTENDED) {
		bytes[n++] = 0xE0;
	}
	if (!down) {
		bytes[n++] = 0xF0;
	}
	bytes[n++] = (uint8_t) code;
	send(k, bytes, n);
}

void uzeKeyboardFrame(struct UzeKeyboard* k, const uint8_t held[16]) {
	for (unsigned key = 0; key < COUNT; key++) {
		bool const down = held[key >> 3] >> (key & 7) & 1, was = k->held[key >> 3] >> (key & 7) & 1;
		if (down == was) {
			continue;
		}
		sendKey(k, key, down);
		if (down && codes[key]) {
			k->repeats = (uint8_t) (key + 1);
			k->wait = 30;  // half a second
		} else if (k->repeats == key + 1) {
			k->repeats = 0;
		}
	}
	memcpy(k->held, held, sizeof(k->held));
	// A held key repeats about 10 times a second, as the keyboard starts out
	if (k->repeats && !--k->wait) {
		sendKey(k, k->repeats - 1u, true);
		k->wait = 6;
	}
}

static uint8_t next(struct UzeKeyboard* k) {
	if (!k->count) {
		return 0;
	}
	uint8_t const code = k->codes[k->first];
	k->first = (k->first + 1) % UZEKEYBOARD_BUFFER;
	k->count--;
	return code;
}

void uzeKeyboardLines(struct UzeKeyboard* k, bool wasClock, bool latch, bool clock) {
	if (k->state < 2) {
		if (!clock && latch) {
			k->state = 1;
		} else if (k->state && clock && !latch) {
			k->state = 2;
			k->bits = k->in = 0;
			k->out = next(k);
		}
		return;
	}
	if (wasClock && !clock) {
		k->in = (uint8_t) (k->in << 1 | latch);
	} else if (!wasClock && clock) {
		k->out = (uint8_t) (k->out << 1);
		if (++k->bits == 8) {
			// The commands: 0 for another code, 1 ends the transfer. The adapter answers its others with 0.
			k->bits = 0;
			k->out = k->in ? 0 : next(k);
			k->state = k->in == 1 ? 0 : 2;
		}
	}
}

void uzeKeyboardLoaded(struct UzeKeyboard* k) {
	k->first %= UZEKEYBOARD_BUFFER;
	k->count %= UZEKEYBOARD_BUFFER;
	k->state = k->state > 2 ? 0 : k->state;
	k->bits &= 7;
	k->repeats = k->repeats > COUNT ? 0 : k->repeats;
	// Only what would go wrong: a state loaded and saved again has to be the same, or netplay finds it out of step
	k->wait += k->repeats && !k->wait;
}
