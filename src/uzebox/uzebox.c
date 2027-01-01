/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "uzebox/uzebox.h"
#include "avr/loaded.h"

#include <string.h>

#define NEVER UINT64_MAX
#define CLOCK 28636364u

// The ATmega644's registers, by data address (data sheet, section 28)
enum {
	PINA = 0x20, DDRA = 0x21, PORTA = 0x22, PINB = 0x23, DDRB = 0x24, PORTB = 0x25, PINC = 0x26, DDRC = 0x27, PORTC = 0x28, PIND = 0x29,
	DDRD = 0x2A, PORTD = 0x2B,
	TIFR0 = 0x35, TIFR1 = 0x36, TIFR2 = 0x37, PCIFR = 0x3B, EIFR = 0x3C, EECR = 0x3F, GTCCR = 0x43, TCCR0A = 0x44, TCCR0B = 0x45, TCNT0 = 0x46,
	OCR0A = 0x47, OCR0B = 0x48, SPCR = 0x4C, SPSR = 0x4D, SPDR = 0x4E, SMCR = 0x53, MCUSR = 0x54, WDTCSR = 0x60, TIMSK0 = 0x6E, TIMSK1 = 0x6F,
	TIMSK2 = 0x70, ADCL = 0x78, ADCH = 0x79, ADCSRA = 0x7A, TCCR1A = 0x80, TCCR2A = 0xB0, TCCR2B = 0xB1, TCNT2 = 0xB2, OCR2A = 0xB3, OCR2B = 0xB4,
	UCSR0A = 0xC0, UCSR0B = 0xC1, UCSR0C = 0xC2, UDR0 = 0xC6, UCSR1A = 0xC8,
};

enum {
	VECTOR_WDT = 8, VECTOR_T2_A = 9, VECTOR_T2_B = 10, VECTOR_T2_OVERFLOW = 11, VECTOR_T1_CAPTURE = 12, VECTOR_T1_A = 13, VECTOR_T1_B = 14,
	VECTOR_T1_OVERFLOW = 15, VECTOR_T0_A = 16, VECTOR_T0_B = 17, VECTOR_T0_OVERFLOW = 18, VECTOR_SPI = 19, VECTOR_RX = 20, VECTOR_UDRE = 21, VECTOR_TX = 22, VECTOR_ADC = 24,
	VECTOR_EEPROM = 25,
};

// ---- The picture. NTSC's visible part begins 9.4 us after the sync's fall and is 52.7 long, 1508 cycles. Games
// that fill it draw 1440 of them, but where they start depends on their video mode: 289 to 313 cycles after the
// sync, measured over 43 games. The window holds them all.

#define VISIBLE_FROM 289
// Lines from the start of the vertical sync's broad pulses to the first shown: 3 of those, 3 of
// equalizing pulses, and 21 that are blank. Full-height games draw 224 lines from there.
#define FIRST_LINE 27

static void showTo(struct Uzebox* u, uint64_t to) {
	struct UzeboxState* const s = &u->s;
	uint64_t const from = s->shown;
	s->shown = to;
	if (u->hidden) {
		return;
	}
	uint64_t const row = (s->line - s->vertical + UZEBOX_LINE / 4) / UZEBOX_LINE - FIRST_LINE;
	if (row >= UZEBOX_HEIGHT) {
		return;
	}
	uint64_t const start = s->line + VISIBLE_FROM;
	if (to <= start) {
		return;
	}
	unsigned a = from <= start ? 0 : (unsigned) ((from - start + 1) / 2);
	unsigned b = (unsigned) ((to - start + 1) / 2);
	b = b > UZEBOX_WIDTH ? UZEBOX_WIDTH : b;
	if (a < b) {
		// The encoder is on while PB4 is high
		bool const on = s->data[PORTB] & s->data[DDRB] & 0x10;
		memset(&u->picture[row][a], on ? s->data[PORTC] & s->data[DDRC] : 0, b - a);
	}
}

