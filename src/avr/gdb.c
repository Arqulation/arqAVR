/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "avr/gdb.h"

#ifdef _WIN32

bool gdbOpen(int port) {
	(void) port;
	return false;
}
void gdbClose(void) { }
bool gdbIsOpen(void) {
	return false;
}
unsigned gdbMilliseconds(void) {
	return 0;
}
bool gdbAttached(void) {
	return false;
}
void gdbServe(const struct GdbTarget* t, unsigned wait) {
	(void) t;
	(void) wait;
}
void gdbTell(const struct GdbTarget* t) {
	(void) t;
}

#else

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif

enum { PACKET = 1024 };
// Where GDB has the AVR's data and EEPROM: the flash is at 0
enum { DATA_AT = 0x800000, EEPROM_AT = 0x810000 };

static int listening = -1, client = -1;
static char in[PACKET + 8];
static size_t inLength;
static bool running;  // the debugger waits to be told of a stop

bool gdbOpen(int port) {
	gdbClose();
	listening = socket(AF_INET, SOCK_STREAM, 0);
	int const yes = 1;
	struct sockaddr_in at = { .sin_family = AF_INET, .sin_port = htons((uint16_t) port), .sin_addr.s_addr = htonl(INADDR_LOOPBACK) };
	if (listening < 0 || setsockopt(listening, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes)) || bind(listening, (struct sockaddr*) &at, sizeof(at)) ||
		listen(listening, 1) || fcntl(listening, F_SETFL, O_NONBLOCK)) {
		gdbClose();
		return false;
	}
	return true;
}

static void hangUp(void) {
	if (client >= 0) {
		close(client);
	}
	client = -1;
	inLength = 0;
	running = false;
}

void gdbClose(void) {
	hangUp();
	if (listening >= 0) {
		close(listening);
	}
	listening = -1;
}

bool gdbIsOpen(void) {
	return listening >= 0;
}

bool gdbAttached(void) {
	return client >= 0;
}

static void push(const char* bytes, size_t length) {
	while (length && client >= 0) {
		struct pollfd ready = { client, POLLOUT, 0 };
		ssize_t const n = poll(&ready, 1, 1000) > 0 ? send(client, bytes, length, MSG_NOSIGNAL) : -1;
		if (n <= 0) {
			hangUp();
			return;
		}
		bytes += n;
		length -= (size_t) n;
	}
}

static void answer(const char* text) {
	char out[2 * PACKET + 8];
	unsigned sum = 0;
	for (const char* p = text; *p; p++) {
		sum += (uint8_t) *p;
	}
	int const n = snprintf(out, sizeof(out), "$%s#%02x", text, sum & 255);
	push(out, (size_t) n);
}

static int digit(char c) {
	return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
}

static unsigned number(const char** p) {
	unsigned v = 0;
	for (int d; (d = digit(**p)) >= 0; (*p)++) {
		v = v << 4 | (unsigned) d;
	}
	return v;
}

static int byteOf(const char** p) {
	int const high = digit((*p)[0]), low = high < 0 ? -1 : digit((*p)[1]);
	if (low < 0) {
		return -1;
	}
	*p += 2;
	return high << 4 | low;
}

// GDB's registers: r0 to r31, SREG, SP in 2 bytes and the program counter in 4, in bytes
static unsigned registerSize(unsigned n) {
	return n < 33 ? 1 : n == 33 ? 2 : n == 34 ? 4 : 0;
}

static uint32_t registerRead(const struct GdbTarget* t, unsigned n) {
	return n < 32 ? t->data[n] : n == 32 ? t->cpu->sreg : n == 33 ? t->cpu->sp : (t->cpu->pc * 2u) & (uint32_t) (t->flashSize - 1);
}

static void registerWrite(const struct GdbTarget* t, unsigned n, uint32_t v) {
	if (n < 32) {
		t->data[n] = (uint8_t) v;
	} else if (n == 32) {
		t->cpu->sreg = (uint8_t) v;
	} else if (n == 33) {
		t->cpu->sp = (uint16_t) v;
	} else {
		t->cpu->pc = (uint16_t) (v >> 1);
	}
}

// Memory as it stands, with nothing a program's own read would set off. -1 past an end.
static int peek(const struct GdbTarget* t, uint32_t at) {
	if (at >= EEPROM_AT) {
		return at - EEPROM_AT < t->eepromSize ? t->eeprom[at - EEPROM_AT] : -1;
	}
	if (at >= DATA_AT) {
		at -= DATA_AT;
		return at == 0x5D ? t->cpu->sp & 255 : at == 0x5E ? t->cpu->sp >> 8 : at == 0x5F ? t->cpu->sreg : at < t->dataSize ? t->data[at] : -1;
	}
	return at < t->flashSize ? t->flash[at] : -1;
}

