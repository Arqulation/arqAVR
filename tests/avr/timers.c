/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// Runs on the Arduboy's ATmega32U4: checks its timers against the data sheet (7766, sections 12 to 15).
// The results are as in spiram.c; avrrom prints them:
//
//     avr-gcc -mmcu=atmega32u4 -DF_CPU=16000000 -Os -o timers.elf tests/avr/timers.c
//     avr-objcopy -O binary timers.elf timers.bin
//     avrrom arduboy timers.bin
#include <avr/eeprom.h>
#include <avr/interrupt.h>
#include <avr/io.h>
#include <util/delay_basic.h>

static uint8_t at;
static volatile uint8_t fired;
static volatile uint16_t stamp[4];

// Kept until the end: an EEPROM write takes longer than what is timed here
static uint8_t results[62];

static void result(uint8_t good) {
	results[at++] = good ? 1 : 0;
}

static uint8_t near(uint16_t v, uint16_t want, uint16_t most) {
	return v >= want - most && v <= want + most;
}

// Timer 3 is the stopwatch: it counts cycles, and an interrupt's times are taken from it. The same
// handler's delay is in each, so differences are exact but for the instruction that was interrupted.
static void stopwatch(void) {
	TCCR3A = 0;
	TCCR3B = 1;
}

#define STAMP(vector) ISR(vector) { uint16_t const now = TCNT3; if (fired < 4) { stamp[fired++] = now; } }
STAMP(TIMER0_OVF_vect)
STAMP(TIMER0_COMPA_vect)
STAMP(TIMER1_OVF_vect)
STAMP(TIMER1_COMPA_vect)
STAMP(TIMER1_CAPT_vect)
STAMP(TIMER4_OVF_vect)
STAMP(TIMER4_COMPA_vect)

static uint16_t period(void) {
	fired = 0;
	sei();
	while (fired < 4) {
	}
	cli();
	return (uint16_t) (stamp[3] - stamp[1]) / 2;
}

static void stopAll(void) {
	TCCR0A = TCCR0B = TCCR1A = TCCR1B = 0;
	TCCR4A = TCCR4B = TCCR4C = TCCR4D = TCCR4E = 0;
	TIMSK0 = TIMSK1 = TIMSK4 = 0;
	TCNT0 = 0;
	TCNT1 = 0;
	TIFR0 = TIFR1 = TIFR4 = 0xFF;
}

static void counting(void) {
	uint8_t a, b;
	// Two reads six cycles apart, with no prescaler
	TCCR0B = 1;
	asm volatile("in %0, %2\n nop\n nop\n nop\n nop\n nop\n in %1, %2" : "=&r"(a), "=&r"(b) : "I"(_SFR_IO_ADDR(TCNT0)));
	result((uint8_t) (b - a) == 6);
	stopAll();
	// Section 13.4: a write has priority over the count of its own clock, so the next cycle reads what was written
	TCCR0B = 1;
	asm volatile("out %2, %3\n in %0, %2\n in %1, %2" : "=&r"(a), "=&r"(b) : "I"(_SFR_IO_ADDR(TCNT0)), "r"((uint8_t) 40));
	result(a == 40 && b == 41);
	stopAll();
	TCCR1B = 1;
	TCNT1H = 0;
	asm volatile("sts %2, %3\n lds %0, %2\n lds %1, %2" : "=&r"(a), "=&r"(b) : "n"(_SFR_MEM_ADDR(TCNT1L)), "r"((uint8_t) 40));
	result(a == 41 && b == 43);
	stopAll();
	// By 8 from a prescaler just reset: 400 cycles and the few around them are 50 or 51 counts
	TCCR0B = 2;
	GTCCR = 1 << PSRSYNC;
	TCNT0 = 0;
	_delay_loop_2(100);
	a = TCNT0;
	result(a == 50 || a == 51);
	stopAll();
	// 16 bits are read whole: the high byte is the one from when the low was read
	TCCR1B = 1;
	TCNT1 = 0x12FD;
	uint8_t const low = TCNT1L;
	_delay_loop_1(4);
	uint8_t const high = TCNT1H;
	uint16_t const v = (uint16_t) (high << 8 | low);
	result(v >= 0x12FD && v < 0x130A);
	stopAll();
}

