/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "uzebox/uzebox.h"

#include <string.h>

void uzeboxInit(struct Uzebox* u, const uint8_t* flash) {
	memset(u, 0, sizeof(*u));
	u->flash = flash;
	memset(u->s.eeprom, 0xFF, sizeof(u->s.eeprom));
	uzeboxReset(u);
}

void uzeboxReset(struct Uzebox* u) {
	u->s.cycles = 0;
	memset(u->s.data, 0, sizeof(u->s.data));
	memset(u->picture, 0, sizeof(u->picture));
}

// The CPU isn't written yet (docs/ROADMAP.md, milestone 2): time passes and nothing happens.
void uzeboxRun(struct Uzebox* u, const uint16_t pads[2]) {
	(void) pads;
	u->s.cycles += UZEBOX_FRAME;
	memset(u->sound, 0, sizeof(u->sound));
}
