/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "uzebox/uzebox.h"

#include <stdio.h>
#include <string.h>

// uzerom program.bin: runs one of our Uzebox test programs (tests/avr) for four seconds and prints the
// results it left in the EEPROM. 0 when all are 1 and the program reached its end.
int main(int argc, char** argv) {
	static uint8_t flash[0x10000];
	static struct Uzebox u;
	memset(flash, 0xFF, sizeof(flash));
	FILE* const f = argc == 2 ? fopen(argv[1], "rb") : NULL;
	if (!f || !fread(flash, 1, sizeof(flash), f)) {
		return 2;
	}
	fclose(f);
	uzeboxInit(&u, flash);
	uint16_t const pads[2] = { 0, 0 };
	for (unsigned i = 0; i < 240; i++) {
		uzeboxRun(&u, pads);
	}
	unsigned bad = 0, n = 0;
	for (; n < 31 && u.s.eeprom[n] != 0xFF; n++) {
		if (u.s.eeprom[n] != 1) {
			printf("check %u is wrong\n", n + 1);
			bad++;
		}
	}
	bool const ended = u.s.eeprom[31] == 0xA5;
	printf("%s: %u checks, %u wrong%s\n", argv[1], n, bad, ended ? "" : ", and it didn't end");
	return bad || !ended || !n;
}
