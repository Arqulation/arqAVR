/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "cart/card.h"
#include "uzebox/sdcard.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// sdtest [card.img]: the SD card's answers to each command, in the order a driver gives them, with a
// card made of files here; the card is written to card.img, for fsck.fat to look at. Exits 1 when any is wrong.

static struct SdCard card;
static struct SdImage image;
static struct SdChanges changes;
static unsigned checks, failed;

static void check(bool ok, const char* what) {
	checks++;
	if (!ok) {
		printf("FAIL %s\n", what);
		failed++;
	}
}

static uint8_t swap(uint8_t v) {
	return sdByte(&card, &image, &changes, v);
}

static uint8_t crc7(const uint8_t* p) {
	unsigned crc = 0;
	for (unsigned i = 0; i < 40; i++) {
		unsigned const bit = p[i / 8] >> (7 - i % 8) & 1;
		crc = (crc << 1 & 0x7F) ^ ((crc >> 6 ^ bit) & 1 ? 9 : 0);
	}
	return (uint8_t) (crc << 1 | 1);
}

static unsigned crc16(const uint8_t* p, unsigned n) {
	unsigned crc = 0;
	for (unsigned i = 0; i < 8 * n; i++) {
		unsigned const bit = p[i / 8] >> (7 - i % 8) & 1;
		crc = (crc << 1 & 0xFFFF) ^ ((crc >> 15 ^ bit) & 1 ? 0x1021 : 0);
	}
	return crc;
}

static uint8_t answered(void) {
	uint8_t v = 0xFF;
	for (unsigned i = 0; i < 8 && v & 0x80; i++) {
		v = swap(0xFF);
	}
	return v;
}

static uint8_t raw(unsigned index, uint32_t argument, int crc) {
	uint8_t c[6] = { (uint8_t) (0x40 | index), (uint8_t) (argument >> 24), (uint8_t) (argument >> 16), (uint8_t) (argument >> 8), (uint8_t) argument };
	c[5] = crc < 0 ? crc7(c) : (uint8_t) crc;
	sdSelect(&card, true);
	for (unsigned i = 0; i < 6; i++) {
		swap(c[i]);
	}
	if (index == 12) {
		swap(0xFF);
	}
	return answered();
}

static uint8_t command(unsigned index, uint32_t argument) {
	return raw(index, argument, -1);
}

static bool block(uint8_t* to, unsigned n) {
	unsigned i = 0;
	while (i < 1000 && swap(0xFF) != 0xFE) {
		i++;
	}
	for (unsigned k = 0; k < n; k++) {
		to[k] = swap(0xFF);
	}
	unsigned const crc = swap(0xFF) << 8;
	return i < 1000 && (crc | swap(0xFF)) == crc16(to, n);
}

static uint8_t give(uint8_t token, const uint8_t* from, bool right) {
	swap(0xFF);
	swap(token);
	for (unsigned i = 0; i < 512; i++) {
		swap(from[i]);
	}
	unsigned const crc = crc16(from, 512) ^ (right ? 0 : 1);
	swap((uint8_t) (crc >> 8));
	swap((uint8_t) crc);
	uint8_t const v = swap(0xFF) & 0x1F;
	unsigned busy = 0;
	while (busy < 10000 && swap(0xFF) != 0xFF) {
		busy++;
	}
	return busy && busy < 10000 ? v : 0xFF;
}