static bool poke(const struct GdbTarget* t, uint32_t at, uint8_t v) {
	if (at >= EEPROM_AT && at - EEPROM_AT < t->eepromSize) {
		t->eeprom[at - EEPROM_AT] = v;
		return true;
	}
	at -= DATA_AT;
	// The I/O registers are the machine's to change
	if (at >= t->dataSize || (at >= 0x20 && at < 0x100)) {
		return false;
	}
	t->data[at] = v;
	return true;
}

static bool point(const struct GdbTarget* t, const char* p) {
	struct AvrDebug* const d = t->debug;
	bool const set = *p++ == 'Z';
	char const kind = *p++;
	if (*p++ != ',') {
		return false;
	}
	unsigned const at = number(&p);
	unsigned const length = *p == ',' ? (p++, number(&p)) : 1;
	if (kind == '0' || kind == '1') {
		uint16_t const word = (uint16_t) (at >> 1);
		unsigned i = 0;
		while (i < d->breakCount && d->breaks[i] != word) {
			i++;
		}
		if (set && i == d->breakCount) {
			if (i == sizeof(d->breaks) / sizeof(*d->breaks)) {
				return false;
			}
			d->breaks[d->breakCount++] = word;
		} else if (!set && i < d->breakCount) {
			d->breaks[i] = d->breaks[--d->breakCount];
		}
		return true;
	}
	// Of data: only that it was changed is seen, by what is there after each instruction
	uint32_t const from = at - DATA_AT;
	if (kind != '2' || at < DATA_AT || !length || length > sizeof(d->watches[0].was) || from >= t->dataSize || t->dataSize - from < length) {
		return false;
	}
	unsigned i = 0;
	while (i < d->watchCount && (d->watches[i].at != from || d->watches[i].length != length)) {
		i++;
	}
	if (set && i == d->watchCount) {
		if (i == sizeof(d->watches) / sizeof(*d->watches)) {
			return false;
		}
		d->watches[i].at = (uint16_t) from;
		d->watches[i].length = (uint16_t) length;
		d->watchCount++;
	} else if (!set && i < d->watchCount) {
		d->watches[i] = d->watches[--d->watchCount];
	}
	return true;
}

static void stopReply(const struct GdbTarget* t) {
	char out[48] = "S05";
	if (t->debug->watched >= 0) {
		snprintf(out, sizeof(out), "T05watch:%x;", DATA_AT + t->debug->watches[t->debug->watched].at);
	}
	answer(out);
}

static void go(const struct GdbTarget* t, bool step) {
	avrDebugGo(t->debug, t->data, step);
	running = true;
}

static void letGo(const struct GdbTarget* t) {
	memset(t->debug, 0, sizeof(*t->debug));
	t->debug->watched = -1;
}

