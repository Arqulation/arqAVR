/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "uzebox/snesmouse.h"

// More than it can tell at once is lost
#define WAY_MOST 12799

static int32_t within(int64_t v) {
	return (int32_t) (v > WAY_MOST ? WAY_MOST : v < -WAY_MOST ? -WAY_MOST : v);
}

void snesMouseMove(struct SnesMouse* m, int x, int y, unsigned buttons) {
	m->x = within((int64_t) m->x + x);
	m->y = within((int64_t) m->y + y);
	m->buttons = buttons & 3;
}

// A direction and 7 bits, sent highest first; what is less than a count stays for the next time
static uint32_t way(int32_t* gone, uint8_t* back) {
	int32_t const counts = *gone / 100;
	*gone %= 100;
	if (counts) {
		*back = counts < 0;
	}
	unsigned const far = (unsigned) (counts < 0 ? -counts : counts);
	uint32_t bits = *back;
	for (unsigned i = 0; i < 7; i++) {
		bits |= (far >> (6 - i) & 1) << (i + 1);
	}
	return bits;
}

static uint32_t speedBits(unsigned speed) {
	return (speed >> 1 & 1) << 10 | (speed & 1) << 11;
}

void snesMouseLines(struct SnesMouse* m, bool wasLatch, bool latch, bool clockRose) {
	if (latch && !wasLatch) {
		uint32_t const buttons = (m->buttons & SNESMOUSE_RIGHT ? 0x100u : 0) | (m->buttons & SNESMOUSE_LEFT ? 0x200u : 0);
		uint32_t const down = way(&m->y, &m->up), right = way(&m->x, &m->left);
		m->bits = buttons | speedBits(m->speed) | 0x8000 | down << 16 | right << 24;
	}
	if (!clockRose) {
		return;
	}
	if (latch) {
		// A clock while it is latched asks for the next sensitivity
		m->speed = (uint8_t) ((m->speed + 1) % 3);
		m->bits = (m->bits & ~(uint32_t) 0xC00) | speedBits(m->speed);
	} else {
		m->bits = m->bits >> 1 | 0x80000000u;
	}
}

void snesMouseLoaded(struct SnesMouse* m) {
	m->x = within(m->x);
	m->y = within(m->y);
	m->buttons &= 3;
	m->speed %= 3;
	m->left &= 1;
	m->up &= 1;
}
