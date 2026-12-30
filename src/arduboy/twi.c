/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "arduboy/twi.h"

#include <string.h>

#define NEVER UINT64_MAX

enum { INT = 0x80, EA = 0x40, STA = 0x20, STO = 0x10, EN = 0x04 };

void twiReset(struct Twi* t) {
	*t = (struct Twi) { .done = NEVER };
}

// A clock of the bus, in the chip's
static unsigned bitTime(const uint8_t* r) {
	return 16 + (2u * r[TWI_TWBR] << 2 * (r[TWI_TWSR] & 3));
}

static void status(struct TwiSide s, uint8_t code, bool flag) {
	s.r[TWI_TWSR] = (uint8_t) (code | (s.r[TWI_TWSR] & 3));
	s.r[TWI_TWCR] |= flag ? INT : 0;
}

static void freeBus(struct TwiSide me, struct TwiSide other, uint64_t now) {
	if (!me.twi->holds) {
		return;
	}
	me.twi->holds = 0;
	if (other.twi->role == TWI_SLAVE_RECEIVES) {
		status(other, 0xA0, true);
	}
	other.twi->role = TWI_NONE;
	// It may have waited for this
	if (other.twi->doing == TWI_START && other.twi->done == NEVER) {
		other.twi->holds = 1;
		other.twi->done = now + bitTime(other.r);
	}
}

static void start(struct TwiSide me, struct TwiSide other, uint64_t now) {
	struct Twi* const t = me.twi;
	t->doing = TWI_START;
	// Taken when nobody has it: held from the start's beginning
	if (other.twi->holds) {
		t->done = NEVER;
		return;
	}
	t->done = now + bitTime(me.r);
	if (!t->holds) {
		t->holds = 1;
		t->role = TWI_NONE;
	}
}

void twiControl(struct TwiSide me, struct TwiSide other, uint8_t v, uint64_t now) {
	struct Twi* const t = me.twi;
	uint8_t const flag = me.r[TWI_TWCR] & INT & ~v;
	me.r[TWI_TWCR] = (uint8_t) ((v & 0x75) | flag | (t->doing == TWI_STOP ? STO : 0));
	if (!(v & EN)) {
		freeBus(me, other, now);
		if (t->role == TWI_SLAVE_RECEIVES || t->role == TWI_SLAVE_SENDS || t->doing) {
			t->role = TWI_NONE;
		}
		t->doing = TWI_NOTHING;
		t->done = NEVER;
		status(me, 0xF8, false);
		return;
	}
	if (flag || t->doing) {
		return;
	}
	uint8_t const was = me.r[TWI_TWSR] & 0xF8;
	if (v & STO && t->holds) {
		t->doing = TWI_STOP;
		t->done = now + bitTime(me.r);
		return;
	}
	if (v & STO) {
		// A slave's way out of an error
		me.r[TWI_TWCR] &= (uint8_t) ~STO;
		t->role = TWI_NONE;
		status(me, 0xF8, false);
	}
	if (v & STA && t->role != TWI_SLAVE_RECEIVES && t->role != TWI_SLAVE_SENDS) {
		start(me, other, now);
		return;
	}
	if (!t->holds) {
		// A slave only lets the other go on, by its flag being clear
		status(me, 0xF8, false);
		return;
	}
	t->doing = was == 0x08 || was == 0x10 ? TWI_ADDRESS : t->role == TWI_MASTER_RECEIVES ? TWI_RECEIVE : TWI_SEND;
	t->done = now + 9 * bitTime(me.r);
	status(me, 0xF8, false);
}

static bool listens(struct TwiSide s, uint8_t called) {
	bool const mine = !((s.r[TWI_TWAR] ^ called) & 0xFE & ~s.r[TWI_TWAMR]), all = !called && s.r[TWI_TWAR] & 1;
	return s.r[TWI_TWCR] & EN && s.r[TWI_TWCR] & EA && s.twi->role == TWI_NONE && (mine || all);
}

