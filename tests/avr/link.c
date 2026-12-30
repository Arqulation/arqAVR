/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// Runs on two linked Arduboys: the one with A held is the bus's master and writes to the other, reads from it after a
// repeated start, calls an address nobody has, and calls all; the other answers from its interrupt. Each keeps the
// status codes it saw from 200h on, their count at 1FEh, and the bytes it was sent from 300h. avrrom link checks them
// against the data sheet's tables:
//
//     avr-gcc -mmcu=atmega32u4 -Os -o link.elf tests/avr/link.c
//     avr-objcopy -O binary link.elf link.bin
#define F_CPU 16000000UL
#include <avr/interrupt.h>
#include <avr/io.h>
#include <util/delay.h>

#define COUNT (*(volatile uint8_t*) 0x1FE)
#define GOT (*(volatile uint8_t*) 0x1FF)
#define STATUS ((volatile uint8_t*) 0x200)
#define BYTES ((volatile uint8_t*) 0x300)

static uint8_t wait(uint8_t control) {
	TWCR = control | _BV(TWINT) | _BV(TWEN);
	while (!(TWCR & _BV(TWINT))) {
	}
	return STATUS[COUNT++] = TWSR & 0xF8;
}

static void send(uint8_t v) {
	TWDR = v;
	wait(0);
}

static void stop(void) {
	TWCR = _BV(TWINT) | _BV(TWEN) | _BV(TWSTO);
	while (TWCR & _BV(TWSTO)) {
	}
}

ISR(TWI_vect) {
	static uint8_t out = 0x40;
	uint8_t const code = STATUS[COUNT++] = TWSR & 0xF8;
	if (code == 0x80 || code == 0x90) {
		BYTES[GOT++] = TWDR;
	} else if (code == 0xA8 || code == 0xB8) {
		TWDR = out++;
	}
	_delay_us(50);  // the master has to wait for this
	TWCR = _BV(TWINT) | _BV(TWEN) | _BV(TWEA) | _BV(TWIE);
}

int main(void) {
	COUNT = GOT = 0;
	PORTE |= _BV(6);
	TWBR = 12;
	_delay_ms(5);
	if (PINE & _BV(6)) {
		TWAR = 0x2A << 1 | 1;
		TWCR = _BV(TWEN) | _BV(TWEA) | _BV(TWIE);
		sei();
		for (;;) {
		}
	}
	_delay_ms(1);
	wait(_BV(TWSTA));
	send(0x2A << 1);
	send(0x11);
	send(0x22);
	wait(_BV(TWSTA));
	send(0x2A << 1 | 1);
	wait(_BV(TWEA));
	BYTES[GOT++] = TWDR;
	wait(_BV(TWEA));
	BYTES[GOT++] = TWDR;
	wait(0);
	BYTES[GOT++] = TWDR;
	stop();
	wait(_BV(TWSTA));
	send(0x33 << 1);
	stop();
	wait(_BV(TWSTA));
	send(0);
	send(0x77);
	stop();
	for (;;) {
	}
}
