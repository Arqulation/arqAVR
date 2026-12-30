/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// Runs on the Uzebox with the keyboard adapter in port 2: takes scan codes as the adapter's notes say, one to a
// transfer and then several, and puts them in a row in RAM from 800h, their count at 7FEh. avrrom keyboard presses
// keys and looks at them:
//
//     avr-gcc -mmcu=atmega644 -Os -o keyboard.elf tests/avr/keyboard.c
//     avr-objcopy -O binary keyboard.elf keyboard.bin
#define F_CPU 28636360UL
#include <avr/io.h>
#include <util/delay.h>

#define COUNT (*(volatile uint8_t*) 0x7FE)
#define SEEN ((volatile uint8_t*) 0x800)

static void begin(void) {
	PORTA &= ~8;
	PORTA |= 4;
	_delay_us(1);
	PORTA &= ~4;
	PORTA |= 8;
	_delay_us(1);
}

static uint8_t exchange(uint8_t command) {
	uint8_t in = 0;
	for (uint8_t i = 0; i < 8; i++) {
		PORTA = command & 0x80 ? PORTA | 4 : PORTA & ~4;
		PORTA &= ~8;
		command <<= 1;
		_delay_us(.2);
		in = in << 1 | (PINA >> 1 & 1);
		PORTA |= 8;
	}
	PORTA &= ~4;
	_delay_us(2);
	return in;
}

static void keep(uint8_t code) {
	if (code) {
		SEEN[COUNT++] = code;
	}
}

int main(void) {
	DDRA = 12;
	PORTA = 8;
	COUNT = 0;
	for (uint8_t round = 0;; round++) {
		_delay_ms(4);
		begin();
		if (round & 1) {
			keep(exchange(0));
			keep(exchange(0));
		}
		keep(exchange(1));
	}
}
