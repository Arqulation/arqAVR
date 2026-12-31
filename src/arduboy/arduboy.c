/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "arduboy/arduboy.h"
#include "avr/loaded.h"

#include <string.h>

#define NEVER UINT64_MAX

// The ATmega32U4's registers, by data address (data sheet, section 31)
enum {
	PINB = 0x23, DDRB = 0x24, PORTB = 0x25, PINC = 0x26, DDRC = 0x27, PORTC = 0x28, PIND = 0x29, DDRD = 0x2A, PORTD = 0x2B, PINE = 0x2C, DDRE = 0x2D, PORTE = 0x2E, PINF = 0x2F, DDRF = 0x30, PORTF = 0x31,
	TIFR0 = 0x35, TIFR1 = 0x36, TIFR3 = 0x38, TIFR4 = 0x39, PCIFR = 0x3B, EIFR = 0x3C, EIMSK = 0x3D, EECR = 0x3F, EEDR = 0x40, EEARL = 0x41,
	EEARH = 0x42, GTCCR = 0x43, TCCR0A = 0x44, TCCR0B = 0x45, TCNT0 = 0x46, OCR0A = 0x47, OCR0B = 0x48, PLLCSR = 0x49, SPCR = 0x4C, SPSR = 0x4D,
	SPDR = 0x4E, PLLFRQ = 0x52, SMCR = 0x53, MCUSR = 0x54, WDTCSR = 0x60, PCICR = 0x68, EICRB = 0x6A, PCMSK0 = 0x6B, TIMSK0 = 0x6E, TIMSK1 = 0x6F,
	TIMSK3 = 0x71, TIMSK4 = 0x72, ADCL = 0x78, ADCH = 0x79, ADCSRA = 0x7A, ADMUX = 0x7C, TCCR1A = 0x80, TCCR3A = 0x90, TWBR = 0xB8, TWSR = 0xB9, TWCR = 0xBC,
	TCNT4 = 0xBE, TC4H = 0xBF, TCCR4A = 0xC0, TCCR4B = 0xC1, TCCR4D = 0xC3, TCCR4E = 0xC4, UCSR1A = 0xC8, OCR4A = 0xCF, OCR4C = 0xD1, OCR4D = 0xD2,
};

enum {
	VECTOR_INT6 = 7, VECTOR_PCINT0 = 9, VECTOR_WDT = 12, VECTOR_T1_CAPTURE = 16, VECTOR_T0_A = 21, VECTOR_T0_B = 22, VECTOR_T0_OVERFLOW = 23,
	VECTOR_SPI = 24, VECTOR_UDRE = 26, VECTOR_ADC = 29, VECTOR_EEPROM = 30, VECTOR_T3_CAPTURE = 31, VECTOR_TWI = 36, VECTOR_T4_A = 38,
	VECTOR_T4_B = 39, VECTOR_T4_D = 40, VECTOR_T4_OVERFLOW = 41,
};

// ---- The speaker: how long each pin is high in each sample

static void pinTime(struct Arduboy* a, unsigned pin, uint64_t to) {
	uint64_t const start = a->s.frameStart;
	uint64_t from = a->s.pinSince[pin];
	// An instruction may run past the frame's end by a few cycles, which are the next frame's
	uint64_t const end = to > start + ARDUBOY_FRAME ? start + ARDUBOY_FRAME : to;
	if (end <= from) {
		return;
	}
	a->s.pinSince[pin] = end;
	if (!a->s.pinHigh[pin]) {
		return;
	}
	unsigned i = (unsigned) ((from - start) * ARDUBOY_SAMPLES / ARDUBOY_FRAME);
	while (from < end && i < ARDUBOY_SAMPLES) {
		uint64_t const edge = start + ((uint64_t) (i + 1) * ARDUBOY_FRAME + ARDUBOY_SAMPLES - 1) / ARDUBOY_SAMPLES;
		uint64_t const stop = edge < end ? edge : end;
		if (stop > from) {
			a->high[pin][i] += (uint32_t) (stop - from);
			from = stop;
		}
		i++;
	}
}

static void setPin(struct Arduboy* a, unsigned pin, bool high, uint64_t cycle) {
	if (a->s.pinHigh[pin] != high) {
		pinTime(a, pin, cycle);
		a->s.pinHigh[pin] = high;
	}
}

// What drives the speaker's pins now: a timer's output when it is connected, else the port. PC6 is timer
// 3's A and timer 4's A inverted, PC7 timer 4's A.
static void pinsNow(struct Arduboy* a, uint64_t cycle) {
	const uint8_t* const d = a->s.data;
	if (a->s.kit) {
		// One pin, PF5; the other lead is ground
		setPin(a, 0, d[PORTF] & d[DDRF] & 0x20, cycle);
		setPin(a, 1, false, cycle);
		return;
	}
	bool const oc3 = d[TCCR3A] >> 6, oc4 = d[TCCR4A] >> 6, both = d[TCCR4A] >> 6 == 1 && d[TCCR4A] & 2;
	bool const pc6 = oc3 ? a->s.timers[ARDUBOY_T3].level : both ? !a->s.timers[ARDUBOY_T4].level : d[PORTC] >> 6 & 1;
	bool const pc7 = oc4 ? a->s.timers[ARDUBOY_T4].level : d[PORTC] >> 7;
	setPin(a, 0, pc6 && d[DDRC] & 0x40, cycle);
	setPin(a, 1, pc7 && d[DDRC] & 0x80, cycle);
}

static void edge(void* user, uint64_t cycle, bool level) {
	(void) level;
	pinsNow(user, cycle);
}

static void catchUp(struct Arduboy* a, unsigned timer) {
	timerCatchUp(&a->s.timers[timer], a->s.cpu.cycles, timer >= ARDUBOY_T3 ? edge : NULL, a);
}

