/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef UZEBOX_SNESMOUSE_H
#define UZEBOX_SNESMOUSE_H

// The SNES mouse, by the wire format of the fullsnes document ("SNES Controllers Mouse"). It sends 32 bits: the
// buttons, the sensitivity, its mark, and how far it went down and right since it was last asked. Its two faster
// sensitivities speed the ball up by curves nobody published, so all three count the same here.

#include <stdbool.h>
#include <stdint.h>

enum { SNESMOUSE_LEFT = 1, SNESMOUSE_RIGHT = 2 };

// Saved as it stands, so no padding
struct SnesMouse {
	uint32_t bits;    // what it has yet to send, the lowest first
	int32_t x, y;     // the way gone since it was last asked, in hundredths of a count
	uint8_t buttons;
	uint8_t speed;    // the sensitivity: 0 slow, 1 normal, 2 fast
	uint8_t left, up; // the direction it last went, which stays while it rests
};

// It moved, in hundredths of a count
void snesMouseMove(struct SnesMouse* m, int x, int y, unsigned buttons);
// Its latch and clock lines went from one level to another
void snesMouseLines(struct SnesMouse* m, bool wasLatch, bool latch, bool clockRose);
void snesMouseLoaded(struct SnesMouse* m);

#endif
