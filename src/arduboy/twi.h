/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef ARDUBOY_TWI_H
#define ARDUBOY_TWI_H

// The ATmega32U4's two-wire (I2C) interface when a second Arduboy is on the bus: data sheet, section 20. A byte goes
// as a whole, at the time its ninth bit ends. Each side does what its status codes say, tables 20-1 to 20-5; and
// when both start at once, both are masters until one sends a 1 where the other sends a 0 and loses the bus (20.4, 20.8).

#include <stdbool.h>
#include <stdint.h>

// Saved as it stands, so no padding
struct Twi {
	uint64_t done;     // the cycle at which what it does ends; UINT64_MAX while there's nothing, or it waits for the bus
	uint8_t doing;     // enum TwiDoing
	uint8_t role;      // enum TwiRole
	uint8_t holds;     // the bus is this one's; both's while they arbitrate
	uint8_t general;   // called by the general address
	uint8_t spare[4];
};

enum TwiDoing { TWI_NOTHING, TWI_START, TWI_ADDRESS, TWI_SEND, TWI_RECEIVE, TWI_STOP };
enum TwiRole { TWI_NONE, TWI_MASTER_SENDS, TWI_MASTER_RECEIVES, TWI_SLAVE_RECEIVES, TWI_SLAVE_SENDS };

// One side of the bus: its interface and its registers, from TWBR on (TWBR, TWSR, TWAR, TWDR, TWCR, TWAMR)
struct TwiSide {
	struct Twi* twi;
	uint8_t* r;
};
enum { TWI_TWBR, TWI_TWSR, TWI_TWAR, TWI_TWDR, TWI_TWCR, TWI_TWAMR };

void twiReset(struct Twi* t);
// TWCR is written
void twiControl(struct TwiSide me, struct TwiSide other, uint8_t v, uint64_t now);
// What was under way ends (done has come)
void twiFinish(struct TwiSide me, struct TwiSide other);
void twiLoaded(struct Twi* t, uint64_t now);

#endif
