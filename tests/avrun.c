/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "arduboy/arduboy.h"
#include "cart/cart.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <zlib.h>

// avrun [-f frames] [-p folder] [-b] games: runs each game and prints a line: the checksum of all its
// pictures and all its sound, the dots lit at the end, how many frames changed the picture, how many
// had sound, and its speed. -b presses the buttons in a set order (else none are). -p writes the last picture there, as
// NUMBER.pgm by the game's place in the list.

int main(int argc, char** argv) {
	unsigned frames = 600, number = 0;
	const char* folder = NULL;
	bool press = false;
	static struct Cart cart;
	static struct Arduboy a;
	for (int i = 1; i < argc; i++) {
		if (!strcmp(argv[i], "-f") && i + 1 < argc) {
			frames = (unsigned) atoi(argv[++i]);
			continue;
		}
		if (!strcmp(argv[i], "-p") && i + 1 < argc) {
			folder = argv[++i];
			continue;
		}
		if (!strcmp(argv[i], "-b")) {
			press = true;
			continue;
		}
		number++;
		FILE* f = fopen(argv[i], "rb");
		static uint8_t data[32 << 20];
		size_t const size = f ? fread(data, 1, sizeof(data), f) : 0;
		if (f) {
			fclose(f);
		}
		const char* why;
		if (!cartLoad(&cart, data, size, NULL, &why) || cart.machine != CART_ARDUBOY) {
			printf("%3u not run: %s\n", number, argv[i]);
			continue;
		}
		arduboyInit(&a, cart.flash);
		arduboyFx(&a, cart.fxData, cart.fxDataSize, cart.fxSave, cart.fxSaveSize);
		uint32_t pictures = 0, sounds = 0, last = 0;
		unsigned changed = 0, heard = 0, lit = 0;
		static uint8_t picture[64][128];
		struct timespec t0, t1;
		clock_gettime(CLOCK_MONOTONIC, &t0);
		for (unsigned n = 0; n < frames; n++) {
			static const uint8_t order[] = { ARDUBOY_A, 0, ARDUBOY_B, 0, ARDUBOY_RIGHT, ARDUBOY_A, ARDUBOY_DOWN, 0, ARDUBOY_LEFT, ARDUBOY_UP };
			arduboyRun(&a, press && n >= 120 && n % 20 < 8 ? order[n / 20 % sizeof(order)] : 0);
			ssdPicture(&a.s.display, picture);
			uint32_t const crc = (uint32_t) crc32(0, picture[0], sizeof(picture));
			changed += crc != last;
			last = crc;
			pictures = (uint32_t) crc32(pictures, picture[0], sizeof(picture));
			sounds = (uint32_t) crc32(sounds, (const uint8_t*) a.sound, sizeof(a.sound));
			int low = 32767, high = -32768;
			for (unsigned k = 0; k < ARDUBOY_SAMPLES; k++) {
				low = a.sound[k] < low ? a.sound[k] : low;
				high = a.sound[k] > high ? a.sound[k] : high;
			}
			heard += high - low > 200;
		}
		clock_gettime(CLOCK_MONOTONIC, &t1);
		for (unsigned k = 0; k < sizeof(picture); k++) {
			lit += picture[k / 128][k % 128] != 0;
		}
		double const seconds = (double) (t1.tv_sec - t0.tv_sec) + (double) (t1.tv_nsec - t0.tv_nsec) / 1e9;
		printf("%3u %08x %08x lit %4u changed %4u heard %4u pc %04x %s %6.0f fps %s\n", number, pictures, sounds, lit, changed, heard, a.s.cpu.pc,
			cart.fxData ? "FX" : "  ", frames / seconds, strrchr(argv[i], '/') ? strrchr(argv[i], '/') + 1 : argv[i]);
		if (folder) {
			char name[4096];
			snprintf(name, sizeof(name), "%s/%03u.pgm", folder, number);
			f = fopen(name, "wb");
			if (f) {
				fprintf(f, "P5\n128 64\n255\n");
				fwrite(picture, 1, sizeof(picture), f);
				fclose(f);
			}
		}
		cartFree(&cart);
	}
	return 0;
}