static void catchUpSound(struct Arduboy* a) {
	catchUp(a, ARDUBOY_T3);
	catchUp(a, ARDUBOY_T4);
}

// ---- Interrupts, and the next cycle at which something happens by itself

static uint64_t timerIrqs(const struct Timer* t, unsigned capture) {
	// The 16-bit timers' vectors are in this order: capture, A, B, C, overflow
	unsigned const on = t->flags & t->mask;
	return (uint64_t) ((on >> 5 & 1) | (on & TIMER_A) | (on & TIMER_B) | (on & TIMER_C) | (on & 1) << 4) << capture;
}

static void schedule(struct Arduboy* a) {
	struct ArduboyState* const s = &a->s;
	const uint8_t* const d = s->data;
	uint64_t const now = s->cpu.cycles;
	uint64_t next = s->frameStart + ARDUBOY_FRAME, irq = 0;
	next = a->stopAt < next ? a->stopAt : next;
#define LINE(on, vector) irq |= (uint64_t) ((on) != 0) << (vector)
#define SOON(cycle) do { uint64_t const c = (cycle); next = c < next ? c : next; } while (0)
	unsigned const zero = s->timers[ARDUBOY_T0].flags & s->timers[ARDUBOY_T0].mask;
	unsigned const four = s->timers[ARDUBOY_T4].flags & s->timers[ARDUBOY_T4].mask;
	LINE(zero & TIMER_A, VECTOR_T0_A);
	LINE(zero & TIMER_B, VECTOR_T0_B);
	LINE(zero & TIMER_OVERFLOW, VECTOR_T0_OVERFLOW);
	irq |= timerIrqs(&s->timers[ARDUBOY_T1], VECTOR_T1_CAPTURE) | timerIrqs(&s->timers[ARDUBOY_T3], VECTOR_T3_CAPTURE);
	LINE(four & TIMER_A, VECTOR_T4_A);
	LINE(four & TIMER_B, VECTOR_T4_B);
	LINE(four & TIMER_C, VECTOR_T4_D);
	LINE(four & TIMER_OVERFLOW, VECTOR_T4_OVERFLOW);
	for (unsigned i = 0; i < ARDUBOY_TIMERS; i++) {
		SOON(timerNext(&s->timers[i]));
	}
	if (d[SPCR] & 0x80) {
		if (s->spiDone <= now) {
			LINE(d[SPSR] & 0x80, VECTOR_SPI);
		} else {
			SOON(s->spiDone);
		}
	}
	if (d[EECR] & 8) {
		LINE(s->rom.done <= now, VECTOR_EEPROM);
		if (s->rom.done > now) {
			SOON(s->rom.done);
		}
	}
	if (a->other) {
		SOON(a->twi.done);
	}
	SOON(s->adcDone);
	LINE((d[ADCSRA] & 0x18) == 0x18, VECTOR_ADC);
	SOON(s->watchdogAt);
	LINE((d[WDTCSR] & 0xC0) == 0xC0, VECTOR_WDT);
	LINE(d[EIFR] & d[EIMSK] & 0x40, VECTOR_INT6);
	LINE(d[PCIFR] & d[PCICR] & 1, VECTOR_PCINT0);
	LINE((d[0xC9] & 0x28) == 0x28, VECTOR_UDRE);
	LINE((d[TWCR] & 0x81) == 0x81, VECTOR_TWI);
#undef LINE
#undef SOON
	s->cpu.irq = irq;
	s->cpu.until = next;
}

static void taken(struct Arduboy* a, unsigned vector) {
	uint8_t* const d = a->s.data;
	static const uint8_t order[] = { TIMER_CAPTURE, TIMER_A, TIMER_B, TIMER_C, TIMER_OVERFLOW };
	if (vector >= VECTOR_T1_CAPTURE && vector < VECTOR_T0_A) {
		a->s.timers[ARDUBOY_T1].flags &= (uint8_t) ~order[vector - VECTOR_T1_CAPTURE];
	} else if (vector >= VECTOR_T3_CAPTURE && vector < VECTOR_TWI) {
		a->s.timers[ARDUBOY_T3].flags &= (uint8_t) ~order[vector - VECTOR_T3_CAPTURE];
	} else {
		switch (vector) {
		case VECTOR_T0_A: a->s.timers[ARDUBOY_T0].flags &= (uint8_t) ~TIMER_A; break;
		case VECTOR_T0_B: a->s.timers[ARDUBOY_T0].flags &= (uint8_t) ~TIMER_B; break;
		case VECTOR_T0_OVERFLOW: a->s.timers[ARDUBOY_T0].flags &= (uint8_t) ~TIMER_OVERFLOW; break;
		case VECTOR_T4_A: a->s.timers[ARDUBOY_T4].flags &= (uint8_t) ~TIMER_A; break;
		case VECTOR_T4_B: a->s.timers[ARDUBOY_T4].flags &= (uint8_t) ~TIMER_B; break;
		case VECTOR_T4_D: a->s.timers[ARDUBOY_T4].flags &= (uint8_t) ~TIMER_C; break;
		case VECTOR_T4_OVERFLOW: a->s.timers[ARDUBOY_T4].flags &= (uint8_t) ~TIMER_OVERFLOW; break;
		case VECTOR_SPI: d[SPSR] &= 0x7F; break;
		case VECTOR_ADC: d[ADCSRA] &= 0xEF; break;
		case VECTOR_INT6: d[EIFR] &= 0xBF; break;
		case VECTOR_PCINT0: d[PCIFR] &= 0xFE; break;
		// With a reset to follow, the interrupt's enable goes too, so the next time-out resets
		case VECTOR_WDT: d[WDTCSR] &= d[WDTCSR] & 8 ? 0x3F : 0x7F; break;
		default: break;
		}
	}
	schedule(a);
}

// ---- Timers' registers

