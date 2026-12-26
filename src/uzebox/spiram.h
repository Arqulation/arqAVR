/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef SPIRAM_H
#define SPIRAM_H

// The Uzebox's added RAM: Microchip's 23LC1024, 128K on the SPI bus (its data sheet, DS20005142C). Only
// one bit wide: nothing on the Uzebox can speak its two and four bit modes.

#include <stdbool.h>
#include <stdint.h>

#define SPIRAM_SIZE 0x20000u

struct SpiRam {
	uint32_t address, count;  // count: bytes since it was selected, up to the first of data
	uint8_t command, mode;
	bool selected;
	uint8_t bytes[SPIRAM_SIZE];
};

void spiRamReset(struct SpiRam* r);
void spiRamSelect(struct SpiRam* r, bool selected);
// A byte in, and the one the chip sends meanwhile
uint8_t spiRamByte(struct SpiRam* r, uint8_t in);

#endif
