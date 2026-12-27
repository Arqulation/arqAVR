/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// Runs on the Uzebox: checks the SPI RAM in each of its modes, reading SPDR as each byte ends and also a
// byte late, and leaves a result for each check in the EEPROM from address 0: 1 is right. Address 63 gets
// 0xA5 at the end, and avrrom prints them:
//
//     avr-gcc -mmcu=atmega644 -Os -o spiram.elf tests/avr/spiram.c
//     avr-objcopy -O binary spiram.elf spiram.bin
//     avrrom uzebox spiram.bin
#include <avr/eeprom.h>
#include <avr/io.h>

static uint8_t at;

static void result(uint8_t good) {
	eeprom_write_byte((uint8_t*) (uint16_t) at++, good ? 1 : 0);
}

static uint8_t swap(uint8_t v) {
	SPDR = v;
	while (!(SPSR & 1 << SPIF)) {
	}
	return SPDR;
}

static void start(uint8_t command, uint32_t address) {
	PORTA &= (uint8_t) ~(1 << PA4);
	swap(command);
	swap((uint8_t) (address >> 16));
	swap((uint8_t) (address >> 8));
	swap((uint8_t) address);
}

static void stop(void) {
	PORTA |= 1 << PA4;
}

static void mode(uint8_t v) {
	PORTA &= (uint8_t) ~(1 << PA4);
	swap(1);
	swap(v);
	stop();
}

static uint8_t modeNow(void) {
	PORTA &= (uint8_t) ~(1 << PA4);
	swap(5);
	uint8_t const v = swap(0);
	stop();
	return v;
}

static uint8_t peek(uint32_t address) {
	start(3, address);
	uint8_t const v = swap(0);
	stop();
	return v;
}

int main(void) {
	PORTA |= 1 << PA4;
	DDRA |= 1 << PA4;
	DDRB |= 1 << PB7 | 1 << PB5 | 1 << PB4;
	SPCR = 1 << SPE | 1 << MSTR;
	SPSR = 1 << SPI2X;

	result(modeNow() == 0x40);  // sequential, as it powers up

	// Sequential, over the end of the chip
	start(2, 0x1FFFE);
	for (uint8_t i = 0; i < 4; i++) {
		swap((uint8_t) (0x51 + i));
	}
	stop();
	result(peek(0x1FFFE) == 0x51 && peek(0x1FFFF) == 0x52);
	result(peek(0) == 0x53 && peek(1) == 0x54);
	start(3, 0x1FFFF);
	uint8_t const a = swap(0), b = swap(0);
	stop();
	result(a == 0x52 && b == 0x53);

	// A page is 32 bytes and starts over
	mode(0x80);
	result(modeNow() == 0x80);
	start(2, 0x1003F);
	swap(0x61);
	swap(0x62);
	stop();
	result(peek(0x1003F) == 0x61 && peek(0x10020) == 0x62);

	// A byte at a time
	mode(0);
	start(2, 0x200);
	swap(0x71);
	stop();
	result(peek(0x200) == 0x71);

	// The byte that came stays in SPDR while the next one is on its way
	mode(0x40);
	start(2, 0x300);
	swap(0x81);
	swap(0x82);
	swap(0x83);
	stop();
	start(3, 0x300);
	swap(0);
	SPCR |= 1 << SPR1;  // slower, so there is time to look
	SPDR = 0;
	uint8_t const before = SPDR;
	while (!(SPSR & 1 << SPIF)) {
	}
	uint8_t const after = SPDR;
	SPCR &= (uint8_t) ~(1 << SPR1);
	stop();
	result(before == 0x81 && after == 0x82);

	// Not selected, nothing answers
	result(swap(0) == 0xFF);

	eeprom_write_byte((uint8_t*) 63, 0xA5);
	for (;;) {
	}
}