static void wordWrite(struct Arduboy* a, unsigned timer, unsigned reg, uint8_t v) {
	uint8_t* const r = a->s.data + (timer == ARDUBOY_T1 ? TCCR1A : TCCR3A);
	if (reg < 2) {
		r[reg] = v;
		timerWordMode(&a->s.timers[timer], r[0], r[1]);
	} else if (reg >= 4) {
		timerWordWrite(&a->s.timers[timer], &a->s.temp[timer], reg, v, a->s.cpu.cycles, timer >= ARDUBOY_T3 ? edge : NULL, a);
	}
}

static uint8_t wordRead(struct Arduboy* a, unsigned timer, unsigned reg) {
	return reg < 4 ? a->s.data[(timer == ARDUBOY_T1 ? TCCR1A : TCCR3A) + reg] :
		timerWordRead(&a->s.timers[timer], &a->s.temp[timer], reg);
}

static void timerFourMode(struct Arduboy* a) {
	struct Timer* const t = &a->s.timers[ARDUBOY_T4];
	const uint8_t* const d = a->s.data;
	bool const pwm = d[TCCR4A] & 3 || d[0xC2] & 1;
	t->slope = !pwm ? TIMER_WRAP : d[TCCR4D] & 1 ? TIMER_PHASE_FREQUENCY : TIMER_FAST;
	unsigned const clock = d[TCCR4B] & 15;
	// From the CPU's clock, or the PLL's 48 or 96 MHz over 1, 1.5 or 2 (PLLTM), in sixths of the CPU's
	static const uint8_t over[4] = { 0, 6, 4, 3 };
	unsigned const pll = (d[PLLFRQ] & 15) == 10 ? 6 : 3, postscale = d[PLLFRQ] >> 4 & 3;
	t->numerator = postscale && d[PLLCSR] & 2 ? pll * over[postscale] : 6;
	t->divider = clock ? 6u << (clock - 1) : 0;
	t->topOverflows = true;
	unsigned const com = d[TCCR4A] >> 6;
	// In PWM, 1 is 2 with the inverted output on the other pin as well
	t->pin = (uint8_t) (pwm && com == 1 ? PIN_CLEAR : com);
	timerModeSet(t);
}

// Timer 4's flags and enables are in other places than the rest's
static uint8_t fourOut(uint8_t v) {
	return (uint8_t) ((v & TIMER_OVERFLOW) << 2 | (v & TIMER_A) << 5 | (v & TIMER_B) << 3 | (v & TIMER_C) << 4);
}

static uint8_t fourIn(uint8_t v) {
	return (uint8_t) ((v >> 2 & 1) | (v >> 5 & TIMER_A) | (v >> 3 & TIMER_B) | (v >> 4 & TIMER_C));
}

static void fourCompare(struct Arduboy* a, unsigned channel, uint8_t v) {
	uint16_t const word = (uint16_t) ((a->s.data[TC4H] & 7) << 8 | v);
	// In the enhanced mode the lowest bit is half a clock, which isn't kept
	timerCompare(&a->s.timers[ARDUBOY_T4], channel, a->s.data[TCCR4E] & 0x40 ? word >> 1 : word & 0x3FF);
}

// ---- The other parts

static void watchdogRestart(struct Arduboy* a) {
	uint8_t const v = a->s.data[WDTCSR];
	unsigned const scale = (v & 7) | (v >> 2 & 8);
	// Its own oscillator is 128 kHz: 125 cycles
	a->s.watchdogAt = v & 0x48 ? a->s.cpu.cycles + ((uint64_t) 2048 * 125 << (scale > 9 ? 9 : scale)) : NEVER;
}

static void spiSend(struct Arduboy* a, uint8_t v) {
	uint8_t* const d = a->s.data;
	uint64_t const now = a->s.cpu.cycles;
	if (!(d[SPCR] & 0x40)) {
		return;
	}
	if (now < a->s.spiDone) {
		d[SPSR] |= 0x40;  // a write while one is being sent is lost
		return;
	}
	d[SPDR] = a->s.spiIn;
	if (a->s.spiFlagRead) {
		d[SPSR] &= 0x3F;
	}
	a->s.spiFlagRead = false;
	d[SPSR] |= 0x80;  // seen once the byte has gone
	unsigned const divider = (4u << 2 * (d[SPCR] & 3) >> ((d[SPCR] & 3) == 3)) >> (d[SPSR] & 1);
	a->s.spiDone = now + 1 + 8 * divider;
	// The display takes it while its chip select is low: PD4 says data from commands. Select is PD6 and
	// reset PD7, and the other way round on the development kit, whose buttons and speaker are elsewhere
	// too. A byte sent with one of them low and the other high tells which of the two a game is for: on
	// the other, its display would be held in reset.
	unsigned const lines = d[PORTD] & 0xC0;
	if (lines == 0x40 || lines == 0x80) {
		if (a->s.kit != (lines == 0x40)) {
			catchUpSound(a);
			a->s.kit = lines == 0x40;
			pinsNow(a, now);
		}
		ssdRun(&a->s.display, a->screen, now, ARDUBOY_CLOCK);
		if (d[PORTD] & 0x10) {
			ssdData(&a->s.display, a->screen, v);
		} else {
			ssdCommand(&a->s.display, a->screen, v);
		}
	}
	// Only the FX's flash answers. Its select is PD1; the display's may be low as well, and a game sends it
	// pictures that way as they come from the flash
	a->s.spiIn = a->fxImage.fitted && a->s.fx.selected ? w25qByte(&a->s.fx, &a->fxImage, &a->s.fxChanged, v, now) : 0xFF;
}

