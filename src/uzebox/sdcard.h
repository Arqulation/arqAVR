/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef SDCARD_H
#define SDCARD_H

// The Uzebox's SD card, on the SPI bus: a standard capacity card as the SD Association's Physical Layer
// Simplified Specification 9.10 has it (chapter 7; the CSD is 5.3.2). The games' drivers address it by the
// byte, which only those cards take.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define SD_SECTOR 512u
// The most a card's size register can tell of with 512-byte blocks: 1 GiB
#define SD_SECTORS_MOST (1u << 21)
// Sectors a game can have changed: a write beyond them fails, as on a worn out card
#define SD_CHANGED_MOST 256u

// What is on the card, never written to: sectors past the end of bytes are zeros.
struct SdImage {
	const uint8_t* bytes;
	size_t size;
	uint32_t sectors;  // 0 is no card
	uint32_t mark;     // tells one card's contents from another's
};

// What a game wrote, kept in its save. For another card's contents it doesn't apply.
struct SdChanges {
	uint32_t mark, used;
	struct {
		uint32_t sector;
		uint8_t bytes[SD_SECTOR];
	} list[SD_CHANGED_MOST];
};

struct SdCard {
	uint32_t address;      // of the block being read or written
	uint32_t written;      // blocks the last write command wrote
	uint16_t count;        // bytes of it so far
	uint16_t length;       // of a block to read (CMD16)
	uint16_t crc;
	uint8_t phase, commandCount, outCount, outAt, wait, tries;
	uint8_t command[6];
	uint8_t out[8];        // what it answers next
	uint8_t reg[64];       // a register being read
	uint8_t block[SD_SECTOR + 2];  // being written
	bool selected, spi, idle, checks, application, many;
};

void sdImageMake(struct SdImage* image, const uint8_t* bytes, size_t size, uint32_t sectors);
// The card as it is put in
void sdPowerUp(struct SdCard* c);
void sdSelect(struct SdCard* c, bool selected);
// A byte in, and the one the card sends meanwhile
uint8_t sdByte(struct SdCard* c, const struct SdImage* image, struct SdChanges* changes, uint8_t in);
// After a state is put back
void sdLoaded(struct SdCard* c);

#endif
