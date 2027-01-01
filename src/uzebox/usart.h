/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef UZEBOX_USART_H
#define UZEBOX_USART_H

// The ATmega644's USART0 (data sheet, section 17), asynchronous. Its receiver's samples are worked out from both
// ends' speeds, so a byte sent at the wrong one arrives as the noise it would be.

#include <stdbool.h>
#include <stdint.h>

// Saved as it stands, so no padding
struct Usart {
	uint64_t done;       // the cycle the frame being sent ends, or UINT64_MAX
	uint8_t shifting, waiting;
	uint8_t full;        // whether one waits
	uint8_t sent;        // TXC
	uint8_t received[3]; // two in the buffer and one in the shift register
	uint8_t framing;     // FE, a bit for each of them
	uint8_t count;
	uint8_t overrun;
	uint8_t rest[6];
};

void usartReset(struct Usart* s);
// A bit's length in cycles, by the registers from UCSR0A on
unsigned usartBit(const uint8_t* d);
// UCSR0A's value
uint8_t usartStatus(const struct Usart* s, uint8_t control);
uint8_t usartRead(struct Usart* s);
void usartWrite(struct Usart* s, const uint8_t* d, uint8_t v, uint64_t now);
// The frame being sent has ended: returns its byte and begins the next
uint8_t usartShifted(struct Usart* s, const uint8_t* d);
// A byte has come in, sent with bits of that length
void usartReceive(struct Usart* s, const uint8_t* d, uint8_t v, unsigned bit);
// What a receiver whose bits are that long takes the byte for, and whether it finds a stop bit
uint8_t usartSampled(uint8_t v, unsigned sentBit, unsigned ownBit, bool* stop);
void usartLoaded(struct Usart* s);

#endif