static uint8_t inputs(const struct Arduboy* a, uint16_t pin) {
	// A button pulls its pin low
	uint8_t const b = a->s.buttons;
	if (a->s.kit) {
		switch (pin) {
		case PINB:
			return (uint8_t) ~((b & ARDUBOY_UP ? 0x10 : 0) | (b & ARDUBOY_LEFT ? 0x20 : 0) | (b & ARDUBOY_DOWN ? 0x40 : 0));
		case PINC:
			return (uint8_t) ~(b & ARDUBOY_RIGHT ? 0x40 : 0);
		case PINF:
			return (uint8_t) ~((b & ARDUBOY_A ? 0x80 : 0) | (b & ARDUBOY_B ? 0x40 : 0));
		default:
			return 0xFF;
		}
	}
	switch (pin) {
	case PINB:
		return (uint8_t) ~(b & ARDUBOY_B ? 0x10 : 0);
	case PINE:
		return (uint8_t) ~(b & ARDUBOY_A ? 0x40 : 0);
	case PINF:
		return (uint8_t) ~((b & ARDUBOY_UP ? 0x80 : 0) | (b & ARDUBOY_RIGHT ? 0x40 : 0) | (b & ARDUBOY_LEFT ? 0x20 : 0) | (b & ARDUBOY_DOWN ? 0x10 : 0));
	default:
		return 0xFF;
	}
}

// The I2C bus's lines, PD0 and PD1, that are low: either side's port may pull them, and a byte under way has both moving
static uint8_t busLow(const struct Arduboy* a) {
	const uint8_t* const d = a->s.data;
	const uint8_t* const o = a->other->s.data;
	return (uint8_t) (((d[DDRD] & ~d[PORTD]) | (o[DDRD] & ~o[PORTD]) | (a->twi.holds || a->other->twi.holds ? 3 : 0)) & 3);
}

static uint8_t pinRead(const struct Arduboy* a, uint16_t pin) {
	uint8_t const out = a->s.data[pin + 1];
	uint8_t const level = (uint8_t) ((a->s.data[pin + 2] & out) | (inputs(a, pin) & ~out));
	return a->other && pin == PIND ? (uint8_t) (level & ~busLow(a)) : level;
}

static struct TwiSide twiSide(struct Arduboy* a) {
	return (struct TwiSide) { &a->twi, a->s.data + TWBR };
}

// One that starts on the bus lets the other come up to the same time, since that may have started before it
static void yield(struct Arduboy* a) {
	if (a->twi.doing == TWI_START && a->twi.done != NEVER && !a->twi.role) {
		a->stopAt = a->s.cpu.cycles;
	}
}

// ---- The light: red on PB6 (OC1B), green on PB7 (OC0A), blue on PB5 (OC1A), each lit while its pin is low

// How much of the time a compare output is high, of 255; -1 when the port has the pin. From the data sheet's
// tables of COMnx: of a PWM cycle's top + 1 counts, a fast one is high for the compare value and one more.
static int highOf(const struct Timer* t, unsigned channel, unsigned com) {
	if (t->slope == TIMER_WRAP) {
		static const int16_t levels[4] = { -1, 128, 0, 255 };
		return levels[com];
	}
	if (com < 2 || !t->top) {
		return -1;
	}
	uint32_t const value = t->buffer[channel] < t->top ? t->buffer[channel] : t->top;
	uint32_t const high = t->slope == TIMER_FAST ? (value + 1) * 255 / (t->top + 1u) : value * 255 / t->top;
	return (int) (com == 2 ? high : 255 - high);
}

static void lightRun(struct Arduboy* a, uint64_t now) {
	for (unsigned i = 0; i < 3; i++) {
		a->lightSum[i] += (now - a->lightSince) * a->lightNow[i];
	}
	a->lightSince = now;
}

static void lightChanged(struct Arduboy* a) {
	const uint8_t* const d = a->s.data;
	const struct Timer* const t = a->s.timers;
	lightRun(a, a->s.cpu.cycles);
	if (a->s.kit) {
		// Its only light is the board's own, on PB0
		a->lightNow[0] = a->lightNow[1] = 0;
		a->lightNow[2] = d[DDRB] & ~d[PORTB] & 1 ? 255 : 0;
		return;
	}
	int const high[3] = {
		highOf(&t[ARDUBOY_T1], 1, d[TCCR1A] >> 4 & 3),
		highOf(&t[ARDUBOY_T0], 0, d[TCCR0A] >> 6),
		highOf(&t[ARDUBOY_T1], 0, d[TCCR1A] >> 6),
	};
	static const uint8_t pins[3] = { 0x40, 0x80, 0x20 };
	for (unsigned i = 0; i < 3; i++) {
		int const level = high[i] < 0 ? (d[PORTB] & pins[i] ? 255 : 0) : high[i];
		a->lightNow[i] = (uint8_t) (d[DDRB] & pins[i] ? 255 - level : 0);
	}
}

static void portWrite(struct Arduboy* a, uint16_t port, uint8_t v) {
	uint8_t const was = a->s.data[port];
	bool const speaker = port == PORTC || port == DDRC || port == PORTF || port == DDRF;
	if (speaker) {
		catchUpSound(a);
	}
	a->s.data[port] = v;
	if (port == PORTB) {
		lightChanged(a);
	}
	if (a->fxImage.fitted && (a->mini ? port == PORTE || port == DDRE : port == PORTD || port == DDRD)) {
		// Its select: PD1 on the FX, PD2 on the development kit and PE2 on the Mini. It is pulled up while the pin isn't an output
		const uint8_t* const d = a->s.data;
		bool const low = a->mini ? d[DDRE] & ~d[PORTE] & 4 : d[DDRD] & ~d[PORTD] & (a->s.kit ? 4 : 2);
		w25qSelect(&a->s.fx, &a->fxImage, &a->s.fxChanged, low, a->s.cpu.cycles, ARDUBOY_CLOCK);
	}
	if (speaker) {
		pinsNow(a, a->s.cpu.cycles);
	} else if (port == PORTD && was & ~v & (a->s.kit ? 0x40 : 0x80)) {
		ssdReset(&a->s.display, a->screen);
	}
}

