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
// avrrom mouse mouse.bin: that program's results, and what it made of a mouse moved about.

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

static int mouseSteps(const uint8_t* flash) {
	static struct Uzebox u;
	uzeboxInit(&u, flash);
	uzeboxPlugMouse(&u, 0, true);
	unsigned bad = 0, done = 0;
	int x = 0, y = 0;
	uint16_t const pads[2] = { 0xFFF, 0x0A5 };
	for (unsigned i = 0; i < 400; i++) {
		// Every size from none to as much as fits, both ways, in quarters of a count too; then rest
		int const right = !u.s.data[0x3E] || i >= 390 ? 0 : (int) (i * 7919 % 25401) - 12700, down = i % 3 ? right / -4 : right;
		snesMouseMove(&u.mice[0], right, down, i & 3);
		x += right;
		y += down;
		uzeboxRun(&u, pads);
		if (u.s.data[0x3E]) {
			int16_t seen[2];
			memcpy(seen, u.s.data + 0x800, 4);
			// Less than a count is still to come
			bad += abs(seen[0] * 100 - x) >= 100 || abs(seen[1] * 100 - y) >= 100;
			bad += done > 2 && (u.s.data[0x804] != ((i & 1) << 1 | (i >> 1 & 1)) || memcmp(u.s.data + 0x806, &pads[1], 2));
			done++;
		}
	}
	unsigned good = 0;
	while (u.s.eeprom[good] == 1) {
		good++;
	}
	printf("mouse: %u of 8 checks right, %u frames followed, %u wrong%s\n", good, done, bad, u.s.eeprom[63] == 0xA5 ? "" : ", not finished");
	return good != 8 || bad || done < 300 || u.s.eeprom[63] != 0xA5;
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
	if (!strcmp(argv[1], "mouse")) {
		return mouseSteps(flash);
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
