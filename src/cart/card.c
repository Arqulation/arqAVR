/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "cart/card.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SECTOR 512u
// The partition begins here; then its boot sector, two FATs, the root folder and the clusters
#define PARTITION 128u
#define CLUSTERS 32512u  // FAT16 has 4085 to 65524
#define FAT_SECTORS ((CLUSTERS + 2) * 2 / SECTOR + 1)
#define ROOT_SECTORS (CARD_FILES_MOST * 32 / SECTOR)
#define DATA (PARTITION + 1 + 2 * FAT_SECTORS + ROOT_SECTORS)
// 2026-01-01, on every file: the same files always make the same card
#define DATE ((2026 - 1980) << 9 | 1 << 5 | 1)

static void put16(uint8_t* p, uint32_t v) {
	p[0] = (uint8_t) v;
	p[1] = (uint8_t) (v >> 8);
}

static void put32(uint8_t* p, uint32_t v) {
	put16(p, v);
	put16(p + 2, v >> 16);
}

// One part of a name in capitals, padded with spaces; false when it had to be changed
static bool namePart(uint8_t* out, unsigned most, const char* p, size_t n) {
	unsigned length = 0;
	bool whole = true;
	memset(out, ' ', most);
	for (size_t i = 0; i < n; i++) {
		int c = (unsigned char) p[i];
		if (c == ' ' || c == '.') {
			whole = false;
			continue;
		}
		if (length == most) {
			return false;
		}
		c = c >= 'a' && c <= 'z' ? c - 32 : c;
		if (c < 0x21 || c > 0x7E || strchr("\"*+,/:;<=>?[\\]|", c)) {
			c = '_';
			whole = false;
		}
		out[length++] = (uint8_t) c;
	}
	return whole;
}

static bool nameTaken(const uint8_t* root, unsigned count, const uint8_t* name) {
	for (unsigned i = 0; i < count; i++) {
		if (!memcmp(root + 32 * i, name, 11)) {
			return true;
		}
	}
	return false;
}

// Its 8.3 name: LONGNA~1.DAT for one that is too long or already there
static void shortName(uint8_t* out, const char* name, size_t n, const uint8_t* root, unsigned count) {
	for (size_t i = n; i--;) {
		if (name[i] == '/' || name[i] == '\\') {
			name += i + 1;
			n -= i + 1;
			break;
		}
	}
	size_t dot = n;
	while (dot && name[dot - 1] != '.') {
		dot--;
	}
	size_t const base = dot > 1 ? dot - 1 : n;
	bool whole = namePart(out, 8, name, base);
	whole &= namePart(out + 8, 3, name + (dot > 1 ? dot : n), dot > 1 ? n - dot : 0);
	if (whole && out[0] != ' ' && !nameTaken(root, count, out)) {
		return;
	}
	unsigned length = 0;
	while (length < 8 && out[length] != ' ') {
		length++;
	}
	for (unsigned i = 1;; i++) {
		char tail[12];
		unsigned const t = (unsigned) snprintf(tail, sizeof(tail), "~%u", i);
		memcpy(out + (length + t > 8 ? 8 - t : length), tail, t);
		if (!nameTaken(root, count, out)) {
			return;
		}
	}
}

uint8_t* cardMake(const struct CardFile* files, unsigned count, size_t* size, uint32_t* sectors) {
	if (count > CARD_FILES_MOST) {
		return NULL;
	}
	// The smallest clusters the files fit in with room left: a card of 64 MiB to 508
	uint32_t per = 4, used;
	for (;; per *= 2) {
		used = 0;
		for (unsigned i = 0; i < count; i++) {
			size_t const n = files[i].size / (per * SECTOR) + (files[i].size % (per * SECTOR) != 0);
			if (n > CLUSTERS - used) {
				used = CLUSTERS;
				break;
			}
			used += (uint32_t) n;
		}
		if (used <= CLUSTERS - 1024) {
			break;
		}
		if (per == 32) {
			return NULL;
		}
	}
	*size = ((size_t) DATA + (size_t) used * per) * SECTOR;
	uint8_t* const card = calloc(1, *size);
	if (!card) {
		return NULL;
	}
	uint32_t const inPartition = DATA - PARTITION + CLUSTERS * per;
	*sectors = (PARTITION + inPartition + 511) & ~511u;

	uint8_t* const entry = card + 446;
	memcpy(entry, (const uint8_t[]) { 0, 0xFE, 0xFF, 0xFF, 0x06, 0xFE, 0xFF, 0xFF }, 8);
	put32(entry + 8, PARTITION);
	put32(entry + 12, inPartition);
	put16(card + 510, 0xAA55);

	uint8_t* const boot = card + PARTITION * SECTOR;
	memcpy(boot, "\xEB\x3C\x90" "ARQAVR  ", 11);
	put16(boot + 11, SECTOR);
	boot[13] = (uint8_t) per;
	put16(boot + 14, 1);
	boot[16] = 2;
	put16(boot + 17, CARD_FILES_MOST);
	boot[21] = 0xF8;
	put16(boot + 22, FAT_SECTORS);
	put16(boot + 24, 63);
	put16(boot + 26, 255);
	put32(boot + 28, PARTITION);
	put32(boot + 32, inPartition);
	boot[36] = 0x80;
	boot[38] = 0x29;
	put32(boot + 39, 0x56415141);
	memcpy(boot + 43, "NO NAME    FAT16   ", 19);
	put16(boot + 510, 0xAA55);

	uint8_t* const fat = boot + SECTOR;
	uint8_t* const root = fat + 2 * FAT_SECTORS * SECTOR;
	put16(fat, 0xFFF8);
	put16(fat + 2, 0xFFFF);
	uint32_t cluster = 2;
	for (unsigned i = 0; i < count; i++) {
		uint8_t* const e = root + 32 * i;
		uint8_t name[11];
		shortName(name, files[i].name, files[i].nameLength, root, i);
		memcpy(e, name, 11);
		e[11] = 0x20;
		put16(e + 16, DATE);
		put16(e + 18, DATE);
		put16(e + 24, DATE);
		put32(e + 28, (uint32_t) files[i].size);
		if (!files[i].size) {
			continue;
		}
		put16(e + 26, cluster);
		memcpy(card + (DATA + (size_t) (cluster - 2) * per) * SECTOR, files[i].bytes, files[i].size);
		uint32_t const n = (uint32_t) ((files[i].size - 1) / (per * SECTOR) + 1);
		for (uint32_t k = 0; k < n; k++, cluster++) {
			put16(fat + 2 * cluster, k + 1 < n ? cluster + 1 : 0xFFFF);
		}
	}
	memcpy(fat + FAT_SECTORS * SECTOR, fat, FAT_SECTORS * SECTOR);
	return card;
}
