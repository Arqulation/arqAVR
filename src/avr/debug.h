/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef AVR_DEBUG_H
#define AVR_DEBUG_H

// Stopping a program for a debugger. A machine with one asks before every instruction, and stops where it is when told.

#include "avr/avr.h"

struct AvrDebug {
	bool stopped;
	bool stepping;      // stop after one instruction
	bool pass;          // the instruction the program stopped at runs now
	uint16_t breaks[32];  // word addresses
	unsigned breakCount;
	// Data that stops the program once it has changed
	struct { uint16_t at, length; uint8_t was[8]; } watches[8];
	unsigned watchCount;
	int watched;        // the watch that stopped it, else -1
};

// Whether the machine stops here, before the instruction at the program counter
bool avrDebugStops(struct AvrDebug* d, const struct Avr* cpu, const uint8_t* data, const struct AvrCode* code, uint32_t mask);
void avrDebugGo(struct AvrDebug* d, const uint8_t* data, bool step);

#endif
