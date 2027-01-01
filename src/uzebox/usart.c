/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "uzebox/usart.h"

#include <string.h>

enum { A, B, C, UBRRL = 4, UBRRH = 5 };

void usartReset(struct Usart* s) {
	memset(s, 0, sizeof(*s));
	s->done = UINT64_MAX;
}

unsigned usartBit(const uint8_t* d) {
	return ((d[UBRRL] | (d[UBRRH] & 15u) << 8) + 1) * (d[A] & 2 ? 8 : 16);
}

// Start, data, parity and stop bits
static unsigned frame(const uint8_t* d) {
	return 1 + (d[B] & 4 ? 9 : 5 + (d[C] >> 1 & 3)) + (d[C] & 0x20 ? 1 : 0) + (d[C] & 8 ? 2 : 1);
}

uint8_t usartStatus(const struct Usart* s, uint8_t control) {
	return (uint8_t) ((control & 3) | (s->count ? 0x80 : 0) | (s->sent ? 0x40 : 0) | (s->full ? 0 : 0x20) |
		(s->count && s->framing & 1 ? 0x10 : 0) | (s->overrun ? 8 : 0));
}

uint8_t usartRead(struct Usart* s) {
	uint8_t const v = s->received[0];
	if (s->count) {
		// The one in the shift register moves into the buffer, which ends an overrun
		s->overrun = s->count == 3 ? 0 : s->overrun;
		s->count--;
		s->received[0] = s->received[1];
		s->received[1] = s->received[2];
		s->framing >>= 1;
	}
	return v;
}

void usartWrite(struct Usart* s, const uint8_t* d, uint8_t v, uint64_t now) {
	if (!(d[B] & 8) || s->full) {
		return;
	}
	if (s->done == UINT64_MAX) {
		s->shifting = v;
		s->done = now + (uint64_t) frame(d) * usartBit(d);
	} else {
		s->waiting = v;
		s->full = 1;
	}
}

uint8_t usartShifted(struct Usart* s, const uint8_t* d) {
	uint8_t const v = s->shifting;
	if (s->full) {
		s->shifting = s->waiting;
		s->full = 0;
		s->done += (uint64_t) frame(d) * usartBit(d);
	} else {
		s->sent = 1;
		s->done = UINT64_MAX;
	}
	return v;
}

uint8_t usartSampled(uint8_t v, unsigned sentBit, unsigned ownBit, bool* stop) {
	// The start bit, the data and a line that is high again
	uint32_t const wave = (uint32_t) v << 1 | ~0u << 9;
	uint8_t out = 0;
	for (unsigned i = 0; i < 9; i++) {
		uint64_t const at = (uint64_t) ownBit * (2 * i + 3) / (2 * (uint64_t) sentBit);
		bool const high = wave >> (at > 31 ? 31 : at) & 1;
		if (i == 8) {
			*stop = high;
		} else {
			out = (uint8_t) (out | high << i);
		}
	}
	return out;
}

void usartReceive(struct Usart* s, const uint8_t* d, uint8_t v, unsigned bit) {
	if (!(d[B] & 0x10)) {
		return;
	}
	if (s->count == 3) {
		s->overrun = 1;
		return;
	}
	bool stop;
	s->received[s->count] = usartSampled(v, bit, usartBit(d), &stop);
	s->framing = (uint8_t) ((s->framing & ~(1 << s->count)) | !stop << s->count);
	s->count++;
}

void usartLoaded(struct Usart* s) {
	s->full = s->full != 0;
	s->sent = s->sent != 0;
	s->overrun = s->overrun != 0;
	s->framing &= 7;
	s->count = s->count > 3 ? 3 : s->count;
	// 0 in the states from before it was here
	if (!s->done || s->done == UINT64_MAX) {
		s->done = UINT64_MAX;
		s->full = 0;
	}
}
