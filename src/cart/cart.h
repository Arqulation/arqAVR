/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef CART_H
#define CART_H

// A game's file, read into what the machine is given: the program flash, and for an Arduboy FX the
// data its serial flash holds.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define CART_FLASH_MOST 0x10000

enum CartMachine {
	CART_ARDUBOY,
	CART_UZEBOX,
};

struct Cart {
	enum CartMachine machine;
	uint8_t flash[CART_FLASH_MOST];  // erased flash (0xFF) where the file has nothing
	uint32_t flashSize;              // the chip's: 32K or 64K
	uint32_t programEnd;             // the address after the last byte the file has
	uint8_t* fxData;                 // the FX chip's data and first save, NULL without
	size_t fxDataSize;
	uint8_t* fxSave;
	size_t fxSaveSize;
	uint8_t* card;                   // the start of the Uzebox's SD card, zeros after it; NULL without
	size_t cardSize;
	uint32_t cardSectors;            // the whole card's
	bool mini;                       // the build is the Arduboy Mini's
	bool mouse;                      // the .uze header asks for a mouse
	uint8_t turns;                   // and for the screen to be turned, in quarters clockwise,
	uint8_t mirror;                  // and mirrored: 1 left to right, 2 top to bottom
};

// Reads a game: Intel HEX (.hex), an .arduboy package, a .uze, or a .zip holding any of them. wanted is
// the name of the file in the .zip to take, NULL for the first game in it. False when it isn't one or is
// damaged, with why in *error and nothing left allocated.
// Whether a package's build for the Arduboy Mini is taken first from now on, else last of those named
void cartPreferMini(bool mini);
bool cartLoad(struct Cart* cart, const uint8_t* data, size_t size, const char* wanted, const char** error);
// Gives a loaded Arduboy game the FX data kept beside it; the bytes are copied.
bool cartGiveFx(struct Cart* cart, const uint8_t* data, size_t size);
// Gives a loaded Uzebox game a card image, the whole of a card with its partition table; it is the
// cart's from then on. False, and still the caller's, when no card is that size.
bool cartGiveCard(struct Cart* cart, uint8_t* image, size_t size);
// Gives a Uzebox game loaded from a loose .uze a card with that file on it, when the game has files packed in it.
void cartGiveItself(struct Cart* cart, const char* name, const uint8_t* data, size_t size);
void cartFree(struct Cart* cart);

#endif
