/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef CARD_H
#define CARD_H

// Makes the contents of an SD card for the Uzebox: one FAT16 partition with files in its root folder.

#include <stddef.h>
#include <stdint.h>

#define CARD_FILES_MOST 512

struct CardFile {
	const char* name;  // may have folders before it, which are left out; not terminated
	size_t nameLength;
	const uint8_t* bytes;
	size_t size;
};

// The start of the card, for the caller to free; the rest of its sectors are zeros. NULL when they don't
// fit or there is no memory.
uint8_t* cardMake(const struct CardFile* files, unsigned count, size_t* size, uint32_t* sectors);

#endif