static void adcControl(struct Arduboy* a, uint8_t v) {
	uint8_t* const d = a->s.data;
	bool const running = a->s.adcDone != NEVER;
	bool const wasOn = d[ADCSRA] & 0x80;
	// The flag goes when a one is written to it
	uint8_t const flag = d[ADCSRA] & 0x10 & ~v;
	d[ADCSRA] = (uint8_t) ((v & 0xAF) | flag);
	if (!(v & 0x80)) {
		a->s.adcDone = NEVER;
		return;
	}
	a->s.adcFirst |= !wasOn;
	if (v & 0x40 && !running) {
		unsigned const scale = v & 7 ? v & 7 : 1;
		a->s.adcDone = a->s.cpu.cycles + ((a->s.adcFirst ? 25u : 13u) << scale);
		a->s.adcFirst = false;
	}
}

static void adcFinish(struct Arduboy* a) {
	uint8_t* const d = a->s.data;
	// Nothing measured is known: about the 1.1 V reference against a full battery, with noise in the
	// lowest bits that is the same each time the machine is started
	a->s.noise ^= a->s.noise << 13;
	a->s.noise ^= a->s.noise >> 17;
	a->s.noise ^= a->s.noise << 5;
	unsigned const value = 300 + (a->s.noise & 7);
	unsigned const out = d[ADMUX] & 0x20 ? value << 6 : value;
	d[ADCL] = (uint8_t) out;
	d[ADCH] = (uint8_t) (out >> 8);
	d[ADCSRA] |= 0x10;
	a->s.adcDone = NEVER;
	if (d[ADCSRA] & 0x20) {
		a->s.adcDone = a->s.cpu.cycles + (13u << (d[ADCSRA] & 7 ? d[ADCSRA] & 7 : 1));
	}
}

static uint8_t ioRead(struct Arduboy* a, uint16_t at) {
	uint8_t* const d = a->s.data;
	uint64_t const now = a->s.cpu.cycles;
	switch (at) {
	case PINB: case PINC: case PIND: case PINE: case PINF:
		return pinRead(a, at);
	case TIFR0: catchUp(a, ARDUBOY_T0); return a->s.timers[ARDUBOY_T0].flags;
	case TIFR1: catchUp(a, ARDUBOY_T1); return a->s.timers[ARDUBOY_T1].flags;
	case TIFR3: catchUp(a, ARDUBOY_T3); return a->s.timers[ARDUBOY_T3].flags;
	case TIFR4: catchUp(a, ARDUBOY_T4); return fourOut(a->s.timers[ARDUBOY_T4].flags);
	case TCNT0: catchUp(a, ARDUBOY_T0); return (uint8_t) a->s.timers[ARDUBOY_T0].count;
	case TCNT4:
		catchUp(a, ARDUBOY_T4);
		d[TC4H] = (uint8_t) (a->s.timers[ARDUBOY_T4].count >> 8);
		return (uint8_t) a->s.timers[ARDUBOY_T4].count;
	case EECR:
		return eepromStatus(&a->s.rom, d[EECR], now);
	case SPSR:
		if (now < a->s.spiDone) {
			return d[SPSR] & 0x7F;
		}
		a->s.spiFlagRead = d[SPSR] & 0x80;
		return d[SPSR];
	case SPDR:
		if (a->s.spiFlagRead && now >= a->s.spiDone) {
			d[SPSR] &= 0x3F;
			a->s.spiFlagRead = false;
			schedule(a);
		}
		return now >= a->s.spiDone ? d[SPDR] = a->s.spiIn : d[SPDR];
	case PLLCSR:
		return (uint8_t) (d[PLLCSR] | (d[PLLCSR] >> 1 & 1));  // locked as soon as it's on
	case ADCSRA:
		return (uint8_t) (d[ADCSRA] | (a->s.adcDone != NEVER ? 0x40 : 0));
	case UCSR1A:
		return d[UCSR1A] | 0x20;  // always ready to send
	default:
		if (at >= TCCR1A && at < TCCR1A + 14) {
			catchUp(a, ARDUBOY_T1);
			return wordRead(a, ARDUBOY_T1, at - TCCR1A);
		}
		if (at >= TCCR3A && at < TCCR3A + 14) {
			catchUp(a, ARDUBOY_T3);
			return wordRead(a, ARDUBOY_T3, at - TCCR3A);
		}
		return d[at];
	}
}

