/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef GDB_H
#define GDB_H

// A server for GDB on this computer (its remote serial protocol, from the GDB manual's appendix), as avr-gdb and
// gdb-multiarch speak it: "target remote :2159".

#include "avr/debug.h"

#include <stddef.h>

struct GdbTarget {
	struct AvrDebug* debug;
	struct Avr* cpu;
	uint8_t* data;          // registers, I/O and RAM
	size_t dataSize;
	const uint8_t* flash;
	size_t flashSize;
	uint8_t* eeprom;
	size_t eepromSize;
};

// Listens on that port of the loopback address, so nothing outside this computer reaches it. False when it can't.
bool gdbOpen(int port);
void gdbClose(void);
bool gdbIsOpen(void);
// A clock that only goes forward
unsigned gdbMilliseconds(void);
// Whether a debugger is connected; one that connects stops the program
bool gdbAttached(void);
// Does what a debugger asked. While the program is stopped it waits up to that many milliseconds for more.
void gdbServe(const struct GdbTarget* t, unsigned wait);
// The program stopped by itself: the debugger is told, once
void gdbTell(const struct GdbTarget* t);

#endif
