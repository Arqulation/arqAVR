/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef W25Q_H
#define W25Q_H

// The Arduboy FX's serial flash: Winbond's W25Q128JV, 16 MiB (its data sheet, revision F).

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define W25Q_SIZE 0x1000000u
#define W25Q_SECTOR 0x1000u
// How many sectors a game may have changed. What the file gave stays as it was, so a state and a save hold
// only these; one more than that isn't written, nor is the whole chip erased. A game's save is a sector.
#define W25Q_CHANGED 16

// What the file put in the chip; the rest is erased. Not the machine's to change.
struct W25qImage {
	const uint8_t* data;
	uint32_t dataAt, dataSize;
	const uint8_t* save;
	uint32_t saveAt, saveSize;
	bool fitted;
};

struct W25qChanged {
	uint32_t sector[W25Q_CHANGED];  // its number and one; 0 for none
	uint8_t bytes[W25Q_CHANGED][W25Q_SECTOR];
};

struct W25q {
	uint64_t busyUntil;    // cycle
	uint32_t address, count;  // count: bytes of this command so far, the command itself included
	uint8_t command;
	bool selected, enabled, asleep;
	uint8_t page[256];     // a page program's bytes, 0xFF where none came
};

// Lays the game's data out as it expects it: at the chip's end, the save in the last sectors and the
// data in the pages before it.
void w25qFit(struct W25qImage* image, const uint8_t* data, size_t dataSize, const uint8_t* save, size_t saveSize);
void w25qSelect(struct W25q* f, const struct W25qImage* image, struct W25qChanged* changed, bool selected, uint64_t now, uint32_t clock);
// A byte in, and the one the chip sends meanwhile
uint8_t w25qByte(struct W25q* f, const struct W25qImage* image, const struct W25qChanged* changed, uint8_t in, uint64_t now);

#endif