static void ioWrite(struct Arduboy* a, uint16_t at, uint8_t v) {
	uint8_t* const d = a->s.data;
	struct Timer* const t = a->s.timers;
	switch (at) {
	case PINB: case PINC: case PIND: case PINE: case PINF:
		portWrite(a, at + 2, d[at + 2] ^ v);  // a one written to PIN turns the port's bit over
		return;
	case PORTC: case DDRC: case PORTD: case DDRD: case PORTE: case DDRE: case PORTF: case DDRF:
		portWrite(a, at, v);
		return;
	case PORTB: case DDRB:
		d[at] = v;
		lightChanged(a);
		return;
	case TIFR0: catchUp(a, ARDUBOY_T0); t[ARDUBOY_T0].flags &= (uint8_t) ~v; break;
	case TIFR1: catchUp(a, ARDUBOY_T1); t[ARDUBOY_T1].flags &= (uint8_t) ~v; break;
	case TIFR3: catchUp(a, ARDUBOY_T3); t[ARDUBOY_T3].flags &= (uint8_t) ~v; break;
	case TIFR4: catchUp(a, ARDUBOY_T4); t[ARDUBOY_T4].flags &= (uint8_t) ~fourIn(v); break;
	case TIMSK0: catchUp(a, ARDUBOY_T0); d[at] = v; t[ARDUBOY_T0].mask = v & 7; break;
	case TIMSK1: catchUp(a, ARDUBOY_T1); d[at] = v; t[ARDUBOY_T1].mask = v & 0x2F; break;
	case TIMSK3: catchUp(a, ARDUBOY_T3); d[at] = v; t[ARDUBOY_T3].mask = v & 0x2F; break;
	case TIMSK4: catchUp(a, ARDUBOY_T4); d[at] = v; t[ARDUBOY_T4].mask = fourIn(v); break;
	case PCIFR: case EIFR:
		d[at] &= (uint8_t) ~v;
		break;
	case EECR: a->s.cpu.cycles += eepromControl(&a->s.rom, a->s.eeprom, ARDUBOY_EEPROM, d + EECR, v, a->s.cpu.cycles, ARDUBOY_HZ); break;
	case GTCCR:
		if (v & 1) {
			for (unsigned i = ARDUBOY_T0; i <= ARDUBOY_T3; i++) {
				catchUp(a, i);
				t[i].origin = a->s.cpu.cycles;
			}
		}
		d[at] = v & 0x80 ? v & 0x81 : 0;
		break;
	case TCCR0A: case TCCR0B:
		catchUp(a, ARDUBOY_T0);
		d[at] = v;
		timerByteMode(&t[ARDUBOY_T0], d[TCCR0A], d[TCCR0B], timerPrescale);
		lightChanged(a);
		break;
	case TCNT0: catchUp(a, ARDUBOY_T0); timerCount(&t[ARDUBOY_T0], v, a->s.cpu.cycles, NULL, NULL); break;
	case OCR0A: case OCR0B:
		catchUp(a, ARDUBOY_T0);
		d[at] = v;
		timerCompare(&t[ARDUBOY_T0], at - OCR0A, v);
		lightChanged(a);
		break;
	case PLLCSR: case PLLFRQ: case TCCR4A: case TCCR4B: case 0xC2: case TCCR4D: case TCCR4E:
		catchUpSound(a);
		d[at] = v;
		if (at == TCCR4B && v & 0x40) {
			t[ARDUBOY_T4].origin = a->s.cpu.cycles;
			d[at] &= 0xBF;
		}
		timerFourMode(a);
		pinsNow(a, a->s.cpu.cycles);
		break;
	case TCNT4:
		catchUp(a, ARDUBOY_T4);
		timerCount(&t[ARDUBOY_T4], (uint16_t) ((d[TC4H] & 3) << 8 | v), a->s.cpu.cycles, edge, a);
		break;
	case OCR4A: case OCR4A + 1: case OCR4D:
		catchUp(a, ARDUBOY_T4);
		d[at] = v;
		fourCompare(a, at == OCR4D ? 2 : at - OCR4A, v);
		break;
	case OCR4C:
		catchUp(a, ARDUBOY_T4);
		d[at] = v;
		t[ARDUBOY_T4].top = (uint16_t) ((d[TC4H] & 3) << 8 | v);
		break;
	case SPCR: d[at] = v; break;
	case SPSR: d[at] = (uint8_t) ((d[at] & 0xFE) | (v & 1)); break;
	case SPDR: spiSend(a, v); break;
	case MCUSR: d[at] &= v; break;
	case WDTCSR:
		// Changing WDE and the time needs WDCE set just before, which nothing here asks for
		d[at] = (uint8_t) ((v & 0x6F) | (d[at] & 0x80 & ~v));
		watchdogRestart(a);
		break;
	case ADCSRA: adcControl(a, v); break;
	case ADCL: case ADCH: return;
	case TWCR:
		if (a->other) {
			twiControl(twiSide(a), twiSide(a->other), v, a->s.cpu.cycles);
			yield(a);
			schedule(a->other);
			break;
		}
		// Nothing is on the bus: a start is made, and what is sent after it isn't acknowledged
		d[at] = v & 0x7F;
		if ((v & 0x84) == 0x84 && !(v & 0x10)) {
			d[TWSR] = (uint8_t) ((d[TWSR] & 3) | (v & 0x20 ? 0x08 : 0x20));
			d[at] |= 0x80;
		}
		break;
	case TWSR: d[at] = (uint8_t) ((d[at] & 0xF8) | (v & 3)); break;
	case PCICR: case EIMSK: case 0xC9: d[at] = v; break;
	default:
		if (at >= TCCR1A && at < TCCR1A + 14) {
			catchUp(a, ARDUBOY_T1);
			wordWrite(a, ARDUBOY_T1, at - TCCR1A, v);
			lightChanged(a);
			break;
		}
		if (at >= TCCR3A && at < TCCR3A + 14) {
			catchUpSound(a);
			wordWrite(a, ARDUBOY_T3, at - TCCR3A, v);
			pinsNow(a, a->s.cpu.cycles);
			break;
		}
		d[at] = v;
		return;
	}
	schedule(a);
}

// SBI and CBI touch only their bit: in a register of flags, or a PIN, the others are left alone
static void ioBit(struct Arduboy* a, uint16_t at, unsigned bit, bool set) {
	switch (at) {
	case PINB: case PINC: case PIND: case PINE: case PINF:
	case TIFR0: case TIFR1: case TIFR3: case TIFR4: case PCIFR: case EIFR:
		if (set) {
			ioWrite(a, at, (uint8_t) bit);
		}
		break;
	default: {
		uint8_t const v = at == EECR ? ioRead(a, at) : a->s.data[at];
		ioWrite(a, at, (uint8_t) (set ? v | bit : v & ~bit));
	}
	}
}