static void flags(void) {
	// Figure 13-10: OCF rises as the count leaves the compare value, not as it gets there. The slowest
	// clock gives time to see it.
	OCR0A = 3;
	TCCR0B = 5;
	GTCCR = 1 << PSRSYNC;
	TCNT0 = 1;
	while (TCNT0 != 3) {
	}
	result(!(TIFR0 & 1 << OCF0A));
	while (TCNT0 != 4) {
	}
	result(TIFR0 >> OCF0A & 1);
	TIFR0 = 1 << OCF0A;
	result(!(TIFR0 & 1 << OCF0A));
	// Section 13.6.3: a write to the count stops the match on the next clock
	TCNT0 = 3;
	while (TCNT0 != 4) {
	}
	result(!(TIFR0 & 1 << OCF0A));
	// Figure 13-8: TOV rises as the count gets to 0
	TCNT0 = 254;
	while (TCNT0 != 255) {
	}
	result(!(TIFR0 & 1 << TOV0));
	while (TCNT0) {
	}
	result(TIFR0 & 1 << TOV0);
	stopAll();
}

static void byteModes(void) {
	// CTC: OCR0A + 1 clocks, and no overflow
	OCR0A = 99;
	TCCR0A = 1 << WGM01;
	TCCR0B = 2;
	TIMSK0 = 1 << OCIE0A;
	result(near(period(), 800, 3));
	result(!(TIFR0 & 1 << TOV0));
	stopAll();
	// A top below the count: on to 255 first
	TCCR0A = 1 << WGM01;
	OCR0A = 10;
	TCNT0 = 200;
	TCCR0B = 3;
	while (TCNT0 >= 200) {
	}
	result(TIFR0 & 1 << TOV0);
	stopAll();
	// Fast PWM is 256 clocks, phase correct 510
	TCCR0A = 3;
	TCCR0B = 2;
	TIMSK0 = 1 << TOIE0;
	result(near(period(), 2048, 3));
	stopAll();
	TCCR0A = 1;
	TCCR0B = 2;
	TIMSK0 = 1 << TOIE0;
	result(near(period(), 4080, 3));
	stopAll();
	// Phase correct to OCR0A: twice it
	OCR0A = 50;
	TCCR0A = 1;
	TCCR0B = 2 | 1 << WGM02;
	TIMSK0 = 1 << TOIE0;
	result(near(period(), 800, 3));
	stopAll();
}

static void wordModes(void) {
	// CTC to OCR1A and to ICR1, whose flag is then ICF
	OCR1A = 1999;
	TCCR1B = 1 | 1 << WGM12;
	TIMSK1 = 1 << OCIE1A;
	result(near(period(), 2000, 3));
	stopAll();
	ICR1 = 2999;
	TCCR1B = 1 | 1 << WGM12 | 1 << WGM13;
	TIMSK1 = 1 << ICIE1;
	result(near(period(), 3000, 3));
	stopAll();
	// Fast PWM of 9 bits, phase correct of 10, phase and frequency correct to ICR1
	TCCR1A = 1 << WGM11;
	TCCR1B = 1 | 1 << WGM12;
	TIMSK1 = 1 << TOIE1;
	result(near(period(), 512, 3));
	stopAll();
	TCCR1A = 3;
	TCCR1B = 1;
	TIMSK1 = 1 << TOIE1;
	result(near(period(), 2046, 3));
	stopAll();
	ICR1 = 1500;
	TCCR1B = 1 | 1 << WGM13;
	TIMSK1 = 1 << TOIE1;
	result(near(period(), 3000, 3));
	stopAll();
}

