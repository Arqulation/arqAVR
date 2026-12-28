/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "arduboy/arduboy.h"
#include "uzebox/uzebox.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// avrrom arduboy|uzebox program.bin: runs one of our test programs (tests/avr) for four seconds and
// prints the results it left in the EEPROM. 0 when all are 1 and the program reached its end.
// avrrom uzebox program.bin card.img [after.img]: with that SD card in, and the card as it was left.
// avrrom light light.bin: the light at each of that program's steps.

static int lightSteps(const uint8_t* flash) {
	static const uint8_t expected[9][3] = {
		{ 0, 0, 0 }, { 0, 0, 0 }, { 255, 0, 0 }, { 0, 255, 0 }, { 0, 0, 255 }, { 0, 0, 0 }, { 255, 128, 64 }, { 255, 255, 255 }, { 0, 0, 64 },
	};
	static struct Arduboy a;
	arduboyInit(&a, flash);
	unsigned seen = 0, bad = 0;
	uint8_t before = 0;
	for (unsigned i = 0; i < 240; i++) {
		arduboyRun(&a, 0);
		uint8_t const step = a.s.data[0x3E];
		// A whole frame of one step
		if (step && step <= 9 && step == before) {
			bool wrong = false;
			for (unsigned k = 0; k < 3; k++) {
				wrong |= abs(a.light[k] - expected[step - 1][k]) > 2;
			}
			if (wrong) {
				printf("step %u is wrong: %u %u %u\n", step, a.light[0], a.light[1], a.light[2]);
				bad++;
			}
			seen |= 1u << step;
		}
		before = step;
	}
	printf("light: %s, %u frames wrong\n", seen == 0x3FE ? "9 steps" : "not all steps ran", bad);
	return bad || seen != 0x3FE;
}

int main(int argc, char** argv) {
	static uint8_t flash[0x10000];
	memset(flash, 0xFF, sizeof(flash));
	bool const ardu = argc >= 3 && !strcmp(argv[1], "arduboy");
	bool const light = argc >= 3 && !strcmp(argv[1], "light");
	FILE* const f = argc >= 3 ? fopen(argv[2], "rb") : NULL;
	if (!f || !fread(flash, 1, sizeof(flash), f)) {
		return 2;
	}
	fclose(f);
	if (light) {
		return lightSteps(flash);
	}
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
		static uint8_t card[80 << 20];
		FILE* const image = argc > 3 ? fopen(argv[3], "rb") : NULL;
		size_t const size = image ? fread(card, 1, sizeof(card), image) : 0;
		if (image) {
			fclose(image);
			uzeboxCard(&u, card, size, (uint32_t) (size / 512));
		}
		uint16_t const pads[2] = { 0, 0 };
		for (unsigned i = 0; i < 240; i++) {
			uzeboxRun(&u, pads);
		}
		FILE* const after = argc > 4 ? fopen(argv[4], "wb") : NULL;
		if (after) {
			for (unsigned i = 0; i < u.s.cardChanged.used; i++) {
				memcpy(card + 512u * u.s.cardChanged.list[i].sector, u.s.cardChanged.list[i].bytes, 512);
			}
			fwrite(card, 1, size, after);
			fclose(after);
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