#define AVR_NAME(x) arduboyCpu##x
#define AVR_MACHINE struct Arduboy
#define AVR_CPU(m) ((m)->s.cpu)
#define AVR_DATA(m) ((m)->s.data)
#define AVR_DATA_END ARDUBOY_DATA
#define AVR_FLASH(m) ((m)->flash)
#define AVR_CODE(m) ((m)->code)
#define AVR_FLASH_MASK 0x7FFF
#define AVR_IO_READ(m, at) ioRead(m, at)
#define AVR_IO_WRITE(m, at, v) ioWrite(m, at, v)
#define AVR_IO_BIT(m, at, b, s) ioBit(m, at, b, s)
#define AVR_TAKEN(m, vector) taken(m, vector)
#define AVR_SLEEP(m) ((m)->s.data[SMCR] & 1)
#define AVR_WDR(m) do { watchdogRestart(m); schedule(m); } while (0)
#define AVR_SPM(m) ((void) 0)
#include "avr/avr.inc"

// ----

// The chip's reset; the clock, the RAM, the EEPROM and the display's RAM go on as they are.
static void chipReset(struct Arduboy* a, uint8_t cause) {
	struct ArduboyState* const s = &a->s;
	catchUpSound(a);
	uint64_t const now = s->cpu.cycles;
	if (a->other) {
		twiControl(twiSide(a), twiSide(a->other), 0, now);
		schedule(a->other);
	}
	memset(s->data + 0x20, 0, 0xE0);
	s->data[MCUSR] = cause;
	s->data[PLLFRQ] = 4;
	s->data[TWSR] = 0xF8;
	s->data[OCR4C] = 0xFF;
	memset(s->timers, 0, sizeof(s->timers));
	for (unsigned i = 0; i < ARDUBOY_TIMERS; i++) {
		s->timers[i].at = s->timers[i].origin = now;
		s->timers[i].most = i == ARDUBOY_T0 ? 0xFF : i == ARDUBOY_T4 ? 0x3FF : 0xFFFF;
		s->timers[i].numerator = 1;
		s->timers[i].top = i == ARDUBOY_T4 ? 0xFF : s->timers[i].most;
	}
	memset(s->temp, 0, sizeof(s->temp));
	s->spiIn = 0;
	s->spiDone = s->rom.done = s->rom.armed = 0;
	s->adcDone = s->watchdogAt = NEVER;
	s->spiFlagRead = s->adcFirst = false;
	w25qSelect(&s->fx, &a->fxImage, &s->fxChanged, false, now, ARDUBOY_CLOCK);
	s->cpu = (struct Avr) { .cycles = now, .sp = ARDUBOY_DATA - 1 };
	if (a->fxImage.fitted) {
		// The FX's bootloader runs before a game and has driven the flash's select, high; a game may count on
		// the pin being an output
		s->data[a->mini ? DDRE : DDRD] |= a->mini ? 4 : 2;
		s->data[a->mini ? PORTE : PORTD] |= a->mini ? 4 : 2;
	}
	pinsNow(a, now);
	schedule(a);
}

void arduboyInit(struct Arduboy* a, const uint8_t* flash) {
	avrMakeOps();
	memset(a, 0, sizeof(*a));
	a->flash = flash;
	avrDecode(a->code, flash, AVR_FLASH_MASK);
	memset(a->s.eeprom, 0xFF, sizeof(a->s.eeprom));
	a->s.noise = 0x2545F491;
	a->stopAt = NEVER;
	ssdReset(&a->s.display, a->screen);
	chipReset(a, 1);
}

void arduboyBoard(struct Arduboy* a, enum ScreenChip screen, bool mini) {
	a->screen = screen;
	a->mini = mini;
	ssdReset(&a->s.display, screen);
	chipReset(a, 1);
}

void arduboyLink(struct Arduboy* a, struct Arduboy* b) {
	a->other = b;
	b->other = a;
	twiReset(&a->twi);
	twiReset(&b->twi);
	schedule(a);
	schedule(b);
}

void arduboyFx(struct Arduboy* a, const uint8_t* data, size_t dataSize, const uint8_t* save, size_t saveSize) {
	w25qFit(&a->fxImage, data, dataSize, save, saveSize);
	chipReset(a, 1);
}

size_t arduboyStateSize(const struct Arduboy* a) {
	return a->fxImage.fitted ? sizeof(a->s) : offsetof(struct ArduboyState, fxChanged);
}

_Static_assert(offsetof(struct ArduboyState, fxChanged) == offsetof(struct ArduboyState, eeprom) + ARDUBOY_EEPROM, "one save");

size_t arduboySaveSize(const struct Arduboy* a) {
	return ARDUBOY_EEPROM + (a->fxImage.fitted ? sizeof(a->s.fxChanged) : 0);
}

void arduboyReset(struct Arduboy* a) {
	ssdReset(&a->s.display, a->screen);
	chipReset(a, 2);
}

// The buttons' own interrupts: A's is INT6, B's a pin change's
static void press(struct Arduboy* a, uint8_t buttons) {
	uint8_t* const d = a->s.data;
	uint8_t const changed = a->s.buttons ^ buttons;
	a->s.buttons = buttons;
	unsigned const sense = d[EICRB] >> 4 & 3;
	bool const down = buttons & ARDUBOY_A;
	if ((changed & ARDUBOY_A && (sense == 1 || (sense == 2 && down) || (sense == 3 && !down))) || (!sense && down)) {
		d[EIFR] |= 0x40;
	}
	if (changed & ARDUBOY_B && d[PCMSK0] & 0x10) {
		d[PCIFR] |= 1;
	}
}

static void frameBegin(struct Arduboy* a, uint8_t buttons) {
	a->began = a->s.cpu.cycles;
	memset(a->high, 0, sizeof(a->high));
	// From the state alone, so a frame's light is the same after a load
	lightChanged(a);
	memset(a->lightSum, 0, sizeof(a->lightSum));
	press(a, buttons);
	schedule(a);
}