int main(int argc, char** argv) {
	static uint8_t data[3][70000];
	for (unsigned i = 0; i < sizeof(data); i++) {
		data[i / sizeof(*data)][i % sizeof(*data)] = (uint8_t) (i * 2654435761u >> 24);
	}
	struct CardFile const files[] = {
		{ "SCORES.DAT", 10, data[0], 512 },
		{ "music/a long name.pcm", 21, data[1], 70000 },
		{ "A LONG NAME 2.PCM", 17, data[2], 2048 },
		{ "empty", 5, data[0], 0 },
	};
	size_t size;
	uint32_t sectors;
	uint8_t* const bytes = cardMake(files, 4, &size, &sectors);
	check(bytes && sectors % 512 == 0 && size / 512 < sectors, "a card is made");
	if (!bytes) {
		return 1;
	}
	const uint8_t* const root = bytes + 128 * 512 + 512 + 2 * 512 * (bytes[128 * 512 + 22] | bytes[128 * 512 + 23] << 8);
	check(!memcmp(root, "SCORES  DAT", 11) && !memcmp(root + 32, "ALONGN~1PCM", 11) && !memcmp(root + 64, "ALONGN~2PCM", 11) &&
		!memcmp(root + 96, "EMPTY      ", 11), "its files' names");
	if (argc > 1) {
		FILE* const f = fopen(argv[1], "wb");
		if (!f || fwrite(bytes, 1, size, f) != size || fseek(f, (long) sectors * 512 - 1, SEEK_SET) || fputc(0, f) < 0 || fclose(f)) {
			return 2;
		}
	}
	sdImageMake(&image, bytes, size, sectors);
	sdPowerUp(&card);
	uint8_t got[512];

	check(command(1, 0) == 0xFF, "silent until CMD0");
	check(raw(0, 0, 0x94) == 0xFF, "CMD0 needs its CRC");
	sdSelect(&card, false);
	check(swap(0x40) == 0xFF, "silent when not selected");
	check(raw(0, 0, 0x95) == 1, "CMD0");
	check(command(17, 0) == 5, "no reads while idle");
	check(raw(8, 0x1AA, 0) == 9, "CMD8 needs its CRC");
	check(command(8, 0x1AA) == 1 && !swap(0xFF) && !swap(0xFF) && swap(0xFF) == 1 && swap(0xFF) == 0xAA, "CMD8 echoes");
	check(command(41, 0) == 5, "CMD41 alone isn't one");
	check(command(55, 0) == 1 && command(41, 1u << 30) == 1 && command(55, 0) == 1 && command(41, 1u << 30) == 0, "ACMD41 ends the start");
	check(command(58, 0) == 0 && swap(0xFF) == 0x80 && swap(0xFF) == 0xFF && swap(0xFF) == 0x80 && !swap(0xFF), "not high capacity");
	check(command(9, 0) == 0 && block(got, 16), "the CSD comes");
	uint32_t const size1 = ((got[6] & 3u) << 10 | got[7] << 2 | got[8] >> 6) + 1;
	check(size1 << (2 + ((got[9] & 3) << 1 | got[10] >> 7)) == sectors && (got[5] & 15) == 9, "the CSD's size");
	check(command(10, 0) == 0 && block(got, 16), "the CID comes");
	check(raw(17, 0, 0) == 0 && block(got, 512) && !memcmp(got, bytes, 512), "a block, its CRC not looked at");
	check(command(16, 16) == 0 && command(17, 446) == 0 && block(got, 16) && !memcmp(got, bytes + 446, 16), "part of a block");
	check(command(17, 500) == 0x20, "not across blocks");
	check(command(16, 513) == 0x40 && command(16, 512) == 0, "block lengths");
	check(command(17, sectors * 512u) == 0x40, "not past the end");
	check(command(17, sectors * 512u - 512) == 0 && block(got, 512) && !got[0], "the last block");
	bool many = command(18, 128 * 512) == 0;
	for (unsigned i = 0; i < 5; i++) {
		many &= block(got, 512) && !memcmp(got, bytes + (128 + i) * 512, 512);
	}
	check(many, "blocks one after another");
	check(command(12, 0) == 0 && swap(0xFF) == 0xFF, "CMD12 stops them");
	check(command(59, 1) == 0 && raw(13, 0, 0x01) == 8 && command(13, 0) == 0 && !swap(0xFF), "CRCs on");
	check(command(24, 5120) == 0 && give(0xFE, data[1], false) == 0x0B, "a block with a wrong CRC is refused");
	check(command(17, 5120) == 0 && block(got, 512) && !got[1], "and not written");
	check(command(24, 5120) == 0 && give(0xFE, data[1], true) == 5, "a block is written");
	check(command(17, 5120) == 0 && block(got, 512) && !memcmp(got, data[1], 512), "and read back");
	check(command(24, 5121) == 0x20, "writes are whole blocks");
	check(command(25, 10240) == 0 && give(0xFC, data[1], true) == 5 && give(0xFC, data[2], true) == 5, "blocks are written together");
	swap(0xFD);
	unsigned busy = 0;
	while (busy < 1000 && (swap(0xFF) != 0xFF || busy < 2)) {
		busy++;
	}
	check(command(55, 0) == 0 && command(22, 0) == 0 && block(got, 4) && got[3] == 2, "and counted");
	check(command(17, 10752) == 0 && block(got, 512) && !memcmp(got, data[2], 512) && changes.used == 3, "and read back too");
	unsigned written = 0;
	while (command(24, 512 * (1000 + written)) == 0 && give(0xFE, data[0], true) == 5) {
		written++;
	}
	check(written == SD_CHANGED_MOST - 3 && command(24, 5120) == 0 && give(0xFE, data[2], true) == 5, "a full card still changes what it has");
	struct SdImage other = image;
	other.mark++;
	image = other;
	check(command(17, 5120) == 0 && block(got, 512) && !got[1], "another card has none of it");
	printf("sdtest: %u checks, %u wrong\n", checks, failed);
	free(bytes);
	return failed != 0;
}
