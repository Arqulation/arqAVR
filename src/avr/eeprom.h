/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef AVR_EEPROM_H
#define AVR_EEPROM_H

#include <stdint.h>

// A megaAVR's EEPROM, through EECR, EEDR and EEAR: r is EECR's place in the data space, the others after it.
struct Eeprom {
	uint64_t done;   // the cycle a write ends
	uint64_t armed;  // EEMPE is set until this one
};

// EECR written: gives the cycles the CPU stands still for.
unsigned eepromControl(struct Eeprom* e, uint8_t* memory, unsigned size, uint8_t* r, uint8_t v, uint64_t now, uint32_t hz);
// EECR as it reads now
uint8_t eepromStatus(const struct Eeprom* e, uint8_t control, uint64_t now);

#endif
