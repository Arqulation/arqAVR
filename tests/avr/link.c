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
#include <stdbool.h>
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

// With B held on both, they start at once, as masters of the same bus. What each sends first, and then:
static const struct Contest {
	uint8_t address[2], data[2];
	bool sends, late;  // late: the second starts in the middle of the first's
} contests[] = {
	{ { 0x60, 0x62 }, { 0, 0 }, false, false },        // the higher address loses, and waits for the bus
	{ { 0x24, 0x62 }, { 0x77, 0 }, true, false },      // the loser is the one that is called
	{ { 0x60, 0x60 }, { 0x10, 0x11 }, true, false },   // the same address: the data settles it
	{ { 0x00, 0x62 }, { 0x55, 0 }, true, false },      // the loser is called with all
	{ { 0x62, 0x23 }, { 0x5A, 0 }, false, false },     // and by a read
	{ { 0x62, 0x60 }, { 0, 0 }, false, true },         // no contest: the lower address came too late
};

static void contend(uint8_t me) {
	TWAR = (me ? 0x12 : 0x11) << 1 | 1;
	TWBR = 72;  // slow, so that a few cycles between the two are still at once
	TCCR1B = _BV(CS11);
	for (uint8_t i = 0; i < sizeof(contests) / sizeof(*contests); i++) {
		struct Contest const c = contests[i];
		uint16_t const at = (i + 1) * 2000 + (c.late && me ? 20 : 0);
		while (TCNT1 < at) {
		}
		wait(_BV(TWSTA));
		TWDR = c.address[me];
		uint8_t code = wait(_BV(TWEA));
		if ((code == 0x18 || code == 0x20) && c.sends) {
			TWDR = c.data[me];
			code = wait(_BV(TWEA));
		}
		if (code == 0x38) {
			wait(_BV(TWSTA));
			send(c.address[me]);
			stop();
		} else if (code == 0x68 || code == 0x78) {
			while ((code = wait(_BV(TWEA))) != 0xA0) {
				BYTES[GOT++] = TWDR;
			}
			TWCR = _BV(TWINT) | _BV(TWEN);
		} else if (code == 0xB0) {
			TWDR = c.data[me];
			wait(0);
			TWCR = _BV(TWINT) | _BV(TWEN);
		} else {
			if (code == 0x40) {
				wait(0);
				BYTES[GOT++] = TWDR;
			}
			stop();
		}
		STATUS[COUNT++] = 0xEE;
	}
	for (;;) {
	}
}

int main(void) {
	COUNT = GOT = 0;
	PORTE |= _BV(6);
	PORTB |= _BV(4);
	TWBR = 12;
	_delay_ms(5);
	if (!(PINB & _BV(4))) {
		contend(PINE >> 6 & 1);
	}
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
