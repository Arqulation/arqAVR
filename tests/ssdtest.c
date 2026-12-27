/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "arduboy/ssd1306.h"

#include <stdio.h>
#include <string.h>

// Checks the display's scan, scrolling and blending against its data sheet (sections 8.3, 9 and 10.2).

#define HZ 16000000

static unsigned checks, bad;

static void check(bool good, const char* what) {
	checks++;
	if (!good) {
		bad++;
		printf("wrong: %s\n", what);
	}
}

static void send(struct Ssd1306* d, const uint8_t* bytes, unsigned n) {
	for (unsigned i = 0; i < n; i++) {
		ssdCommand(d, bytes[i]);
	}
}
#define SEND(d, ...) send(d, (const uint8_t[]) { __VA_ARGS__ }, sizeof((const uint8_t[]) { __VA_ARGS__ }))

// Runs until that many scans have ended, and gives the cycles they took
static uint64_t scans(struct Ssd1306* d, unsigned n) {
	uint64_t const start = d->next;
	while (n--) {
		do {
			ssdRun(d, d->next, HZ);
		} while (d->row);
	}
	return d->next - start;
}

static bool lit(const struct Ssd1306* d, unsigned com, unsigned segment) {
	static uint8_t out[64][128];
	ssdPicture(d, 0, out);
	return out[63 - com][127 - segment] != 0;
}

int main(void) {
	static struct Ssd1306 d;
	static uint8_t out[64][128];
	ssdReset(&d);
	d.next = 0;
	SEND(&d, 0xAF);
	// After reset: 370 kHz over 1 * 54 * 64, so a scan is 149449 cycles of 16 MHz; a row's part is dropped
	uint64_t const reset = scans(&d, 1);
	check(reset > 149449 - 64 && reset <= 149449, "the scan after reset");
	SEND(&d, 0xD5, 0x81);
	uint64_t const half = scans(&d, 1);
	check(half > 2 * 149449 - 64 && half <= 2 * 149449, "the divider");
	SEND(&d, 0xD5, 0x80, 0xD9, 0xF1);
	uint64_t const longer = scans(&d, 1);
	check(longer > 182659 - 64 && longer <= 182660, "the precharge periods");  // 66 clocks a row
	SEND(&d, 0xD9, 0x22, 0xA8, 31);
	uint64_t const short32 = scans(&d, 1);
	check(short32 > 74724 - 32 && short32 <= 74725, "32 rows");
	SEND(&d, 0xA8, 63);
	scans(&d, 1);

	// One dot at page 2, segment 127; right by a column every 2 frames, pages 2 and 3: it comes round to 0
	memset(d.ram, 0, sizeof(d.ram));
	d.ram[2][127] = 1;
	d.ram[4][127] = 1;
	SEND(&d, 0x26, 0, 2, 7, 3, 0, 0xFF);
	scans(&d, 4);
	check(lit(&d, 16, 127), "nothing moves before 2Fh");
	SEND(&d, 0x2F);
	scans(&d, 1);
	check(lit(&d, 16, 127), "nor before its interval");
	scans(&d, 1);
	check(!lit(&d, 16, 127) && lit(&d, 16, 0), "right by one, round the end");
	check(lit(&d, 32, 127), "other pages stay");
	scans(&d, 6);
	check(lit(&d, 16, 3), "right by three more in six frames");
	SEND(&d, 0x2E);
	scans(&d, 6);
	check(lit(&d, 16, 3), "2Eh stops it");
	SEND(&d, 0x27, 0, 2, 4, 2, 0, 0xFF, 0x2F);
	scans(&d, 12);
	check(lit(&d, 16, 127), "left by four at three frames each");
	SEND(&d, 0x2E);

	// Up by one row and right by one column each step, in rows 16 to 31 only
	memset(d.ram, 0, sizeof(d.ram));
	d.ram[2][10] = 1;     // row 16
	d.ram[0][20] = 1;     // row 0, outside
	SEND(&d, 0xA3, 16, 16, 0x29, 0, 2, 7, 3, 1, 0x2F);
	scans(&d, 2);
	check(lit(&d, 31, 11), "the area's first row comes round to its last");
	check(lit(&d, 0, 20), "a row outside the area stays");
	scans(&d, 2);
	check(lit(&d, 30, 12), "and goes up");
	SEND(&d, 0x2E, 0xA3, 0, 64);

	// Lit in one scan of four: a quarter of the light over any four, and none of it moves. A quarter of the
	// light is level 136 of 255 at gamma 2.2.
	SEND(&d, 0x81, 0xCF);
	scans(&d, 1);
	memset(d.ram, 0, sizeof(d.ram));
	for (unsigned i = 0; i < 16; i++) {
		d.ram[0][5] = i % 4 == 0;
		ssdRun(&d, d.next, HZ);  // a row of the next scan too, for the rows' ages to differ
		scans(&d, 1);
		if (i >= 8) {
			ssdPicture(&d, 4, out);
			check(out[63][122] == 136, "a quarter lit is a quarter bright");
			ssdPicture(&d, 8, out);
			check(out[63][122] == 136, "over eight too");
		}
	}
	// Of 128 * 64 dots, those turned on and off: every scan 6 times in 7 scans, every second one 3, every
	// third 2
	for (unsigned every = 1; every <= 3; every++) {
		uint8_t score = 0;
		unsigned most = 0, blend = 0;
		for (unsigned i = 0; i < 60; i++) {
			memset(d.ram, i / every % 2 ? 0xFF : 0, sizeof(d.ram));
			scans(&d, 1);
			unsigned const n = i >= 8 ? ssdFlicker(&d) : 0;
			most = n > most ? n : most;
			blend = ssdAutoBlend(&d, &score);
		}
		check(most == (every < 3 ? 128 * 64 : 0), "the dots that flicker");
		check(blend == (every < 3 ? 4 : 0), "the automatic blending");
	}
	memset(d.ram, 0, sizeof(d.ram));
	SEND(&d, 0xA7);
	scans(&d, 8);
	ssdPicture(&d, 8, out);
	check(out[0][0] == 255, "inverted");
	// 52 of 208: the same quarter, by contrast
	SEND(&d, 0x81, 51);
	ssdPicture(&d, 0, out);
	check(out[0][0] == 136, "contrast");
	scans(&d, 8);
	ssdPicture(&d, 2, out);
	check(out[0][0] == 136, "contrast blended");
	SEND(&d, 0xAE);
	scans(&d, 8);
	ssdPicture(&d, 8, out);
	check(out[0][0] == 0, "off");
	printf("ssdtest: %u checks, %u wrong\n", checks, bad);
	return bad != 0;
}
