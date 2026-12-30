/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// Runs on the Uzebox with a mouse in port 1 and a pad in port 2: reads both as the mouse's documents say, checks
// the mark, the sensitivity's steps and that a second reading has no movement, and adds up the movement of each
// reading. avrrom mouse moves the mouse and looks at the sums:
//
//     avr-gcc -mmcu=atmega644 -Os -o mouse.elf tests/avr/mouse.c
//     avr-objcopy -O binary mouse.elf mouse.bin
//     avrrom mouse mouse.bin
#define F_CPU 28636360UL
#include <avr/eeprom.h>
#include <avr/io.h>
#include <util/delay.h>

static uint8_t at;
static uint32_t mouse, pad;

static void result(uint8_t good) {
	eeprom_write_byte((uint8_t*) (uint16_t) at++, good ? 1 : 0);
}

static void clockOnce(void) {
	PORTA &= ~8;
	_delay_us(1);
	PORTA |= 8;
	_delay_us(5);
}

// The first bit sent is bit 0
static void readBoth(void) {
	PORTA |= 4;
	_delay_us(1);
	PORTA &= ~4;
	mouse = pad = 0;
	for (uint8_t i = 0; i < 32; i++) {
		_delay_us(5);
		uint8_t const in = PINA;
		mouse |= (uint32_t) !(in & 1) << i;
		pad |= (uint32_t) !(in & 2) << i;
		clockOnce();
	}
}

static int way(uint8_t bits) {
	uint8_t far = 0;
	for (uint8_t i = 1; i < 8; i++) {
		far = far << 1 | (bits >> i & 1);
	}
	return bits & 1 ? -far : far;
}

static void nextSpeed(void) {
	PORTA |= 4;
	clockOnce();
	PORTA &= ~4;
	_delay_us(3);
}

int main(void) {
	DDRA = 0x0C;
	PORTA = 0x0B;
	_delay_ms(50);
	readBoth();
	result((mouse & 0xF0FF) == 0x8000);
	result(!(PINA & 1));  // past its bits the line stays low
	result(pad >> 16 == 0xFFFF && !(PINA & 2));
	static const uint8_t order[] = { 0, 2, 1, 0 };  // slow, normal, fast, slow: the high bit is sent first
	for (uint8_t i = 0; i < 4; i++) {
		readBoth();
		result((mouse >> 10 & 3) == order[i]);
		nextSpeed();
	}
	nextSpeed();
	nextSpeed();
	readBoth();
	readBoth();
	result(!(mouse & 0xFEFE0000));
	// From here GPIOR0 tells avrrom to start, and each reading's sums and buttons are left in the RAM
	GPIOR0 = 1;
	int16_t x = 0, y = 0;
	for (;;) {
		_delay_ms(7);
		readBoth();
		x += way(mouse >> 24);
		y += way(mouse >> 16);
		*(volatile int16_t*) 0x800 = x;
		*(volatile int16_t*) 0x802 = y;
		*(volatile uint8_t*) 0x804 = mouse >> 8 & 3;
		*(volatile uint16_t*) 0x806 = (uint16_t) pad;
		if (GPIOR0 == 1 && at < 63) {
			eeprom_write_byte((uint8_t*) 63, 0xA5);
			at = 63;
		}
	}
}
