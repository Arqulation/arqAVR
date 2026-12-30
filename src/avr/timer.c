/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "avr/timer.h"
#include "avr/loaded.h"

static uint64_t ticksAt(const struct Timer* t, uint64_t cycle) {
	return (cycle - t->origin) * t->numerator / t->divider;
}

// The first cycle by which that many ticks have come
static uint64_t cycleOf(const struct Timer* t, uint64_t tick) {
	return t->origin + (tick * t->divider + t->numerator - 1) / t->numerator;
}

static void takeBuffers(struct Timer* t) {
	for (unsigned i = 0; i < 3; i++) {
		t->compare[i] = t->buffer[i];
	}
	if (t->topIsA) {
		t->top = t->compare[0];
	}
}

static void setPin(struct Timer* t, bool level, uint64_t cycle, TimerEdge edge, void* user) {
	if (t->level != level) {
		t->level = level;
		if (edge) {
			edge(user, cycle, level);
		}
	}
}

// The count leaves value: the matches there. The pin as each slope has it.
static void matches(struct Timer* t, uint16_t value, uint64_t cycle, TimerEdge edge, void* user) {
	if (t->blocked) {
		return;
	}
	for (unsigned i = 0; i < 3; i++) {
		if (t->compare[i] == value) {
			t->flags |= (uint8_t) (TIMER_A << i);
		}
	}
	if (t->compare[0] == value && t->pin != PIN_OFF) {
		bool const set = t->pin == PIN_SET;
		// Counting down, PWM's match does the opposite
		setPin(t, t->pin == PIN_TOGGLE ? !t->level : t->down ? !set : set, cycle, edge, user);
	}
}

void timerCatchUp(struct Timer* t, uint64_t now, TimerEdge edge, void* user) {
	if (now <= t->at) {
		return;
	}
	if (!t->divider) {
		t->at = now;
		return;
	}
	uint64_t tick = ticksAt(t, t->at);
	uint64_t left = ticksAt(t, now) - tick;
	t->at = now;
	unsigned wraps = 0;
	while (left) {
		uint16_t const count = t->count;
		if (wraps == 2 && (!edge || t->pin == PIN_OFF)) {
			// A whole period has gone by with these compares, so every flag it sets is set, and each further
			// one changes nothing but a pin that toggles. (A clock output wraps as often as every tick.)
			uint64_t const period = t->top + 1u, periods = left / period;
			if (t->pin == PIN_TOGGLE && t->compare[0] <= t->top) {
				t->level ^= periods & 1;
			}
			tick += periods * period;
			left -= periods * period;
			wraps++;
			continue;
		}
		// How far to the next value where something happens
		unsigned reach;
		if (t->down) {
			reach = count;
			for (unsigned i = 0; i < 3; i++) {
				if (t->compare[i] <= count && (unsigned) (count - t->compare[i]) < reach) {
					reach = count - t->compare[i];
				}
			}
		} else {
			reach = (count <= t->top ? t->top : t->most) - count;
			for (unsigned i = 0; i < 3; i++) {
				if (t->compare[i] >= count && (unsigned) (t->compare[i] - count) < reach) {
					reach = t->compare[i] - count;
				}
			}
		}
		if (left <= reach) {
			t->count = (uint16_t) (t->down ? count - left : count + left);
			t->blocked = false;
			return;
		}
		if (reach) {
			t->blocked = false;
		}
		tick += reach + 1;
		left -= reach + 1;
		uint16_t const value = (uint16_t) (t->down ? count - reach : count + reach);
		uint64_t const cycle = cycleOf(t, tick);
		matches(t, value, cycle, edge, user);
		t->blocked = false;
		if (t->slope <= TIMER_FAST) {
			bool const end = value == t->top;
			if (!end && value != t->most) {
				t->count = (uint16_t) (value + 1);
				continue;
			}
			t->count = 0;
			wraps++;
			if (end && t->topIsCapture) {
				t->flags |= TIMER_CAPTURE;
			}
			if (t->slope == TIMER_FAST) {
				t->flags |= TIMER_OVERFLOW;
				takeBuffers(t);
				if (t->pin >= PIN_CLEAR) {
					setPin(t, t->pin == PIN_CLEAR, cycle, edge, user);
				}
			} else if (value == t->most || t->topOverflows) {
				t->flags |= TIMER_OVERFLOW;
			}
		} else if (t->down) {
			if (value) {
				t->count = (uint16_t) (value - 1);
				continue;
			}
			t->flags |= TIMER_OVERFLOW;
			t->down = false;
			if (t->slope == TIMER_PHASE_FREQUENCY) {
				takeBuffers(t);
			}
			t->count = t->top ? 1 : 0;
		} else if (value >= t->top) {
			if (t->topIsCapture) {
				t->flags |= TIMER_CAPTURE;
			}
			t->down = true;
			if (t->slope == TIMER_PHASE) {
				takeBuffers(t);
			}
			t->count = (uint16_t) (value ? value - 1 : 0);
		} else {
			t->count = (uint16_t) (value + 1);
		}
	}
}

// Ticks until the count leaves value
static uint64_t ticksTo(const struct Timer* t, uint16_t value) {
	uint32_t const count = t->count, top = t->top;
	if (t->slope <= TIMER_FAST) {
		uint32_t const end = count <= top ? top : t->most;
		return value >= count && value <= end ? value - count + 1u : end - count + 1u;  // else after it wraps
	}
	if (t->down) {
		return value <= count ? count - value + 1u : count + 1u;
	}
	return value >= count && value <= top ? value - count + 1u : count < top ? top - count + 1u : 1u;
}

