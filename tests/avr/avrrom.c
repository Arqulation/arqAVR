/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "arduboy/arduboy.h"
#include "uzebox/uzebox.h"

#include "libretro.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// avrrom arduboy|uzebox program.bin: runs one of our test programs (tests/avr) for four seconds and
// prints the results it left in the EEPROM. 0 when all are 1 and the program reached its end.
// avrrom uzebox program.bin card.img [after.img]: with that SD card in, and the card as it was left.
// avrrom light light.bin: the light at each of that program's steps.
// avrrom keyboard keyboard.bin: keys pressed, and the scan codes that program took.
// avrrom link link.bin: two linked Arduboys, and the status codes each saw.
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

// Two linked, the first the master
static int linkSteps(const uint8_t* flash) {
	static const uint8_t codes[2][16] = {
		{ 14, 0x08, 0x18, 0x28, 0x28, 0x10, 0x40, 0x50, 0x50, 0x58, 0x08, 0x20, 0x08, 0x18, 0x28 },
		{ 11, 0x60, 0x80, 0x80, 0xA0, 0xA8, 0xB8, 0xB8, 0xC0, 0x70, 0x90, 0xA0 },
	};
	static const uint8_t bytes[2][3] = { { 0x40, 0x41, 0x42 }, { 0x11, 0x22, 0x77 } };
	static struct Arduboy a[2];
	int bad = 0;
	for (unsigned master = 0; master < 2; master++) {
		arduboyInit(&a[0], flash);
		arduboyInit(&a[1], flash);
		arduboyLink(&a[0], &a[1]);
		for (unsigned i = 0; i < 4; i++) {
			arduboyRunLinked(&a[0], &a[1], master ? 0 : ARDUBOY_A, master ? ARDUBOY_A : 0);
		}
		for (unsigned i = 0; i < 2; i++) {
			const uint8_t* const d = a[i ^ master].s.data;
			bool const good = d[0x1FE] == codes[i][0] && !memcmp(d + 0x200, codes[i] + 1, codes[i][0]) && d[0x1FF] == 3 && !memcmp(d + 0x300, bytes[i], 3);
			printf("link: %s %s:", i ? "the other" : "the master", good ? "right" : "WRONG");
			for (unsigned k = 0; k < d[0x1FE] && k < 40; k++) {
				printf(" %02X", d[0x200 + k]);
			}
			printf(", %u bytes %02X %02X %02X\n", d[0x1FF], d[0x300], d[0x301], d[0x302]);
			bad += !good;
		}
	}
	static const uint8_t contested[2][32] = {
		{ 23, 0x08, 0x20, 0xEE, 0x08, 0x18, 0x28, 0xEE, 0x08, 0x20, 0x30, 0xEE, 0x08, 0x18, 0x28, 0xEE, 0x08, 0xB0, 0xC0, 0xEE, 0x08, 0x20, 0xEE },
		{ 29, 0x08, 0x38, 0x08, 0x20, 0xEE, 0x08, 0x68, 0x80, 0xA0, 0xEE, 0x08, 0x20, 0x38, 0x08, 0x20, 0xEE, 0x08, 0x78, 0x90, 0xA0, 0xEE,
			0x08, 0x40, 0x58, 0xEE, 0x08, 0x20, 0xEE },
	};
	static const uint8_t passed[3] = { 0x77, 0x55, 0x5A };
	for (unsigned first = 0; first < 2; first++) {
		arduboyInit(&a[0], flash);
		arduboyInit(&a[1], flash);
		arduboyLink(&a[0], &a[1]);
		for (unsigned i = 0; i < 6; i++) {
			arduboyRunLinked(&a[0], &a[1], ARDUBOY_B | (first ? 0 : ARDUBOY_A), ARDUBOY_B | (first ? ARDUBOY_A : 0));
		}
		for (unsigned i = 0; i < 2; i++) {
			const uint8_t* const d = a[i ^ first].s.data;
			unsigned count = 0;
			while (contested[i][1 + count]) {
				count++;
			}
			bool const good = d[0x1FE] == count && !memcmp(d + 0x200, contested[i] + 1, count) && d[0x1FF] == (i ? 3 : 0) && (!i || !memcmp(d + 0x300, passed, 3));
			printf("both at once: %s %s:", i ? "the second" : "the first", good ? "right" : "WRONG");
			for (unsigned k = 0; k < d[0x1FE] && k < 60; k++) {
				printf(" %02X", d[0x200 + k]);
			}
			printf(", %u bytes %02X %02X %02X\n", d[0x1FF], d[0x300], d[0x301], d[0x302]);
			bad += !good;
		}
	}
	return bad != 0;
}

static void typeKey(struct Uzebox* u, uint8_t held[16], unsigned retrok, bool down) {
	for (unsigned i = 0; uzeKeyboardKeys[i]; i++) {
		if (uzeKeyboardKeys[i] == retrok) {
			held[i >> 3] = (uint8_t) (down ? held[i >> 3] | 1 << (i & 7) : held[i >> 3] & ~(1 << (i & 7)));
		}
	}
	uint16_t const pads[2] = { 0, 0 };
	for (unsigned i = 0; i < 12; i++) {
		uzeKeyboardFrame(&u->keyboard, held);
		uzeboxRun(u, pads);
	}
}

// A letter, a shifted one, keys with E0 before them, Pause, and one held until it repeats
static int keyboardSteps(const uint8_t* flash) {
	static const uint8_t right[] = {
		0x1C, 0xF0, 0x1C, 0x12, 0x32, 0xF0, 0x32, 0xF0, 0x12, 0xE0, 0x6B, 0xE0, 0xF0, 0x6B,
		0xE1, 0x14, 0x77, 0xE1, 0xF0, 0x14, 0xF0, 0x77, 0x83, 0x83, 0x83, 0xF0, 0x83,
	};
	static struct Uzebox u;
	uint8_t held[16] = { 0 };
	uzeboxInit(&u, flash);
	uzeboxPlugKeyboard(&u, true);
	typeKey(&u, held, 0, false);
	static const struct { unsigned key; bool down; } steps[] = {
		{ 'a', 1 }, { 'a', 0 }, { RETROK_LSHIFT, 1 }, { 'b', 1 }, { 'b', 0 }, { RETROK_LSHIFT, 0 }, { RETROK_LEFT, 1 }, { RETROK_LEFT, 0 },
		{ RETROK_PAUSE, 1 }, { RETROK_PAUSE, 0 }, { RETROK_F7, 1 }, { 0, 1 }, { 0, 1 }, { RETROK_F7, 0 },
	};
	for (unsigned i = 0; i < sizeof(steps) / sizeof(*steps); i++) {
		typeKey(&u, held, steps[i].key, steps[i].down);
	}
	unsigned const count = u.s.data[0x7FE];
	bool const good = count == sizeof(right) && !memcmp(u.s.data + 0x800, right, sizeof(right));
	printf("keyboard: %u codes, %s:", count, good ? "right" : "WRONG");
	for (unsigned i = 0; i < count; i++) {
		printf(" %02X", u.s.data[0x800 + i]);
	}
	printf("\n");
	return !good;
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
	if (!strcmp(argv[1], "link")) {
		return linkSteps(flash);
	}
	if (!strcmp(argv[1], "keyboard")) {
		return keyboardSteps(flash);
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