static void syncChange(struct Uzebox* u, bool high) {
	struct UzeboxState* const s = &u->s;
	uint64_t const now = s->cpu.cycles;
	if (u->sync) {
		u->sync(u, now, high);
	}
	if (!high) {
		showTo(u, now);
		// The equalizing pulses' falls between lines aren't lines
		if (now - s->line > UZEBOX_LINE * 3 / 4) {
			s->line = now;
		}
		s->syncFell = now;
		return;
	}
	// A pulse is low for 2.3 or 4.7 us, the vertical sync's broad ones for 27
	bool const broad = now - s->syncFell > 400;
	if (broad && !s->broad) {
		s->vertical = s->line = s->syncFell;
		u->frameDone = true;
	}
	s->broad = broad;
}

// ---- The sound: timer 2's PWM on PD7, by its duty

static void soundTo(struct Uzebox* u, uint64_t to) {
	struct UzeboxState* const s = &u->s;
	// Clearing at the match (COM2A 2) in PWM; else the pin stays
	int32_t const duty = s->data[TCCR2A] >> 6 == 2 ? s->data[OCR2A] : 0;
	while (s->soundTo < to) {
		uint64_t const sample = (s->sampleEnd + 2) / 3;
		uint64_t const stop = sample < to ? sample : to;
		s->soundSum += duty * (int32_t) (stop - s->soundTo);
		s->soundTo = stop;
		if (stop == sample) {
			int32_t const level = s->soundSum * 48 / 607;  // a sample is 606.67 cycles: 12240 at most
			s->soundLevel += level - (s->soundLevel >> 9);
			if (u->samples < UZEBOX_SAMPLES_MOST) {
				int32_t const out = 2 * (level - (s->soundLevel >> 9));
				u->sound[u->samples++] = (int16_t) (out > 32767 ? 32767 : out < -32768 ? -32768 : out);
			}
			s->soundSum = 0;
			s->sampleEnd += UZEBOX_LINE;
		}
	}
}

// ---- Interrupts, and the next cycle at which something happens by itself

static void catchUp(struct Uzebox* u, unsigned timer) {
	timerCatchUp(&u->s.timers[timer], u->s.cpu.cycles, NULL, NULL);
}

static void serialTo(struct Uzebox* u, uint64_t now) {
	uint8_t* const d = u->s.data;
	while (u->serial.done <= now || (u->net && u->wifi.next <= now)) {
		if (u->serial.done <= now && (!u->net || u->serial.done <= u->wifi.next)) {
			uint64_t const at = u->serial.done;
			unsigned const bit = usartBit(d + UCSR0A);
			uint8_t const v = usartShifted(&u->serial, d + UCSR0A);
			if (u->net) {
				espByte(&u->wifi, u->net, v, bit, at);
			}
		} else {
			uint8_t v;
			unsigned bit;
			if (espRun(&u->wifi, u->net, u->wifi.next, &v, &bit)) {
				usartReceive(&u->serial, d + UCSR0A, v, bit);
			}
		}
	}
}