void twiFinish(struct TwiSide me, struct TwiSide other) {
	struct Twi* const t = me.twi;
	struct Twi* const o = other.twi;
	bool const answering = o->role == TWI_SLAVE_RECEIVES || o->role == TWI_SLAVE_SENDS;
	// A slave holds the clock low until its program has seen to the byte before; so does one whose last call isn't seen to.
	// Nothing goes over the bus meanwhile, a stop neither
	if (other.r[TWI_TWCR] & INT && other.r[TWI_TWCR] & EN && (answering || t->doing == TWI_ADDRESS)) {
		t->done += 16;
		return;
	}
	uint8_t const doing = t->doing;
	uint64_t const now = t->done;
	bool const acks = other.r[TWI_TWCR] & EA;
	t->doing = TWI_NOTHING;
	t->done = NEVER;
	switch (doing) {
	case TWI_STOP:
		me.r[TWI_TWCR] &= (uint8_t) ~STO;
		freeBus(me, other, now);
		t->role = TWI_NONE;
		status(me, 0xF8, false);
		if (me.r[TWI_TWCR] & STA) {
			start(me, other, now);
		}
		break;
	case TWI_START: {
		bool const again = t->role != TWI_NONE;
		if (o->role == TWI_SLAVE_RECEIVES) {
			status(other, 0xA0, true);
		}
		o->role = TWI_NONE;
		t->role = TWI_NONE;
		status(me, again ? 0x10 : 0x08, true);
		break;
	}
	case TWI_ADDRESS: {
		uint8_t const called = me.r[TWI_TWDR];
		bool const reads = called & 1, heard = listens(other, called);
		t->role = reads ? TWI_MASTER_RECEIVES : TWI_MASTER_SENDS;
		if (heard) {
			o->general = !called;
			o->role = reads ? TWI_SLAVE_SENDS : TWI_SLAVE_RECEIVES;
			status(other, reads ? 0xA8 : called ? 0x60 : 0x70, true);
		}
		status(me, reads ? (heard ? 0x40 : 0x48) : heard ? 0x18 : 0x20, true);
		break;
	}
	case TWI_SEND: {
		bool const heard = o->role == TWI_SLAVE_RECEIVES;
		if (heard) {
			other.r[TWI_TWDR] = me.r[TWI_TWDR];
			status(other, (uint8_t) ((acks ? 0x80 : 0x88) + (o->general ? 0x10 : 0)), true);
			o->role = acks ? o->role : TWI_NONE;
		}
		status(me, heard && acks ? 0x28 : 0x30, true);
		break;
	}
	case TWI_RECEIVE: {
		bool const more = me.r[TWI_TWCR] & EA;
		me.r[TWI_TWDR] = o->role == TWI_SLAVE_SENDS ? other.r[TWI_TWDR] : 0xFF;
		if (o->role == TWI_SLAVE_SENDS) {
			// C8: the master wants more, but this was said to be the last
			status(other, !more ? 0xC0 : acks ? 0xB8 : 0xC8, true);
			o->role = more && acks ? o->role : TWI_NONE;
		}
		status(me, more ? 0x50 : 0x58, true);
		break;
	}
	default:
		break;
	}
}

void twiLoaded(struct Twi* t, uint64_t now) {
	t->doing = t->doing > TWI_STOP ? TWI_NOTHING : t->doing;
	t->role = t->role > TWI_SLAVE_SENDS ? TWI_NONE : t->role;
	t->holds &= 1;
	t->general &= 1;
	memset(t->spare, 0, sizeof(t->spare));
	// The slowest byte: 9 bits of 16 + 2 * 255 * 64
	if (!t->doing) {
		t->done = NEVER;
	} else if (t->done != NEVER && (t->done > now + 300000 || t->done < now)) {
		t->done = now;
	}
}
