/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef AVR_TIMER_H
#define AVR_TIMER_H

#include <stdbool.h>
#include <stdint.h>

// A megaAVR's timer/counter, 8 or 16 bits or the ATmega32U4's fast timer 4: counted up to a cycle when
// someone looks, not each cycle. What is counted against (TOP, the compare values) sets the events
// between, which are taken in order. As the data sheets have it, a flag rises on the timer's clock
// after the match.

enum { TIMER_OVERFLOW = 1, TIMER_A = 2, TIMER_B = 4, TIMER_C = 8, TIMER_CAPTURE = 32 };

enum TimerSlope {
	TIMER_WRAP,    // up to top, then 0 (normal and CTC)
	TIMER_FAST,    // the same, with PWM's buffers and overflow at top
	TIMER_PHASE,   // up and down, buffers taken at the top
	TIMER_PHASE_FREQUENCY,  // up and down, buffers taken at the bottom
};

// What a pin does at a match and at the end of the slope
enum TimerPin { PIN_OFF, PIN_TOGGLE, PIN_CLEAR, PIN_SET };

struct Timer {
	uint64_t at;      // counted up to this cycle
	uint64_t origin;  // the cycle the prescaler last started from
	uint32_t numerator, divider;  // ticks are cycles * numerator / divider; divider 0 is stopped
	uint16_t count, most, top;    // most is the counter's largest
	uint16_t compare[3], buffer[3], capture;
	uint8_t slope;
	uint8_t flags, mask;  // TIMER_OVERFLOW and the rest
	uint8_t pin;          // channel A's pin (enum TimerPin)
	bool level;           // and its state
	bool down;
	bool blocked;         // the count was just written: no match until it moves
	bool topIsCapture;
	bool topIsA;          // top follows compare[0]
	bool topOverflows;    // the end of every slope is an overflow (timer 4), not only the largest count
};

// Told when channel A's pin changes, at that cycle
typedef void (*TimerEdge)(void* user, uint64_t cycle, bool level);

void timerCatchUp(struct Timer* t, uint64_t now, TimerEdge edge, void* user);
// The first cycle at which an enabled flag may rise, UINT64_MAX for none. Never late.
uint64_t timerNext(const struct Timer* t);
// Sets a compare value: at once, or from the slope's next turn when it does PWM.
void timerCompare(struct Timer* t, unsigned channel, uint16_t value);
// Writes the count, in cycle now: edge and user are as for timerCatchUp.
void timerCount(struct Timer* t, uint16_t value, uint64_t now, TimerEdge edge, void* user);
// After slope, top or how it is found changed
void timerModeSet(struct Timer* t);

// A loaded state's fields brought into range: the counter's largest value, and the most its numerator and
// divider can be
void timerLoaded(struct Timer* t, uint64_t now, uint16_t most, uint32_t numerator, uint32_t divider);

// The usual timers' registers. The clock each of CS2 to CS0 picks: 0 is stopped (or an outside clock).
extern const uint16_t timerPrescale[8];
// An 8-bit timer's mode and clock, from its TCCRA and TCCRB
void timerByteMode(struct Timer* t, uint8_t ra, uint8_t rb, const uint16_t prescale[8]);
// A 16-bit timer's
void timerWordMode(struct Timer* t, uint8_t ra, uint8_t rb);
// A 16-bit timer's TCNT, ICR and OCR bytes, reg counted from TCCRA (4 to 13). temp is the byte that
// makes an access whole.
void timerWordWrite(struct Timer* t, uint8_t* temp, unsigned reg, uint8_t v, uint64_t now, TimerEdge edge, void* user);
uint8_t timerWordRead(const struct Timer* t, uint8_t* temp, unsigned reg);

#endif