static void schedule(struct Uzebox* u) {
	struct UzeboxState* const s = &u->s;
	const uint8_t* const d = s->data;
	uint64_t const now = s->cpu.cycles;
	uint64_t next = s->frameStart + UZEBOX_FRAME_MOST, irq = 0;
#define LINE(on, vector) irq |= (uint64_t) ((on) != 0) << (vector)
#define SOON(cycle) do { uint64_t const c = (cycle); next = c < next ? c : next; } while (0)
	static const uint8_t first[UZEBOX_TIMERS] = { VECTOR_T0_A, VECTOR_T1_A, VECTOR_T2_A };
	for (unsigned i = 0; i < UZEBOX_TIMERS; i++) {
		unsigned const on = s->timers[i].flags & s->timers[i].mask;
		LINE(on & TIMER_A, first[i]);
		LINE(on & TIMER_B, first[i] + 1);
		LINE(on & TIMER_OVERFLOW, first[i] + 2);
		LINE(on & TIMER_CAPTURE, VECTOR_T1_CAPTURE);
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
	SOON(s->adcDone);
	LINE((d[ADCSRA] & 0x18) == 0x18, VECTOR_ADC);
	SOON(s->watchdogAt);
	LINE((d[WDTCSR] & 0xC0) == 0xC0, VECTOR_WDT);
	serialTo(u, now);
	SOON(u->serial.done);
	if (u->net) {
		SOON(u->wifi.next);
	}
	if (d[UCSR0B] & 0xE0) {
		unsigned const on = usartStatus(&u->serial, 0) & d[UCSR0B];
		LINE(on & 0x80, VECTOR_RX);
		LINE(on & 0x40, VECTOR_TX);
		LINE(on & 0x20, VECTOR_UDRE);
	}
#undef LINE
#undef SOON
	s->cpu.irq = irq;
	s->cpu.until = u->frameDone ? now : next;
}

static void taken(struct Uzebox* u, unsigned vector) {
	uint8_t* const d = u->s.data;
	struct Timer* const t = u->s.timers;
	switch (vector) {
	case VECTOR_T0_A: t[UZEBOX_T0].flags &= (uint8_t) ~TIMER_A; break;
	case VECTOR_T0_B: t[UZEBOX_T0].flags &= (uint8_t) ~TIMER_B; break;
	case VECTOR_T0_OVERFLOW: t[UZEBOX_T0].flags &= (uint8_t) ~TIMER_OVERFLOW; break;
	case VECTOR_T1_CAPTURE: t[UZEBOX_T1].flags &= (uint8_t) ~TIMER_CAPTURE; break;
	case VECTOR_T1_A: t[UZEBOX_T1].flags &= (uint8_t) ~TIMER_A; break;
	case VECTOR_T1_B: t[UZEBOX_T1].flags &= (uint8_t) ~TIMER_B; break;
	case VECTOR_T1_OVERFLOW: t[UZEBOX_T1].flags &= (uint8_t) ~TIMER_OVERFLOW; break;
	case VECTOR_T2_A: t[UZEBOX_T2].flags &= (uint8_t) ~TIMER_A; break;
	case VECTOR_T2_B: t[UZEBOX_T2].flags &= (uint8_t) ~TIMER_B; break;
	case VECTOR_T2_OVERFLOW: t[UZEBOX_T2].flags &= (uint8_t) ~TIMER_OVERFLOW; break;
	case VECTOR_SPI: d[SPSR] &= 0x7F; break;
	case VECTOR_TX: u->serial.sent = 0; break;
	case VECTOR_ADC: d[ADCSRA] &= 0xEF; break;
	// With a reset to follow, the interrupt's enable goes too, so the next time-out resets
	case VECTOR_WDT: d[WDTCSR] &= d[WDTCSR] & 8 ? 0x3F : 0x7F; break;
	default: break;
	}
	schedule(u);
}

// ---- The other parts

static void watchdogRestart(struct Uzebox* u) {
	uint8_t const v = u->s.data[WDTCSR];
	unsigned const scale = (v & 7) | (v >> 2 & 8);
	// Its own oscillator is 128 kHz
	u->s.watchdogAt = v & 0x48 ? u->s.cpu.cycles + ((uint64_t) CLOCK * 2048 / 128000 << (scale > 9 ? 9 : scale)) : NEVER;
}

static void spiSend(struct Uzebox* u, uint8_t v) {
	uint8_t* const d = u->s.data;
	uint64_t const now = u->s.cpu.cycles;
	if (!(d[SPCR] & 0x40)) {
		return;
	}
	if (now < u->s.spiDone) {
		d[SPSR] |= 0x40;  // a write while one is being sent is lost
		return;
	}
	d[SPDR] = u->s.spiIn;
	if (u->s.spiFlagRead) {
		d[SPSR] &= 0x3F;
	}
	u->s.spiFlagRead = false;
	d[SPSR] |= 0x80;  // seen once the byte has gone
	unsigned const divider = (4u << 2 * (d[SPCR] & 3) >> ((d[SPCR] & 3) == 3)) >> (d[SPSR] & 1);
	u->s.spiDone = now + 1 + 8 * divider;
	u->s.spiIn = u->s.ram.selected ? spiRamByte(&u->s.ram, v) : 0xFF;
	if (u->s.card.selected) {
		u->s.spiIn &= sdByte(&u->s.card, &u->cardImage, &u->s.cardChanged, v);
	}
}

static void adcControl(struct Uzebox* u, uint8_t v) {
	uint8_t* const d = u->s.data;
	d[ADCSRA] = (uint8_t) ((v & 0xAF) | (d[ADCSRA] & 0x10 & ~v));
	if (!(v & 0x80)) {
		u->s.adcDone = NEVER;
	} else if (v & 0x40 && u->s.adcDone == NEVER) {
		u->s.adcDone = u->s.cpu.cycles + (13u << (v & 7 ? v & 7 : 1));
	}
}

static void adcFinish(struct Uzebox* u) {
	uint8_t* const d = u->s.data;
	// Nothing is connected to it: noise, the same each time the machine is started
	u->s.noise ^= u->s.noise << 13;
	u->s.noise ^= u->s.noise >> 17;
	u->s.noise ^= u->s.noise << 5;
	d[ADCL] = (uint8_t) u->s.noise;
	d[ADCH] = u->s.noise >> 8 & 3;
	d[ADCSRA] |= 0x10;
	u->s.adcDone = NEVER;
}

static void portA(struct Uzebox* u, uint8_t v) {
	uint8_t* const d = u->s.data;
	uint8_t const was = d[PORTA];
	d[PORTA] = v;
	// PA2 latches the pads' buttons, PA3's rise moves each to its next
	if (u->keyed) {
		uzeKeyboardLines(&u->keyboard, was & 8, v & 4, v & 8);
	}
	for (unsigned i = 0; i < 2; i++) {
		if (u->moused[i]) {
			snesMouseLines(&u->mice[i], was & 4, v & 4, v & 8 && !(was & 8));
		} else if (v & 4) {
			u->s.pads[i] = u->s.buttons[i];
		} else if (v & 8 && !(was & 8)) {
			// The register's input is tied low, by which programs know a pad is there once it has sent its 16 bits
			u->s.pads[i] = (uint16_t) (u->s.pads[i] >> 1 | 0x8000);
		}
	}
}

static void portWrite(struct Uzebox* u, uint16_t at, uint8_t v) {
	uint8_t* const d = u->s.data;
	switch (at) {
	case PORTA:
	case DDRA:
		if (at == PORTA) {
			portA(u, v);
		} else {
			d[at] = v;
		}
		spiRamSelect(&u->s.ram, d[DDRA] & ~d[PORTA] & 0x10);
		break;
	case PORTB: case DDRB: {
		bool const was = d[PORTB] & d[DDRB] & 1;
		showTo(u, u->s.cpu.cycles);
		d[at] = v;
		bool const high = d[PORTB] & d[DDRB] & 1;
		if (was != high) {
			syncChange(u, high);
			if (u->frameDone) {
				u->s.cpu.until = u->s.cpu.cycles;
			}
		}
		break;
	}
	case PORTC: case DDRC:
		if (d[at] != v) {
			showTo(u, u->s.cpu.cycles);
			d[at] = v;
		}
		break;
	case PORTD: case DDRD:
		d[at] = v;
		sdSelect(&u->s.card, d[DDRD] & ~d[PORTD] & 0x40);
		if (u->net) {
			serialTo(u, u->s.cpu.cycles);
			espResetLine(&u->wifi, u->net, d[DDRD] & ~d[PORTD] & 8, u->s.cpu.cycles);
			schedule(u);
		}
		break;
	default:
		d[at] = v;
		break;
	}
}

static uint8_t ioRead(struct Uzebox* u, uint16_t at) {
	uint8_t* const d = u->s.data;
	uint64_t const now = u->s.cpu.cycles;
	switch (at) {
	case PINA: case PINB: case PINC: case PIND: {
		// A pad pulls its line low for a button that is down
		uint32_t const pad1 = u->moused[0] ? u->mice[0].bits : u->s.pads[0],
			pad2 = u->keyed ? !uzeKeyboardLine(&u->keyboard) : u->moused[1] ? u->mice[1].bits : u->s.pads[1];
		uint8_t const in = at == PINA ? (uint8_t) ~((pad1 & 1) | (pad2 & 1) << 1) : 0xFF;
		return (uint8_t) ((d[at + 2] & d[at + 1]) | (in & ~d[at + 1]));
	}
	case TIFR0: case TIFR1: case TIFR2:
		catchUp(u, at - TIFR0);
		return u->s.timers[at - TIFR0].flags;
	case TCNT0: catchUp(u, UZEBOX_T0); return (uint8_t) u->s.timers[UZEBOX_T0].count;
	case TCNT2: catchUp(u, UZEBOX_T2); return (uint8_t) u->s.timers[UZEBOX_T2].count;
	case EECR: return eepromStatus(&u->s.rom, d[EECR], now);
	case SPSR:
		if (now < u->s.spiDone) {
			return d[SPSR] & 0x7F;
		}
		u->s.spiFlagRead = d[SPSR] & 0x80;
		return d[SPSR];
	case SPDR:
		if (u->s.spiFlagRead && now >= u->s.spiDone) {
			d[SPSR] &= 0x3F;
			u->s.spiFlagRead = false;
			schedule(u);
		}
		return now >= u->s.spiDone ? d[SPDR] = u->s.spiIn : d[SPDR];
	case ADCSRA: return (uint8_t) (d[ADCSRA] | (u->s.adcDone != NEVER ? 0x40 : 0));
	case UCSR0A: serialTo(u, now); return usartStatus(&u->serial, d[UCSR0A]);
	case UDR0: {
		serialTo(u, now);
		uint8_t const v = usartRead(&u->serial);
		schedule(u);
		return v;
	}
	case UCSR1A: return d[at] | 0x20;  // always ready to send
	default:
		if (at >= TCCR1A + 4 && at < TCCR1A + 12) {
			catchUp(u, UZEBOX_T1);
			return timerWordRead(&u->s.timers[UZEBOX_T1], &u->s.temp, at - TCCR1A);
		}
		return d[at];
	}
}

static void ioWrite(struct Uzebox* u, uint16_t at, uint8_t v) {
	uint8_t* const d = u->s.data;
	struct Timer* const t = u->s.timers;
	// Timer 2's clocks aren't the others'
	static const uint16_t prescaleTwo[8] = { 0, 1, 8, 32, 64, 128, 256, 1024 };
	if (at >= PINA && at < PINA + 12) {
		if ((at - PINA) % 3 == 0) {
			portWrite(u, at + 2, d[at + 2] ^ v);  // a one written to PIN turns the port's bit over
		} else {
			portWrite(u, at, v);
		}
		return;
	}
	switch (at) {
	case TIFR0: case TIFR1: case TIFR2:
		catchUp(u, at - TIFR0);
		t[at - TIFR0].flags &= (uint8_t) ~v;
		break;
	case TIMSK0: case TIMSK1: case TIMSK2:
		catchUp(u, at - TIMSK0);
		d[at] = v;
		t[at - TIMSK0].mask = v & (at == TIMSK1 ? 0x27 : 7);
		break;
	case PCIFR: case EIFR: d[at] &= (uint8_t) ~v; break;
	case EECR: u->s.cpu.cycles += eepromControl(&u->s.rom, u->s.eeprom, UZEBOX_EEPROM, d + EECR, v, u->s.cpu.cycles, CLOCK); break;
	case GTCCR:
		for (unsigned i = 0; i < UZEBOX_TIMERS; i++) {
			// Timer 2's prescaler is its own: bit 1
			if (v & (i == UZEBOX_T2 ? 2 : 1)) {
				catchUp(u, i);
				t[i].origin = u->s.cpu.cycles;
			}
		}
		d[at] = v & 0x80 ? v & 0x83 : 0;
		break;
	case TCCR0A: case TCCR0B:
		catchUp(u, UZEBOX_T0);
		d[at] = v;
		timerByteMode(&t[UZEBOX_T0], d[TCCR0A], d[TCCR0B], timerPrescale);
		break;
	case TCCR2A: case TCCR2B:
		soundTo(u, u->s.cpu.cycles);
		catchUp(u, UZEBOX_T2);
		d[at] = v;
		timerByteMode(&t[UZEBOX_T2], d[TCCR2A], d[TCCR2B], prescaleTwo);
		break;
	case TCNT0: catchUp(u, UZEBOX_T0); timerCount(&t[UZEBOX_T0], v, u->s.cpu.cycles, NULL, NULL); break;
	case TCNT2: catchUp(u, UZEBOX_T2); timerCount(&t[UZEBOX_T2], v, u->s.cpu.cycles, NULL, NULL); break;
	case OCR0A: case OCR0B:
		catchUp(u, UZEBOX_T0);
		d[at] = v;
		timerCompare(&t[UZEBOX_T0], at - OCR0A, v);
		break;
	case OCR2A: case OCR2B:
		soundTo(u, u->s.cpu.cycles);
		catchUp(u, UZEBOX_T2);
		d[at] = v;
		timerCompare(&t[UZEBOX_T2], at - OCR2A, v);
		break;
	case SPSR: d[at] = (uint8_t) ((d[at] & 0xFE) | (v & 1)); break;
	case SPDR: spiSend(u, v); break;
	case MCUSR: d[at] &= v; break;
	case WDTCSR:
		// Changing WDE and the time needs WDCE set just before, which nothing here asks for
		d[at] = (uint8_t) ((v & 0x6F) | (d[at] & 0x80 & ~v));
		watchdogRestart(u);
		break;
	case ADCSRA: adcControl(u, v); break;
	case ADCL: case ADCH: return;
	case SPCR: d[at] = v; break;
	case UCSR0A:
		serialTo(u, u->s.cpu.cycles);
		d[at] = v & 3;
		u->serial.sent &= !(v & 0x40);
		break;
	case UCSR0B:
		serialTo(u, u->s.cpu.cycles);
		d[at] = v & 0xFD;
		if (!(v & 0x10)) {
			u->serial.count = u->serial.overrun = 0;
		}
		break;
	case UDR0:
		serialTo(u, u->s.cpu.cycles);
		usartWrite(&u->serial, d + UCSR0A, v, u->s.cpu.cycles);
		break;
	case TCCR1A: case TCCR1A + 1:
		catchUp(u, UZEBOX_T1);
		d[at] = v;
		timerWordMode(&t[UZEBOX_T1], d[TCCR1A], d[TCCR1A + 1]);
		break;
	default:
		if (at >= TCCR1A + 4 && at < TCCR1A + 12) {
			catchUp(u, UZEBOX_T1);
			timerWordWrite(&t[UZEBOX_T1], &u->s.temp, at - TCCR1A, v, u->s.cpu.cycles, NULL, NULL);
			break;
		}
		d[at] = v;
		return;
	}
	schedule(u);
}

// SBI and CBI touch only their bit: in a register of flags, or a PIN, the others are left alone
static void ioBit(struct Uzebox* u, uint16_t at, unsigned bit, bool set) {
	switch (at) {
	case PINA: case PINB: case PINC: case PIND: case TIFR0: case TIFR1: case TIFR2: case PCIFR: case EIFR:
		if (set) {
			ioWrite(u, at, (uint8_t) bit);
		}
		break;
	default: {
		uint8_t const v = at == EECR ? ioRead(u, at) : u->s.data[at];
		ioWrite(u, at, (uint8_t) (set ? v | bit : v & ~bit));
	}
	}
}

// The picture's port, which a game writes for most of a frame
static inline __attribute__((always_inline)) bool outFast(struct Uzebox* u, uint64_t now, uint16_t at, uint8_t v) {
	if (at != PORTC) {
		return false;
	}
	if (u->s.data[PORTC] != v) {
		showTo(u, now);
		u->s.data[PORTC] = v;
	}
	return true;
}

#define AVR_NAME(x) uzeboxCpu##x
// The kernel's loops look at EECR while they wait
#define AVR_READ_FAST(at) ((at) == EECR)
#define AVR_READ_FAST_VALUE(m, c) eepromStatus(&(m)->s.rom, (m)->s.data[EECR], (c)->cycles)
#define AVR_OUT_FAST(m, c, at, v) outFast(m, (c)->cycles, at, v)
#define AVR_MACHINE struct Uzebox
#define AVR_CPU(m) ((m)->s.cpu)
#define AVR_DATA(m) ((m)->s.data)
#define AVR_DATA_END UZEBOX_DATA
#define AVR_FLASH(m) ((m)->flash)
#define AVR_CODE(m) ((m)->code)
#define AVR_FLASH_MASK 0xFFFF
#define AVR_IO_READ(m, at) ioRead(m, at)
#define AVR_IO_WRITE(m, at, v) ioWrite(m, at, v)
#define AVR_IO_BIT(m, at, b, s) ioBit(m, at, b, s)
#define AVR_TAKEN(m, vector) taken(m, vector)
#define AVR_SLEEP(m) ((m)->s.data[SMCR] & 1)
#define AVR_WDR(m) do { watchdogRestart(m); schedule(m); } while (0)
#define AVR_SPM(m) ((void) 0)
#include "avr/avr.inc"

// ----

static void chipReset(struct Uzebox* u, uint8_t cause) {
	struct UzeboxState* const s = &u->s;
	uint64_t const now = s->cpu.cycles;
	soundTo(u, now);
	showTo(u, now);
	memset(s->data + 0x20, 0, 0xE0);
	s->data[MCUSR] = cause;
	memset(s->timers, 0, sizeof(s->timers));
	for (unsigned i = 0; i < UZEBOX_TIMERS; i++) {
		s->timers[i].at = s->timers[i].origin = now;
		s->timers[i].top = s->timers[i].most = i == UZEBOX_T1 ? 0xFFFF : 0xFF;
		s->timers[i].numerator = 1;
	}
	s->temp = 0;
	s->rom = (struct Eeprom) { 0, 0 };
	usartReset(&u->serial);
	s->data[UCSR0C] = 6;
	if (u->net) {
		espResetLine(&u->wifi, u->net, false, now);
	}
	s->spiDone = 0;
	s->spiIn = 0;
	spiRamSelect(&s->ram, false);
	sdSelect(&s->card, false);
	s->adcDone = s->watchdogAt = NEVER;
	s->spiFlagRead = false;
	s->cpu = (struct Avr) { .cycles = now, .sp = UZEBOX_DATA - 1 };
	schedule(u);
}

void uzeboxInit(struct Uzebox* u, const uint8_t* flash) {
	avrMakeOps();
	memset(u, 0, sizeof(*u));
	u->flash = flash;
	avrDecode(u->code, flash, AVR_FLASH_MASK);
	memset(u->s.eeprom, 0xFF, sizeof(u->s.eeprom));
	u->s.noise = 0x2545F491;
	spiRamReset(&u->s.ram);
	sdPowerUp(&u->s.card);
	u->s.sampleEnd = UZEBOX_LINE;
	chipReset(u, 1);
}

void uzeboxCard(struct Uzebox* u, const uint8_t* bytes, size_t size, uint32_t sectors) {
	sdImageMake(&u->cardImage, bytes, size, sectors);
}

_Static_assert(offsetof(struct UzeboxState, cardChanged) == offsetof(struct UzeboxState, eeprom) + UZEBOX_EEPROM, "one save");

size_t uzeboxStateSize(const struct Uzebox* u) {
	return u->cardImage.sectors ? sizeof(u->s) : offsetof(struct UzeboxState, cardChanged);
}

size_t uzeboxSaveSize(const struct Uzebox* u) {
	return UZEBOX_EEPROM + (u->cardImage.sectors ? sizeof(u->s.cardChanged) : 0);
}

void uzeboxPlugMouse(struct Uzebox* u, unsigned port, bool mouse) {
	if (mouse != u->moused[port]) {
		u->moused[port] = mouse;
		memset(&u->mice[port], 0, sizeof(u->mice[port]));
	}
}

void uzeboxPlugKeyboard(struct Uzebox* u, bool keyboard) {
	if (keyboard != u->keyed) {
		u->keyed = keyboard;
		memset(&u->keyboard, 0, sizeof(u->keyboard));
	}
}

void uzeboxPlugWifi(struct Uzebox* u, const struct EspNet* net) {
	if (net && !u->net) {
		espStart(&u->wifi, u->s.cpu.cycles);
	} else if (!net && u->net) {
		memset(&u->wifi, 0, sizeof(u->wifi));
	}
	u->net = net;
}

void uzeboxReset(struct Uzebox* u) {
	chipReset(u, 2);
}

void uzeboxRun(struct Uzebox* u, const uint16_t pads[2]) {
	struct UzeboxState* const s = &u->s;
	uint64_t const last = s->frameStart + UZEBOX_FRAME_MOST;
	if (!u->midFrame) {
		u->samples = 0;
		u->frameDone = false;
		s->buttons[0] = pads[0];
		s->buttons[1] = pads[1];
		if (u->net) {
			espLook(&u->wifi, s->cpu.cycles);
		}
	}
	u->midFrame = false;
	schedule(u);
	while (!u->frameDone && s->cpu.cycles < last) {
		if (u->debug) {
			if (avrDebugStops(u->debug, &s->cpu, s->data, u->code, AVR_FLASH_MASK)) {
				u->midFrame = true;
				return;
			}
			s->cpu.until = s->cpu.asleep ? s->cpu.until : s->cpu.cycles + 1;
		}
		uzeboxCpuRun(u);
		for (unsigned i = 0; i < UZEBOX_TIMERS; i++) {
			catchUp(u, i);
		}
		if (s->adcDone <= s->cpu.cycles) {
			adcFinish(u);
		}
		if (s->watchdogAt <= s->cpu.cycles) {
			if (s->data[WDTCSR] & 0x40) {
				s->data[WDTCSR] |= 0x80;
				watchdogRestart(u);
			} else {
				chipReset(u, 8);
			}
		}
		schedule(u);
	}
	soundTo(u, s->cpu.cycles);
	s->frameStart = s->cpu.cycles;
	// As a load leaves it, so a state is the same bytes whether or not one was loaded: netplay compares them
	u->frameDone = false;
	schedule(u);
}

void uzeboxLoaded(struct Uzebox* u) {
	struct UzeboxState* const s = &u->s;
	avrLoaded(&s->cpu);
	snesMouseLoaded(&u->mice[0]);
	snesMouseLoaded(&u->mice[1]);
	uzeKeyboardLoaded(&u->keyboard);
	usartLoaded(&u->serial);
	espLoaded(&u->wifi);
	if (!u->net) {
		memset(&u->wifi, 0, sizeof(u->wifi));
	} else if (!u->wifi.baudDefault) {
		espStart(&u->wifi, s->cpu.cycles);
	}
	uint64_t const now = s->cpu.cycles;
	u->midFrame = false;
	s->frameStart = now;
	s->soundTo = now;
	if (s->sampleEnd < now * 3 || s->sampleEnd - now * 3 > UZEBOX_LINE) {
		s->sampleEnd = now * 3 + UZEBOX_LINE;
	}
	s->shown = s->shown > now ? now : s->shown;
	s->line = s->line > now ? now : s->line;
	s->vertical = s->vertical > s->line ? s->line : s->vertical;
	s->syncFell = s->syncFell > now ? now : s->syncFell;
	s->noise = s->noise ? s->noise : 1;
	for (unsigned i = 0; i < UZEBOX_TIMERS; i++) {
		timerLoaded(&s->timers[i], now, i == UZEBOX_T1 ? 0xFFFF : 0xFF, 1, 1024);
	}
	loadedBool(&s->spiFlagRead);
	loadedBool(&s->broad);
	loadedBool(&s->ram.selected);
	sdLoaded(&s->card);
	s->soundSum = loadedWithin(s->soundSum, 1 << 24);
	s->soundLevel = loadedWithin(s->soundLevel, 1 << 24);
	u->frameDone = false;
	schedule(u);
}