static void buffers(void) {
	// In fast PWM a new compare value waits for the end of the slope. By 1024: a slope is 262144 cycles.
	TCCR0A = 3;
	OCR0B = 200;
	TCCR0A = 0;
	OCR0B = 200;
	TCCR0A = 3;
	TCCR0B = 5;
	TCNT0 = 10;
	OCR0B = 20;
	while (TCNT0 != 30) {
	}
	result(!(TIFR0 & 1 << OCF0B));
	while (TCNT0 >= 30) {
	}
	TIFR0 = 1 << OCF0B;
	while (TCNT0 != 30) {
	}
	result(TIFR0 >> OCF0B & 1);
	stopAll();
	// Phase correct takes it at the top, so on the way down
	OCR0B = 200;
	TCCR0A = 1;
	TCCR0B = 4;
	TCNT0 = 10;
	OCR0B = 100;
	while (TCNT0 != 150) {
	}
	result(!(TIFR0 & 1 << OCF0B));
	while (TCNT0 != 255) {
	}
	TIFR0 = 1 << OCF0B;
	while (TCNT0 != 50) {
	}
	result(TIFR0 >> OCF0B & 1);
	stopAll();
	// Phase and frequency correct takes it at the bottom, so not on the way down
	ICR1 = 200;
	OCR1B = 180;
	TCCR1B = 3 | 1 << WGM13;
	TCNT1 = 10;
	OCR1B = 100;
	while (TCNT1 != 200) {
	}
	TIFR1 = 1 << OCF1B;
	while (TCNT1 != 150) {
	}
	uint8_t const old = TIFR1;
	TIFR1 = 1 << OCF1B;
	while (TCNT1 != 50) {
	}
	result(old >> OCF1B & 1 && !(TIFR1 & 1 << OCF1B));
	stopAll();
}

static void fast(void) {
	// Timer 4 from the CPU's clock: OCR4C + 1 clocks, at the ends of its 10 bits
	TC4H = 0;
	OCR4C = 249;
	TCCR4B = 4;  // by 8
	TIMSK4 = 1 << TOIE4;
	result(near(period(), 2000, 3));
	stopAll();
	TC4H = 3;
	OCR4C = 0xE7;  // 999
	TCCR4B = 1;
	TIMSK4 = 1 << TOIE4;
	result(near(period(), 1000, 3));
	stopAll();
	// Phase and frequency correct: twice OCR4C
	TC4H = 1;
	OCR4C = 0xF4;  // 500
	TCCR4A = 1 << PWM4A;
	TCCR4D = 1;
	TCCR4B = 2;
	TIMSK4 = 1 << TOIE4;
	result(near(period(), 2000, 3));
	stopAll();
	// From the PLL: 48 MHz, then 96 over 1.5, each by 8
	TC4H = 3;
	OCR4C = 0xBF;  // 959
	PLLFRQ = 1 << PDIV2 | 1 << PLLTM0;
	PLLCSR = 1 << PINDIV | 1 << PLLE;
	while (!(PLLCSR & 1 << PLOCK)) {
	}
	TCCR4B = 4;
	TIMSK4 = 1 << TOIE4;
	result(near(period(), 2560, 3));
	stopAll();
	PLLFRQ = 1 << PDIV3 | 1 << PDIV1 | 1 << PLLTM1;
	while (!(PLLCSR & 1 << PLOCK)) {
	}
	TCCR4B = 4;
	TIMSK4 = 1 << TOIE4;
	result(near(period(), 1920, 3));
	stopAll();
	// The enhanced mode's compare values have a bit more, and the period hasn't: a match at 2 * 700 + 1
	TC4H = 3;
	OCR4C = 0xE7;
	TCCR4E = 1 << ENHC4;
	TC4H = 5;
	OCR4A = 0x79;  // 1401
	TC4H = 0;
	TCNT4 = 0;
	TIFR4 = 0xFF;
	PLLFRQ = 1 << PDIV2;
	TCCR4B = 9;  // by 256
	uint16_t v;
	do {
		v = TCNT4;
		v |= (uint16_t) (TC4H << 8);
	} while (v < 698);
	uint8_t const before = TIFR4;
	do {
		v = TCNT4;
		v |= (uint16_t) (TC4H << 8);
	} while (v < 702);
	result(!(before & 1 << OCF4A) && TIFR4 >> OCF4A & 1);
	stopAll();
}

int main(void) {
	cli();
	stopwatch();
	stopAll();
	counting();
	flags();
	byteModes();
	wordModes();
	buffers();
	fast();
	eeprom_write_block(results, (void*) 0, at);
	eeprom_write_byte((uint8_t*) 63, 0xA5);
	while (1) {
	}
}