static void runTo(struct Arduboy* a, uint64_t end) {
	struct ArduboyState* const s = &a->s;
	while (s->cpu.cycles < end) {
		if (a->debug) {
			if (avrDebugStops(a->debug, &s->cpu, s->data, a->code, AVR_FLASH_MASK)) {
				return;
			}
			s->cpu.until = s->cpu.asleep ? s->cpu.until : s->cpu.cycles + 1;
		}
		arduboyCpuRun(a);
		for (unsigned i = 0; i < ARDUBOY_TIMERS; i++) {
			catchUp(a, i);
		}
		if (s->adcDone <= s->cpu.cycles) {
			adcFinish(a);
		}
		if (s->watchdogAt <= s->cpu.cycles) {
			if (s->data[WDTCSR] & 0x40) {
				s->data[WDTCSR] |= 0x80;
				watchdogRestart(a);
			} else {
				chipReset(a, 8);
			}
		}
		if (a->other && a->twi.done <= s->cpu.cycles) {
			twiFinish(twiSide(a), twiSide(a->other));
			yield(a);
			schedule(a->other);
		}
		schedule(a);
		if (a->stopAt <= s->cpu.cycles) {
			break;
		}
	}
}

static void frameEnd(struct Arduboy* a) {
	struct ArduboyState* const s = &a->s;
	uint64_t const end = s->frameStart + ARDUBOY_FRAME;
	for (unsigned pin = 0; pin < 2; pin++) {
		pinTime(a, pin, end);
	}
	for (unsigned i = 0; i < ARDUBOY_SAMPLES; i++) {
		// The piezo hears the difference between its pins, and not a level that stays
		int32_t const level = ((int32_t) a->high[0][i] - (int32_t) a->high[1][i]) * 36;  // 334 cycles most: 12024
		s->soundLevel += level - (s->soundLevel >> 8);
		int32_t const out = level - (s->soundLevel >> 8);
		a->sound[i] = (int16_t) (out > 32767 ? 32767 : out < -32768 ? -32768 : out);
	}
	lightRun(a, s->cpu.cycles);
	for (unsigned i = 0; i < 3; i++) {
		a->light[i] = (uint8_t) (a->lightSum[i] / (s->cpu.cycles - a->began));
	}
	ssdRun(&s->display, a->screen, end, ARDUBOY_CLOCK);
	// In every frame, seen or not, so that a state holds the same however it was reached
	uint8_t score = s->flicker & ~FLICKER_KNOWN;
	ssdAutoBlend(&s->display, &score);
	s->flicker = score | FLICKER_KNOWN;
	s->frameStart = end;
	// As a load leaves it, so a state is the same bytes whether or not one was loaded: netplay compares them
	schedule(a);
	// SP and SREG where achievements look for them
	s->data[0x5D] = (uint8_t) s->cpu.sp;
	s->data[0x5E] = (uint8_t) (s->cpu.sp >> 8);
	s->data[0x5F] = s->cpu.sreg;
}

void arduboyRun(struct Arduboy* a, uint8_t buttons) {
	if (!a->midFrame) {
		frameBegin(a, buttons);
	}
	uint64_t const end = a->s.frameStart + ARDUBOY_FRAME;
	runTo(a, end);
	a->midFrame = a->s.cpu.cycles < end;
	if (!a->midFrame) {
		frameEnd(a);
	}
}

void arduboyRunLinked(struct Arduboy* a, struct Arduboy* b, uint8_t buttons, uint8_t others) {
	frameBegin(a, buttons);
	frameBegin(b, others);
	uint64_t const end = a->s.frameStart + ARDUBOY_FRAME;
	for (uint64_t at = a->s.frameStart; at < end;) {
		// Turn by turn, each turn shorter than a byte on the bus while one goes: 9 bits of at least 16 cycles
		bool const going = a->twi.doing || b->twi.doing || a->twi.holds || b->twi.holds;
		at += going ? 64 : (a->s.data[TWCR] | b->s.data[TWCR]) & 4 ? 256 : 1024;
		at = at > end ? end : at;
		a->stopAt = b->stopAt = at;
		schedule(a);
		runTo(a, at);
		at = a->s.cpu.cycles < at ? a->s.cpu.cycles : at;
		b->stopAt = at;
		schedule(b);
		runTo(b, at);
	}
	a->stopAt = b->stopAt = NEVER;
	frameEnd(a);
	frameEnd(b);
}

void arduboyLoaded(struct Arduboy* a) {
	struct ArduboyState* const s = &a->s;
	avrLoaded(&s->cpu);
	uint64_t const now = s->cpu.cycles;
	twiLoaded(&a->twi, now);
	a->midFrame = false;
	ssdLoaded(&s->display, a->screen, now);
	if (!(s->flicker & FLICKER_KNOWN) || (s->flicker & 0x3F) > 60) {
		// As after some frames of what it shows now
		s->flicker = FLICKER_KNOWN | (ssdFlicker(&s->display) >= 150 ? 0x80 | 60 : 0);
	}
	// The frame starts within an instruction of the clock
	if (s->frameStart > now || now - s->frameStart > 64) {
		s->frameStart = now;
	}
	for (unsigned i = 0; i < ARDUBOY_TIMERS; i++) {
		timerLoaded(&s->timers[i], now, i == ARDUBOY_T0 ? 0xFF : i == ARDUBOY_T4 ? 0x3FF : 0xFFFF, 36, 6u << 14);
	}
	loadedBool(&s->spiFlagRead);
	loadedBool(&s->adcFirst);
	loadedBool(&s->kit);
	loadedBool(&s->fx.selected);
	loadedBool(&s->fx.enabled);
	loadedBool(&s->fx.asleep);
	s->soundLevel = loadedWithin(s->soundLevel, 1 << 24);
	for (unsigned i = 0; i < 2; i++) {
		s->pinSince[i] = s->frameStart;
	}
	s->fx.address &= W25Q_SIZE - 1;
	if (!s->noise) {
		s->noise = 1;
	}
	schedule(a);
}