static void obey(const struct GdbTarget* t, const char* p) {
	char out[2 * PACKET] = "";
	char const what = *p++;
	switch (what) {
	case '?':
		stopReply(t);
		return;
	case 'g':
		for (unsigned n = 0, at = 0; n < 35; n++) {
			uint32_t const v = registerRead(t, n);
			for (unsigned i = 0; i < registerSize(n); i++, at += 2) {
				snprintf(out + at, 3, "%02x", v >> 8 * i & 255);
			}
		}
		answer(out);
		return;
	case 'p': case 'P': case 'G': {
		unsigned const first = what == 'G' ? 0 : number(&p), last = what == 'G' ? 34 : first;
		if (last > 34 || (what == 'P' && *p++ != '=')) {
			answer("E01");
			return;
		}
		for (unsigned n = first; n <= last; n++) {
			uint32_t v = 0;
			for (unsigned i = 0; i < registerSize(n); i++) {
				if (what == 'p') {
					snprintf(out + 2 * i, 3, "%02x", registerRead(t, n) >> 8 * i & 255);
					continue;
				}
				int const byte = byteOf(&p);
				if (byte < 0) {
					answer("E01");
					return;
				}
				v |= (uint32_t) byte << 8 * i;
			}
			if (what != 'p') {
				registerWrite(t, n, v);
			}
		}
		answer(what == 'p' ? out : "OK");
		return;
	}
	case 'm': case 'M': {
		uint32_t const at = number(&p);
		unsigned const length = *p == ',' ? (p++, number(&p)) : 0;
		if (what == 'M' && *p++ != ':') {
			answer("E01");
			return;
		}
		unsigned done = 0;
		for (; done < length && done < PACKET / 2; done++) {
			int const byte = what == 'm' ? peek(t, at + done) : byteOf(&p);
			if (byte < 0 || (what == 'M' && !poke(t, at + done, (uint8_t) byte))) {
				break;
			}
			if (what == 'm') {
				snprintf(out + 2 * done, 3, "%02x", (unsigned) byte & 255);
			}
		}
		answer(what == 'm' ? (done || !length ? out : "E01") : done == length ? "OK" : "E01");
		return;
	}
	case 'c': case 's':
		if (digit(*p) >= 0) {
			t->cpu->pc = (uint16_t) (number(&p) >> 1);
		}
		go(t, what == 's');
		return;
	case 'Z': case 'z':
		answer(point(t, p - 1) ? "OK" : "");
		return;
	case 'D':
		answer("OK");
		letGo(t);
		hangUp();
		return;
	case 'k':
		letGo(t);
		hangUp();
		return;
	case 'H': case 'T':
		answer("OK");
		return;
	case 'q':
		if (!strncmp(p, "Supported", 9)) {
			snprintf(out, sizeof(out), "PacketSize=%x", PACKET);
		} else if (!strncmp(p, "Attached", 8)) {
			strcpy(out, "1");
		}
		answer(out);
		return;
	default:
		answer("");
		return;
	}
}

// The packets that have come whole. A byte of 3 between them asks for a stop.
static void readPackets(const struct GdbTarget* t) {
	size_t at = 0;
	while (at < inLength && client >= 0) {
		if (in[at] == 3) {
			t->debug->stopped = true;
			at++;
			continue;
		}
		if (in[at] != '$') {
			at++;
			continue;
		}
		char* const end = memchr(in + at, '#', inLength - at);
		if (!end || (size_t) (end - in) + 2 >= inLength) {
			break;
		}
		unsigned sum = 0;
		for (const char* p = in + at + 1; p < end; p++) {
			sum += (uint8_t) *p;
		}
		const char* p = end + 1;
		bool const good = byteOf(&p) == (int) (sum & 255);
		char packet[PACKET + 8];
		size_t const length = (size_t) (end - in) - at - 1;
		memcpy(packet, in + at + 1, length);
		packet[length] = 0;
		at = (size_t) (end - in) + 3;
		push(good ? "+" : "-", 1);
		if (good && client >= 0) {
			obey(t, packet);
		}
	}
	if (client < 0) {
		return;
	}
	memmove(in, in + at, inLength - at);
	inLength -= at;
	if (inLength >= sizeof(in) - 1) {
		inLength = 0;  // longer than it was told it may be
	}
}

unsigned gdbMilliseconds(void) {
	struct timespec now;
	clock_gettime(CLOCK_MONOTONIC, &now);
	return (unsigned) now.tv_sec * 1000u + (unsigned) (now.tv_nsec / 1000000);
}

void gdbTell(const struct GdbTarget* t) {
	if (running && client >= 0 && t->debug->stopped) {
		running = false;
		stopReply(t);
	}
}

void gdbServe(const struct GdbTarget* t, unsigned wait) {
	if (listening < 0) {
		return;
	}
	if (client < 0) {
		client = accept(listening, NULL, NULL);
		if (client < 0) {
			return;
		}
		int const yes = 1;
		fcntl(client, F_SETFL, O_NONBLOCK);
		setsockopt(client, IPPROTO_TCP, TCP_NODELAY, &yes, sizeof(yes));
		letGo(t);
		t->debug->stopped = true;
	}
	unsigned const start = gdbMilliseconds();
	for (;;) {
		gdbTell(t);
		unsigned const gone = gdbMilliseconds() - start;
		struct pollfd ready = { client, POLLIN, 0 };
		if (poll(&ready, 1, t->debug->stopped && gone < wait ? (int) (wait - gone) : 0) <= 0) {
			return;
		}
		ssize_t const n = recv(client, in + inLength, sizeof(in) - inLength, 0);
		if (n <= 0) {
			letGo(t);
			hangUp();
			return;
		}
		inLength += (size_t) n;
		readPackets(t);
		// Let go, the program runs at once: a step is over in no time and its answer goes with this frame
		if (client < 0 || !t->debug->stopped) {
			return;
		}
	}
}

#endif
