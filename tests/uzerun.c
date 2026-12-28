/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "cart/cart.h"
#include "uzebox/uzebox.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <zlib.h>

// uzerun [-f frames] [-p folder] [-b] [-s] games: runs each game and prints a line, as avrun does. -s
// tells how long the sync's pulses are, where timer 1 is as each kind falls, and the lengths of lines,
// over the second half of the frames.

#define KINDS 4096
static unsigned widths[KINDS], falls[KINDS], lines[KINDS];
static uint64_t fell, before;
static uint16_t fellCount;
static bool timing;

static void syncChanged(struct Uzebox* u, uint64_t cycle, bool high) {
	struct Timer t = u->s.timers[UZEBOX_T1];
	timerCatchUp(&t, cycle, NULL, NULL);
	if (!high) {
		if (timing && cycle - before < KINDS) {
			lines[cycle - before]++;
		}
		before = fell = cycle;
		fellCount = t.count;
	} else if (timing && cycle - fell < KINDS) {
		widths[cycle - fell]++;
		falls[fellCount < KINDS ? fellCount : 0]++;
	}
}

static void show(const char* what, unsigned* counts) {
	printf("    %s:", what);
	for (unsigned i = 0; i < KINDS; i++) {
		if (counts[i]) {
			printf(" %u x%u", i, counts[i]);
		}
		counts[i] = 0;
	}
	printf("\n");
}

int main(int argc, char** argv) {
	unsigned frames = 600, number = 0;
	const char* folder = NULL;
	bool press = false, syncs = false;
	static struct Cart cart;
	static struct Uzebox u;
	for (int i = 1; i < argc; i++) {
		if (!strcmp(argv[i], "-f") && i + 1 < argc) {
			frames = (unsigned) atoi(argv[++i]);
			continue;
		}
		if (!strcmp(argv[i], "-p") && i + 1 < argc) {
			folder = argv[++i];
			continue;
		}
		if (!strcmp(argv[i], "-b") || !strcmp(argv[i], "-s")) {
			*(argv[i][1] == 'b' ? &press : &syncs) = true;
			continue;
		}
		number++;
		FILE* f = fopen(argv[i], "rb");
		static uint8_t data[1 << 20];
		size_t const size = f ? fread(data, 1, sizeof(data), f) : 0;
		if (f) {
			fclose(f);
		}
		const char* why;
		if (!cartLoad(&cart, data, size, NULL, &why) || cart.machine != CART_UZEBOX) {
			printf("%3u not run: %s\n", number, argv[i]);
			continue;
		}
		uzeboxInit(&u, cart.flash);
		uzeboxCard(&u, cart.card, cart.cardSize, cart.cardSectors);
		u.sync = syncs ? syncChanged : NULL;
		uint32_t pictures = 0, sounds = 0, last = 0;
		unsigned changed = 0, heard = 0, odd = 0;
		struct timespec t0, t1;
		clock_gettime(CLOCK_MONOTONIC, &t0);
		for (unsigned n = 0; n < frames; n++) {
			timing = n >= frames / 2;
			// Start, A, B, the directions
			static const uint16_t order[] = { 8, 0, 256, 0, 1, 128, 32, 0, 64, 16 };
			uint16_t const pads[2] = { press && n >= 180 && n % 20 < 8 ? order[n / 20 % 10] : 0, 0 };
			uint64_t const start = u.s.cpu.cycles;
			uzeboxRun(&u, pads);
			odd += n > frames / 2 && u.s.cpu.cycles - start != UZEBOX_FRAME;
			uint32_t const crc = (uint32_t) crc32(0, u.picture[0], sizeof(u.picture));
			changed += crc != last;
			last = crc;
			pictures = (uint32_t) crc32(pictures, u.picture[0], sizeof(u.picture));
			sounds = (uint32_t) crc32(sounds, (const uint8_t*) u.sound, u.samples * 2);
			int low = 32767, high = -32768;
			for (unsigned k = 0; k < u.samples; k++) {
				low = u.sound[k] < low ? u.sound[k] : low;
				high = u.sound[k] > high ? u.sound[k] : high;
			}
			heard += high - low > 200;
		}
		clock_gettime(CLOCK_MONOTONIC, &t1);
		double const seconds = (double) (t1.tv_sec - t0.tv_sec) + (double) (t1.tv_nsec - t0.tv_nsec) / 1e9;
		printf("%3u %08x %08x changed %4u heard %4u odd %4u pc %04x %6.0f fps %s\n", number, pictures, sounds, changed, heard, odd, u.s.cpu.pc,
			frames / seconds, strrchr(argv[i], '/') ? strrchr(argv[i], '/') + 1 : argv[i]);
		if (syncs) {
			show("pulses", widths);
			show("timer 1 at the falls", falls);
			show("between falls", lines);
		}
		if (folder) {
			char name[4096];
			snprintf(name, sizeof(name), "%s/%03u.ppm", folder, number);
			f = fopen(name, "wb");
			if (f) {
				fprintf(f, "P6\n%d %d\n255\n", UZEBOX_WIDTH, UZEBOX_HEIGHT);
				for (unsigned y = 0; y < UZEBOX_HEIGHT; y++) {
					for (unsigned x = 0; x < UZEBOX_WIDTH; x++) {
						uint8_t const c = u.picture[y][x];
						uint8_t const rgb[3] = { (uint8_t) ((c & 7) * 255 / 7), (uint8_t) ((c >> 3 & 7) * 255 / 7), (uint8_t) ((c >> 6) * 255 / 3) };
						fwrite(rgb, 1, 3, f);
					}
				}
				fclose(f);
			}
		}
		cartFree(&cart);
	}
	return 0;
}
