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

// avrun [-f frames] [-p folder] [-b] [-g scans] [-c] games: runs each game and prints a line: the checksum of all its
// pictures and all its sound, the dots lit at the end, how many frames changed the picture, how many
// had sound, and its speed. -b presses the buttons in a set order (else none are). -p writes the last picture there, as
// NUMBER.pgm by the game's place in the list. -g blends that many of the display's scans. With -c, also its flicker:
// the dots that change at least three times in seven scans, a frame, and then how much a dot changes from
// one picture to the next (thousandths of white) with no blending and with 2, 3, 4, 6 and 8 scans, and
// the frames the automatic
// blending was on for, and the least and most contrast after half a second.

int main(int argc, char** argv) {
	unsigned frames = 600, number = 0, blend = 0;
	const char* folder = NULL;
	bool press = false, flickers = false;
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
		if (!strcmp(argv[i], "-g") && i + 1 < argc) {
			blend = (unsigned) atoi(argv[++i]) % (SSD1306_SCANS + 1);
			continue;
		}
		if (!strcmp(argv[i], "-b")) {
			press = true;
			continue;
		}
		if (!strcmp(argv[i], "-c")) {
			flickers = true;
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
		static const uint8_t blends[6] = { 0, 2, 3, 4, 6, 8 };
		static uint8_t blended[6][2][64][128];
		uint64_t flicker = 0, moved[6] = { 0 };
		bool half = false;
		uint8_t dimmest = 255, brightest = 0, score = 0;
		unsigned blending = 0, shining = 0;
		struct timespec t0, t1;
		clock_gettime(CLOCK_MONOTONIC, &t0);
		for (unsigned n = 0; n < frames; n++) {
			static const uint8_t order[] = { ARDUBOY_A, 0, ARDUBOY_B, 0, ARDUBOY_RIGHT, ARDUBOY_A, ARDUBOY_DOWN, 0, ARDUBOY_LEFT, ARDUBOY_UP };
			arduboyRun(&a, press && n >= 120 && n % 20 < 8 ? order[n / 20 % sizeof(order)] : 0);
			ssdPicture(&a.s.display, blend, picture);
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
			half |= (a.s.data[0xC4] & 0x40) != 0;
			shining += a.light[0] || a.light[1] || a.light[2];
			if (flickers) {
				uint8_t const contrast = a.s.display.contrast;
				dimmest = n >= 30 && contrast < dimmest ? contrast : dimmest;
				brightest = n >= 30 && contrast > brightest ? contrast : brightest;
				blending += ssdAutoBlend(&a.s.display, &score) != 0;
				flicker += ssdFlicker(&a.s.display);
				for (unsigned k = 0; k < 6; k++) {
					uint8_t* const now = blended[k][n & 1][0];
					const uint8_t* const before = blended[k][~n & 1][0];
					ssdPicture(&a.s.display, blends[k], blended[k][n & 1]);
					for (unsigned j = 0; n && j < 64 * 128; j++) {
						moved[k] += (unsigned) abs(now[j] - before[j]);
					}
				}
			}
		}
		clock_gettime(CLOCK_MONOTONIC, &t1);
		for (unsigned k = 0; k < sizeof(picture); k++) {
			lit += picture[k / 128][k % 128] != 0;
		}
		double const seconds = (double) (t1.tv_sec - t0.tv_sec) + (double) (t1.tv_nsec - t0.tv_nsec) / 1e9;
		printf("%3u %08x %08x lit %4u changed %4u heard %4u pc %04x %s %6.0f fps %s\n", number, pictures, sounds, lit, changed, heard, a.s.cpu.pc,
			cart.fxData ? "FX" : "  ", frames / seconds, strrchr(argv[i], '/') ? strrchr(argv[i], '/') + 1 : argv[i]);
		if (flickers) {
			printf("    flicker %5.0f moved", (double) flicker / frames);
			for (unsigned k = 0; k < 6; k++) {
				printf(" %5.1f", (double) moved[k] / 255 / frames / (64 * 128) * 1000);
			}
			printf(" auto %u contrast %u %u light %u%s\n", blending, dimmest, brightest, shining, half ? " half clocks" : "");
		}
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
