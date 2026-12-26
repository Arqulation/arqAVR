/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "arduboy/arduboy.h"

#include <string.h>

void arduboyInit(struct Arduboy* a, const uint8_t* flash) {
	memset(a, 0, sizeof(*a));
	a->flash = flash;
	memset(a->s.eeprom, 0xFF, sizeof(a->s.eeprom));
	arduboyReset(a);
}

void arduboyReset(struct Arduboy* a) {
	a->s.cycles = 0;
	memset(a->s.data, 0, sizeof(a->s.data));
	memset(a->s.screen, 0, sizeof(a->s.screen));
}

// The CPU isn't written yet (docs/ROADMAP.md, milestone 1): time passes and nothing happens.
void arduboyRun(struct Arduboy* a, uint8_t buttons) {
	(void) buttons;
	a->s.cycles += ARDUBOY_FRAME;
	memset(a->sound, 0, sizeof(a->sound));
}
