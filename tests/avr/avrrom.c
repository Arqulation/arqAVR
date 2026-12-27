/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "arduboy/arduboy.h"
#include "uzebox/uzebox.h"

#include <stdio.h>
#include <string.h>

// avrrom arduboy|uzebox program.bin: runs one of our test programs (tests/avr) for four seconds and
// prints the results it left in the EEPROM. 0 when all are 1 and the program reached its end.
int main(int argc, char** argv) {
	static uint8_t flash[0x10000];
	memset(flash, 0xFF, sizeof(flash));
	bool const ardu = argc == 3 && !strcmp(argv[1], "arduboy");
	FILE* const f = argc == 3 ? fopen(argv[2], "rb") : NULL;
	if (!f || !fread(flash, 1, sizeof(flash), f)) {
		return 2;
	}
	fclose(f);
	const uint8_t* eeprom;
	if (ardu) {
		static struct Arduboy a;
		arduboyInit(&a, flash);
		for (unsigned i = 0; i < 240; i++) {
			arduboyRun(&a, 0);
		}
		eeprom = a.s.eeprom;
	} else {
		static struct Uzebox u;
		uzeboxInit(&u, flash);
		uint16_t const pads[2] = { 0, 0 };
		for (unsigned i = 0; i < 240; i++) {
			uzeboxRun(&u, pads);
		}
		eeprom = u.s.eeprom;
	}
	unsigned bad = 0, n = 0;
	for (; n < 63 && eeprom[n] != 0xFF; n++) {
		if (eeprom[n] != 1) {
			printf("check %u is wrong\n", n + 1);
			bad++;
		}
	}
	bool const ended = eeprom[63] == 0xA5;
	printf("%s: %u checks, %u wrong%s\n", argv[2], n, bad, ended ? "" : ", and it didn't end");
	return bad || !ended || !n;
}
