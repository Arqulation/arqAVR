/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef UZEBOX_ESP8266_H
#define UZEBOX_ESP8266_H

// The Uzebox's Wi-Fi adapter: an ESP8266 on USART0, its reset at PD3, with the AT firmware of Espressif's
// "ESP8266 Non-OS AT Instruction Set" 3.0.4. It is on a network from the start, and any other it is told to join is
// that one again. It has TCP connections out, one or five; UDP, SSL and being a server are refused.
//
// The network goes on while a machine is put back to an earlier state, by rewinding or run-ahead. So the state has how
// far along each connection's two streams it is, and the other side keeps what went by: see struct EspNet.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define ESP_LINKS 5
#define ESP_SEND 2048
#define ESP_LINE 256
#define ESP_OUT 1024

enum EspLinkState { ESP_NONE, ESP_CONNECTING, ESP_OPEN, ESP_FAILED, ESP_NO_NAME };

// The network, as the module has it. A connection is known by the cycle it was asked for; asking again for one that is
// there goes on with it.
struct EspNet {
	void (*open)(unsigned link, uint64_t id, const char* host, unsigned port);
	enum EspLinkState (*state)(unsigned link, uint64_t id);
	// How many bytes there are from that place in what came; -1 when that is its end and the other side closed
	int (*ready)(unsigned link, uint64_t id, uint32_t at);
	uint8_t (*byte)(unsigned link, uint64_t id, uint32_t at);
	// Bytes for that place in what goes; those already sent aren't sent again
	bool (*send)(unsigned link, uint64_t id, uint32_t at, const uint8_t* bytes, unsigned count);
	void (*close)(unsigned link, uint64_t id);
};

struct EspLink {
	uint64_t id;
	uint32_t in, out;    // bytes of each stream so far
	uint8_t state;       // an EspLinkState
	uint8_t rest[7];
};

// Saved as it stands, so no padding
struct Esp8266 {
	uint64_t next;       // the cycle something happens by itself, or UINT64_MAX
	uint64_t outDone;    // the byte being sent ends
	uint64_t readyAt;    // started, joined and has its address: the cycles of each, or UINT64_MAX
	uint64_t joinedAt, addressAt;
	uint64_t answerAt;   // the command given is answered
	uint64_t packetAt;   // passthrough's packet goes
	uint64_t retryAt;    // and its lost connection is asked for again
	uint32_t baud, baudNext, baudDefault;  // the next is taken once the answer has gone; 0 for none
	uint16_t lineLength, sendLength, sendWanted, outFirst, outCount, packetLeft;
	uint8_t held;        // in reset
	uint8_t echo, joined, several, passMode, passing, sending, toZero, escaped, opening, outBusy, outByte;
	uint8_t link;        // the one sending or opening
	uint8_t packetLink;  // the one whose +IPD is going out
	struct EspLink links[ESP_LINKS];
	uint32_t port;       // the last connection's
	uint32_t rest;
	char host[128];
	char line[ESP_LINE];
	uint8_t send[ESP_SEND];
	uint8_t out[ESP_OUT];
};

// Power on
void espStart(struct Esp8266* e, uint64_t now);
void espResetLine(struct Esp8266* e, const struct EspNet* net, bool low, uint64_t now);
// A byte from the console, whose bits are that long
void espByte(struct Esp8266* e, const struct EspNet* net, uint8_t v, unsigned bit, uint64_t now);
// Does what is due by now. True when a byte to the console has ended: that byte, and its bits' length.
bool espRun(struct Esp8266* e, const struct EspNet* net, uint64_t now, uint8_t* v, unsigned* bit);
// The frame begins: what has come from the network is seen
void espLook(struct Esp8266* e, uint64_t now);
void espLoaded(struct Esp8266* e);

#endif