uint64_t timerNext(const struct Timer* t) {
	uint8_t const wanted = t->mask & (uint8_t) ~t->flags;
	if (!t->divider || !wanted) {
		return UINT64_MAX;
	}
	uint64_t least = UINT64_MAX;
	for (unsigned i = 0; i < 3; i++) {
		if (wanted & TIMER_A << i) {
			uint64_t const n = ticksTo(t, t->compare[i]);
			least = n < least ? n : least;
		}
	}
	if (wanted & (TIMER_OVERFLOW | TIMER_CAPTURE)) {
		uint64_t const n = ticksTo(t, t->slope <= TIMER_FAST ? (t->count <= t->top ? t->top : t->most) : t->down ? 0 : t->top);
		least = n < least ? n : least;
	}
	return least == UINT64_MAX ? least : cycleOf(t, ticksAt(t, t->at) + least);
}

void timerCompare(struct Timer* t, unsigned channel, uint16_t value) {
	t->buffer[channel] = value;
	if (t->slope == TIMER_WRAP) {
		t->compare[channel] = value;
		if (!channel && t->topIsA) {
			t->top = value;
		}
	}
}

void timerCount(struct Timer* t, uint16_t value, uint64_t now, TimerEdge edge, void* user) {
	// "A CPU write overrides (has priority over) all counter clear or count operations": the count due as this
	// cycle ends doesn't happen, so the next one reads value
	timerCatchUp(t, now + 1, edge, user);
	t->count = value & t->most;
	t->blocked = true;
}

void timerModeSet(struct Timer* t) {
	if (t->slope == TIMER_WRAP) {
		takeBuffers(t);
	}
	if (t->slope <= TIMER_FAST) {
		t->down = false;
	}
	if (t->topIsA) {
		t->top = t->compare[0];
	}
}

void timerLoaded(struct Timer* t, uint64_t now, uint16_t most, uint32_t numerator, uint32_t divider) {
	loadedBool(&t->level);
	loadedBool(&t->down);
	loadedBool(&t->blocked);
	loadedBool(&t->topIsCapture);
	loadedBool(&t->topIsA);
	loadedBool(&t->topOverflows);
	t->most = most;
	t->count &= most;
	t->top &= most;
	t->slope &= 3;
	t->pin &= 3;
	t->numerator = t->numerator && t->numerator <= numerator ? t->numerator : 1;
	t->divider = t->divider <= divider ? t->divider : 0;
	// They are caught up once a frame at least; far behind, one would take hours to
	t->at = t->at > now || now - t->at > 1 << 21 ? now : t->at;
	t->origin = t->origin > t->at ? t->at : t->origin;
}

const uint16_t timerPrescale[8] = { 0, 1, 8, 64, 256, 1024, 0, 0 };

void timerByteMode(struct Timer* t, uint8_t ra, uint8_t rb, const uint16_t prescale[8]) {
	unsigned const mode = (ra & 3) | (rb >> 1 & 4);
	t->slope = mode == 1 || mode == 5 ? TIMER_PHASE : mode == 3 || mode == 7 ? TIMER_FAST : TIMER_WRAP;
	t->topIsA = mode == 2 || mode == 5 || mode == 7;
	t->top = 0xFF;
	t->numerator = 1;
	t->divider = prescale[rb & 7];
	timerModeSet(t);
}

void timerWordMode(struct Timer* t, uint8_t ra, uint8_t rb) {
	unsigned const mode = (ra & 3) | (rb >> 1 & 12);
	static const uint8_t slopes[16] = { TIMER_WRAP, TIMER_PHASE, TIMER_PHASE, TIMER_PHASE, TIMER_WRAP, TIMER_FAST, TIMER_FAST, TIMER_FAST,
		TIMER_PHASE_FREQUENCY, TIMER_PHASE_FREQUENCY, TIMER_PHASE, TIMER_PHASE, TIMER_WRAP, TIMER_WRAP, TIMER_FAST, TIMER_FAST };
	// 0 for ICR, 1 for OCRA
	static const uint16_t tops[16] = { 0xFFFF, 0xFF, 0x1FF, 0x3FF, 1, 0xFF, 0x1FF, 0x3FF, 0, 1, 0, 1, 0, 0xFFFF, 0, 1 };
	t->slope = slopes[mode];
	t->topIsA = tops[mode] == 1;
	t->topIsCapture = tops[mode] == 0;
	t->top = tops[mode] ? tops[mode] : t->capture;
	t->numerator = 1;
	t->divider = timerPrescale[rb & 7];
	unsigned const com = ra >> 6;
	// In PWM, toggling is only for the modes whose top is OCRA
	t->pin = (uint8_t) (com == 1 && t->slope != TIMER_WRAP && !t->topIsA ? PIN_OFF : com);
	timerModeSet(t);
}

void timerWordWrite(struct Timer* t, uint8_t* temp, unsigned reg, uint8_t v, uint64_t now, TimerEdge edge, void* user) {
	if (reg & 1) {
		*temp = v;
		return;
	}
	uint16_t const word = (uint16_t) (*temp << 8 | v);
	if (reg == 4) {
		timerCount(t, word, now, edge, user);
	} else if (reg == 6) {
		t->capture = word;
		if (t->topIsCapture) {
			t->top = word;
		}
	} else {
		timerCompare(t, (reg - 8) / 2, word);
	}
}

uint8_t timerWordRead(const struct Timer* t, uint8_t* temp, unsigned reg) {
	if (reg >= 8) {
		// The compare registers are read as they are, without the temporary byte
		uint16_t const word = t->buffer[(reg - 8) / 2];
		return (uint8_t) (reg & 1 ? word >> 8 : word);
	}
	if (reg & 1) {
		return *temp;
	}
	uint16_t const word = reg == 4 ? t->count : t->capture;
	*temp = (uint8_t) (word >> 8);
	return (uint8_t) word;
}
