/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// The Arduboy's light, a quarter of a second for each step, with the step's number in GPIOR0. avrrom has what
// each must look like (tests/avr/avrrom.c).

#define F_CPU 16000000UL
#include <avr/io.h>
#include <util/delay.h>

#define STEP(n) do { GPIOR0 = n; _delay_ms(250); } while (0)

int main(void) {
	STEP(1);  // the pins are inputs: dark
	PORTB |= 0xE0;
	DDRB |= 0xE0;
	STEP(2);  // all high: dark
	PORTB &= (unsigned char) ~0x40;
	STEP(3);  // red
	PINB = 0xC0;
	STEP(4);  // PIN turns red off and green on
	PORTB = (PORTB & 0x1F) | 0xC0;
	STEP(5);  // blue
	PORTB |= 0xE0;
	// Fast PWM on green's pin, phase correct and inverted on red's and blue's, as games do
	TCCR0A = 0x83;
	TCCR0B = 3;
	TCCR1A = 0xF1;
	TCCR1B = 3;
	OCR0A = 255;
	OCR1A = 0;
	OCR1B = 0;
	STEP(6);  // dark
	OCR1B = 255;
	OCR0A = 255 - 128;
	OCR1A = 64;
	STEP(7);  // red full, green half, blue a quarter
	TCCR0A = 3;
	TCCR1A = 1;
	PORTB &= 0x1F;
	STEP(8);  // the port's again: white
	GPIOR0 = 9;
	for (;;) {  // blue on a quarter of the time by the program
		PORTB = 0xC0;
		_delay_us(100);
		PORTB = 0xE0;
		_delay_us(300);
	}
}
