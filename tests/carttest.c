/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "cart/cart.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

// carttest [files]: the game loader against files made here, good and damaged; then each file named is
// loaded and a line printed for it. Exits 1 when any of it fails.

static unsigned failed;

static void check(bool ok, const char* what) {
	if (!ok) {
		printf("FAIL %s\n", what);
		failed++;
	}
}

static void made(void) {
	static struct Cart c;
	const char* why;
	static const char hex[] = ":0400000001020304F2\r\n:02000002080 0F4\r\n";
	check(!cartLoad(&c, (const uint8_t*) hex, sizeof(hex) - 1, NULL, &why), "a broken record is refused");
	static const char good[] = ":0400000001020304F2\n:020000020700F5\n:01000000AA55\n:00000001FF\n";
	check(cartLoad(&c, (const uint8_t*) good, sizeof(good) - 1, NULL, &why) && c.machine == CART_ARDUBOY &&
		c.flash[3] == 4 && c.flash[4] == 0xFF && c.flash[0x7000] == 0xAA && c.programEnd == 0x7001, "HEX with a segment");
	cartFree(&c);
	static const char sum[] = ":0400000001020304F3\n:00000001FF\n";
	check(!cartLoad(&c, (const uint8_t*) sum, sizeof(sum) - 1, NULL, &why), "a wrong checksum is refused");
	static const char far[] = ":020000040001F9\n:01000000AA55\n:00000001FF\n";
	check(!cartLoad(&c, (const uint8_t*) far, sizeof(far) - 1, NULL, &why), "past the flash is refused");
	static const char big[] = ":020000020800F4\n:01000000AA55\n:00000001FF\n";
	check(cartLoad(&c, (const uint8_t*) big, sizeof(big) - 1, NULL, &why) && c.machine == CART_UZEBOX && c.flashSize == 0x10000,
		"HEX too large for the Arduboy is the Uzebox's");
	cartFree(&c);
	for (unsigned n = 27; n < 30; n++) {
		char jumps[30 * 20 + 16];
		size_t at = 0;
		for (unsigned i = 0; i < n; i++) {
			at += (size_t) snprintf(jumps + at, sizeof(jumps) - at, ":04%04X000C940000%02X\n", 4 * i, (0u - 4 - 4 * i - 0x0C - 0x94) & 0xFF);
		}
		check(cartLoad(&c, (const uint8_t*) jumps, at, NULL, &why) && c.machine == (n == 28 ? CART_UZEBOX : CART_ARDUBOY), "HEX by its vectors");
		cartFree(&c);
	}
	uint8_t uze[512 + 4] = "UZEBOX\1";
	uze[8] = 4;
	memcpy(uze + 512, "\1\2\3\4", 4);
	uint32_t const crc = (uint32_t) crc32(0, uze + 512, 4);
	for (int i = 0; i < 4; i++) {
		uze[0x14E + i] = (uint8_t) (crc >> 8 * i);
	}
	check(cartLoad(&c, uze, sizeof(uze), NULL, &why) && c.machine == CART_UZEBOX && c.flash[3] == 4 && c.flashSize == 0x10000, ".uze");
	check(!c.mouse && !c.turns, "a .uze that asks for nothing");
	uze[0x193] = 1;
	uze[0x194] = 4 | 16;
	check(cartLoad(&c, uze, sizeof(uze), NULL, &why) && c.mouse && c.turns == 3 && c.mirror == 2, "a .uze that asks for a mouse and a turned, mirrored screen");
	uze[0x193] = uze[0x194] = 0;
	check(cartLoad(&c, uze, sizeof(uze), NULL, &why) && !c.mouse && !c.turns && !c.mirror, "and the next that doesn't");
	cartGiveItself(&c, "a/GAME.UZE", uze, sizeof(uze));
	check(!c.card, "a .uze of only a program makes no card");
	uint8_t more[1536] = { 0 };
	memcpy(more, uze, sizeof(uze));
	cartGiveItself(&c, "a/GAME.UZE", more, sizeof(more));
	check(!c.card, "nor does one with only padding after it");
	memcpy(more + 1024, "file", 4);
	cartGiveItself(&c, "a/GAME.UZE", more, sizeof(more));
	bool found = false;
	for (size_t i = 0; c.card && i + 1536 <= c.cardSize; i += 512) {
		found |= !memcmp(c.card + i, more, sizeof(more));
	}
	check(found, "one with files packed in is on its card");
	cartFree(&c);
	uze[514] ^= 1;
	check(!cartLoad(&c, uze, sizeof(uze), NULL, &why), "a damaged .uze is refused");
	uze[8] = 5;
	check(!cartLoad(&c, uze, sizeof(uze), NULL, &why), "a short .uze is refused");
	check(!cartLoad(&c, uze, 0, NULL, &why), "an empty file is refused");
}

int main(int argc, char** argv) {
	made();
	static struct Cart c;
	for (int i = 1; i < argc; i++) {
		FILE* const f = fopen(argv[i], "rb");
		uint8_t* const data = malloc(32 << 20);
		size_t const size = f && data ? fread(data, 1, 32 << 20, f) : 0;
		if (f) {
			fclose(f);
		}
		// A copy of just its size, so the sanitizers see a read past it
		uint8_t* const exact = malloc(size ? size : 1);
		if (data && exact) {
			memcpy(exact, data, size);
		}
		free(data);
		const char* why = "no memory";
		if (exact && cartLoad(&c, exact, size, NULL, &why)) {
			printf("%s %5u %08x fx %zu save %zu\n", c.machine == CART_UZEBOX ? "uze" : "ard", c.programEnd,
				(unsigned) crc32(0, c.flash, c.flashSize), c.fxDataSize, c.fxSaveSize);
			// Cut short anywhere, it may fail but not misbehave
			for (unsigned k = 1; k < 8; k++) {
				uint8_t* const cut = malloc(size * k / 8 + 1);
				if (cut) {
					cartFree(&c);
					memcpy(cut, exact, size * k / 8);
					if (cartLoad(&c, cut, size * k / 8, NULL, &why)) {
						cartFree(&c);
					}
					free(cut);
				}
			}
			cartFree(&c);
		} else {
			printf("FAIL %s: %s\n", argv[i], why);
			failed++;
		}
		free(exact);
	}
	printf("%u failed\n", failed);
	return failed != 0;
}
