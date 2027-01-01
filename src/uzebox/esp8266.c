/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "uzebox/esp8266.h"
#include "uzebox/usart.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define NEVER UINT64_MAX
#define CLOCK 28636364u
#define MS(n) ((uint64_t) CLOCK * (n) / 1000)
// The manual has no times for these. Programs wait a second for "ready" and ten for the network, and set the speed in
// between.
#define START MS(300)
#define JOIN MS(3000)
#define ADDRESS MS(500)
#define ANSWER MS(1)
// Passthrough sends what came in 20 ms as a packet (5.2.6)
#define PACKET MS(20)
#define PACKET_IN 1460
// It then asks for a lost connection again until it is left (5.2.18)
#define RETRY MS(2000)

static const char network[] = "arqAVR", station[] = "192.168.4.2", gateway[] = "192.168.4.1", mac[] = "18:fe:34:00:00:02", routerMac[] = "1a:fe:34:00:00:01";

static unsigned bitOf(uint32_t baud) {
	return (CLOCK + baud / 2) / baud;
}

static void put(struct Esp8266* e, const char* text) {
	for (; *text && e->outCount < ESP_OUT; text++) {
		e->out[(e->outFirst + e->outCount++) % ESP_OUT] = (uint8_t) *text;
	}
}

static void begin(struct Esp8266* e, uint64_t now) {
	uint32_t const baud = e->baudDefault;
	memset(e, 0, sizeof(*e));
	e->baud = e->baudDefault = baud;
	e->echo = 1;
	e->outDone = e->answerAt = e->packetAt = e->retryAt = NEVER;
	e->readyAt = now + START;
	e->joinedAt = now + JOIN;
	e->addressAt = now + JOIN + ADDRESS;
	e->next = now;
}

void espStart(struct Esp8266* e, uint64_t now) {
	e->baudDefault = 115200;
	begin(e, now);
}

static void closeAll(struct Esp8266* e, const struct EspNet* net) {
	for (unsigned i = 0; i < ESP_LINKS; i++) {
		if (e->links[i].state != ESP_NONE) {
			net->close(i, e->links[i].id);
			e->links[i].state = ESP_NONE;
		}
	}
}

static void restart(struct Esp8266* e, const struct EspNet* net, uint64_t now) {
	closeAll(e, net);
	begin(e, now);
}

void espResetLine(struct Esp8266* e, const struct EspNet* net, bool low, uint64_t now) {
	if (low && !e->held) {
		restart(e, net, now);
		e->held = 1;
		e->next = NEVER;
	} else if (!low && e->held) {
		begin(e, now);
	}
}

// ---- Commands

static void ok(struct Esp8266* e) {
	put(e, "\r\nOK\r\n");
}

static void error(struct Esp8266* e) {
	put(e, "\r\nERROR\r\n");
}

// A number and the comma after it, if there is one
static bool number(const char** p, unsigned* v) {
	if (**p < '0' || **p > '9') {
		return false;
	}
	char* end;
	unsigned long const n = strtoul(*p, &end, 10);
	*v = n > 0xFFFFFF ? 0xFFFFFF : (unsigned) n;
	*p = end;
	if (**p == ',') {
		(*p)++;
		return true;
	}
	return !**p;
}

// A string in quotation marks, in which a backslash goes before a comma, quotation mark or backslash
static bool quoted(const char** p, char* text, size_t size) {
	size_t n = 0;
	if (*(*p)++ != '"') {
		(*p)--;
		return false;
	}
	for (; **p && **p != '"'; (*p)++) {
		if (**p == '\\' && (*p)[1]) {
			(*p)++;
		}
		if (n + 1 >= size) {
			return false;
		}
		text[n++] = **p;
	}
	text[n] = 0;
	if (**p != '"') {
		return false;
	}
	(*p)++;
	if (**p == ',') {
		(*p)++;
		return true;
	}
	return !**p;
}

static void linkSays(struct Esp8266* e, unsigned link, const char* what) {
	char text[24];
	if (e->several) {
		snprintf(text, sizeof(text), "%u,%s\r\n", link, what);
	} else {
		snprintf(text, sizeof(text), "%s\r\n", what);
	}
	put(e, text);
}

static bool anyOpen(const struct Esp8266* e) {
	for (unsigned i = 0; i < ESP_LINKS; i++) {
		if (e->links[i].state != ESP_NONE) {
			return true;
		}
	}
	return false;
}

static void serialSpeed(struct Esp8266* e, const char* p, bool keep) {
	unsigned v[5];
	for (unsigned i = 0; i < 5; i++) {
		if (!number(&p, &v[i])) {
			error(e);
			return;
		}
	}
	// Of the frames, the one the console's programs use
	if (*p || v[0] < 110 || v[0] > 4608000 || v[1] != 8 || v[2] != 1 || v[3] || v[4] > 3) {
		error(e);
		return;
	}
	e->baudNext = v[0];
	if (keep) {
		e->baudDefault = v[0];
	}
	ok(e);
}

static void openLink(struct Esp8266* e, const struct EspNet* net, const char* p, uint64_t now) {
	unsigned link = 0, port, alive;
	char kind[8], host[sizeof(e->host)];
	if ((e->several && (!number(&p, &link) || link >= ESP_LINKS)) || !quoted(&p, kind, sizeof(kind)) || !quoted(&p, host, sizeof(host)) ||
		!number(&p, &port) || (*p && (!number(&p, &alive) || *p || alive > 7200)) || strcmp(kind, "TCP") || !*host || !port || port > 65535) {
		error(e);
		return;
	}
	if (e->links[link].state != ESP_NONE) {
		put(e, "ALREADY CONNECTED\r\n");
		error(e);
		return;
	}
	if (!e->joined) {
		put(e, "no ip\r\n");
		error(e);
		return;
	}
	e->links[link] = (struct EspLink) { .id = now, .state = ESP_CONNECTING };
	net->open(link, now, host, port);
	snprintf(e->host, sizeof(e->host), "%s", host);
	e->port = port;
	e->link = (uint8_t) link;
	e->opening = 1;
}

static void startSending(struct Esp8266* e, const char* p, bool toZero) {
	unsigned link = 0, count;
	if ((e->several && (!number(&p, &link) || link >= ESP_LINKS)) || !number(&p, &count) || *p || !count || count > ESP_SEND) {
		error(e);
		return;
	}
	if (e->links[link].state != ESP_OPEN) {
		put(e, "link is not valid\r\n");
		error(e);
		return;
	}
	e->link = (uint8_t) link;
	e->sendWanted = (uint16_t) count;
	e->sendLength = 0;
	e->sending = 1;
	e->toZero = toZero;
	e->escaped = 0;
	ok(e);
	put(e, "> ");
}

static void closeLink(struct Esp8266* e, const struct EspNet* net, const char* p) {
	unsigned link = 0;
	if (e->several ? *p++ != '=' || !number(&p, &link) || *p || link > ESP_LINKS : *p != 0) {
		error(e);
		return;
	}
	bool any = false;
	for (unsigned i = 0; i < ESP_LINKS; i++) {
		if ((i == link || link == ESP_LINKS) && e->links[i].state != ESP_NONE) {
			net->close(i, e->links[i].id);
			e->links[i].state = ESP_NONE;
			linkSays(e, i, "CLOSED");
			any = true;
		}
	}
	if (any) {
		ok(e);
	} else {
		error(e);
	}
}

// Without the ending that says whether it is kept in flash
static bool is(const char** rest, const char* line, const char* name) {
	size_t const n = strlen(name);
	if (strncmp(line, name, n)) {
		return false;
	}
	line += n;
	if (!strncmp(line, "_CUR", 4) || !strncmp(line, "_DEF", 4)) {
		line += 4;
	}
	*rest = line;
	return !*line || *line == '=' || *line == '?';
}

static void obey(struct Esp8266* e, const struct EspNet* net, uint64_t now) {
	char text[200];
	const char* p;
	char* const line = e->line;
	line[e->lineLength] = 0;
	e->lineLength = 0;
	if (!*line) {
		return;
	}
	char name[24];
	snprintf(name, sizeof(name), "%.*s", (int) strcspn(line, "=?"), line);
	bool const keep = strstr(name, "_DEF");
	if (!strcmp(line, "AT")) {
		ok(e);
	} else if (!strcmp(line, "ATE0") || !strcmp(line, "ATE1")) {
		e->echo = line[3] == '1';
		ok(e);
	} else if (!strcmp(line, "AT+RST") || !strcmp(line, "AT+RESTORE")) {
		if (line[4] == 'E') {
			e->baudDefault = 115200;
		}
		// It restarts once the answer has gone
		closeAll(e, net);
		ok(e);
		e->joined = 0;
		e->readyAt = e->joinedAt = e->addressAt = NEVER;
		e->baudNext = UINT32_MAX;
	} else if (!strcmp(line, "AT+GMR")) {
		put(e, "AT version:1.7.4.0(arqAVR)\r\nSDK version:3.0.4(arqAVR)\r\ncompile time:arqAVR\r\n");
		ok(e);
	} else if (is(&p, line, "AT+UART")) {
		if (*p == '=') {
			serialSpeed(e, p + 1, keep || !strcmp(name, "AT+UART"));
		} else if (*p == '?') {
			snprintf(text, sizeof(text), "%s:%u,8,1,0,0\r\n", name + 2, (unsigned) (keep ? e->baudDefault : e->baud));
			put(e, text);
			ok(e);
		} else {
			error(e);
		}
	} else if (is(&p, line, "AT+CWMODE")) {
		if (!strcmp(p, "?")) {
			snprintf(text, sizeof(text), "%s:1\r\n", name + 2);
			put(e, text);
		} else if (!strcmp(p, "=?")) {
			snprintf(text, sizeof(text), "%s:(1-3)\r\n", name + 2);
			put(e, text);
		} else if (strcmp(p, "=1") && strcmp(p, "=3")) {
			error(e);  // an access point only would have no network
			return;
		}
		ok(e);
	} else if (is(&p, line, "AT+CWJAP")) {
		char given[2][80];
		if (*p == '?') {
			if (e->joined) {
				snprintf(text, sizeof(text), "%s:\"%s\",\"%s\",1,-50\r\n", name + 2, network, routerMac);
				put(e, text);
			} else {
				put(e, "No AP\r\n");
			}
			ok(e);
		} else if (*p++ == '=' && quoted(&p, given[0], sizeof(given[0])) && quoted(&p, given[1], sizeof(given[1]))) {
			if (e->joined) {
				closeAll(e, net);
				put(e, "WIFI DISCONNECT\r\n");
			}
			e->joined = 1;
			e->joinedAt = e->addressAt = NEVER;
			put(e, "WIFI CONNECTED\r\nWIFI GOT IP\r\n");
			ok(e);
		} else {
			error(e);
		}
	} else if (!strcmp(line, "AT+CWQAP")) {
		ok(e);
		if (e->joined) {
			closeAll(e, net);
			put(e, "WIFI DISCONNECT\r\n");
		}
		e->joined = 0;
		e->joinedAt = e->addressAt = NEVER;
	} else if (!strcmp(line, "AT+CWLAP")) {
		snprintf(text, sizeof(text), "+CWLAP:(3,\"%s\",-50,\"%s\",1)\r\n", network, routerMac);
		put(e, text);
		ok(e);
	} else if (!strcmp(line, "AT+CIPSTATUS")) {
		bool const any = anyOpen(e);
		snprintf(text, sizeof(text), "STATUS:%d\r\n", !e->joined ? 5 : any ? 3 : 2);
		put(e, text);
		for (unsigned i = 0; i < ESP_LINKS; i++) {
			if (e->links[i].state == ESP_OPEN) {
				// The addresses stay the network's own
				snprintf(text, sizeof(text), "+CIPSTATUS:%u,\"TCP\",\"0.0.0.0\",0,0,0\r\n", i);
				put(e, text);
			}
		}
		ok(e);
	} else if (!strncmp(line, "AT+CIPSTART=", 12)) {
		openLink(e, net, line + 12, now);
	} else if (!strcmp(line, "AT+CIPSEND")) {
		if (!e->passMode || e->links[0].state != ESP_OPEN) {
			error(e);
		} else {
			e->passing = 1;
			e->link = 0;
			e->sendLength = 0;
			ok(e);
			put(e, "\r\n>");
		}
	} else if (!strncmp(line, "AT+CIPSEND=", 11)) {
		startSending(e, line + 11, false);
	} else if (!strncmp(line, "AT+CIPSENDEX=", 13)) {
		startSending(e, line + 13, true);
	} else if (!strncmp(line, "AT+CIPCLOSE", 11)) {
		closeLink(e, net, line + 11);
	} else if (!strcmp(line, "AT+CIFSR")) {
		snprintf(text, sizeof(text), "+CIFSR:STAIP,\"%s\"\r\n+CIFSR:STAMAC,\"%s\"\r\n", e->joined ? station : "0.0.0.0", mac);
		put(e, text);
		ok(e);
	} else if (!strcmp(line, "AT+CIPMUX?") || !strcmp(line, "AT+CIPMODE?")) {
		snprintf(text, sizeof(text), "%s:%u\r\n", name + 2, !strcmp(name, "AT+CIPMUX") ? e->several : e->passMode);
		put(e, text);
		ok(e);
	} else if (!strcmp(line, "AT+CIPMUX=0") || !strcmp(line, "AT+CIPMUX=1")) {
		if (anyOpen(e)) {
			put(e, "link is builded\r\n");
			error(e);
		} else if (line[10] == '1' && e->passMode) {
			error(e);
		} else {
			e->several = line[10] == '1';
			ok(e);
		}
	} else if (!strcmp(line, "AT+CIPMODE=0") || !strcmp(line, "AT+CIPMODE=1")) {
		if (line[11] == '1' && e->several) {
			error(e);
		} else {
			e->passMode = line[11] == '1';
			ok(e);
		}
	} else if (is(&p, line, "AT+CIPSTAMAC") && !strcmp(p, "?")) {
		snprintf(text, sizeof(text), "%s:\"%s\"\r\n", name + 2, mac);
		put(e, text);
		ok(e);
	} else if (is(&p, line, "AT+CIPSTA") && !strcmp(p, "?")) {
		snprintf(text, sizeof(text), "%s:ip:\"%s\"\r\n%s:gateway:\"%s\"\r\n%s:netmask:\"255.255.255.0\"\r\n", name + 2, station, name + 2, gateway, name + 2);
		put(e, text);
		ok(e);
	} else if (!strcmp(line, "AT+CIPDINFO=0") || !strcmp(line, "AT+CWAUTOCONN=1") || !strcmp(line, "AT+SYSMSG_CUR=0") || !strcmp(line, "AT+SYSMSG_DEF=0")) {
		ok(e);  // as it is
	} else {
		error(e);
	}
}

static void command(struct Esp8266* e, const struct EspNet* net, uint64_t now) {
	obey(e, net, now);
	memset(e->line, 0, sizeof(e->line));  // it may have had a password in it
}

// ---- Bytes from the console

static void sendPacket(struct Esp8266* e, const struct EspNet* net) {
	struct EspLink* const l = &e->links[e->link];
	if (l->state == ESP_OPEN && net->send(e->link, l->id, l->out, e->send, e->sendLength)) {
		l->out += e->sendLength;
	}
	e->sendLength = 0;
}

static void finishSending(struct Esp8266* e, const struct EspNet* net) {
	struct EspLink* const l = &e->links[e->link];
	char text[32];
	e->sending = 0;
	snprintf(text, sizeof(text), "\r\nRecv %u bytes\r\n", e->sendLength);
	put(e, text);
	if (l->state != ESP_OPEN) {
		error(e);
	} else {
		uint32_t const was = l->out;
		sendPacket(e, net);
		put(e, l->out != was ? "\r\nSEND OK\r\n" : "\r\nSEND FAIL\r\n");
	}
	e->sendLength = 0;
}

static void soonest(struct Esp8266* e, uint64_t at) {
	e->next = at < e->next ? at : e->next;
}

void espByte(struct Esp8266* e, const struct EspNet* net, uint8_t v, unsigned bit, uint64_t now) {
	if (e->held || e->readyAt != NEVER) {
		return;  // it isn't up yet
	}
	bool stop;
	v = usartSampled(v, bit, bitOf(e->baud), &stop);
	if (!stop) {
		return;
	}
	soonest(e, now);
	if (e->passing) {
		if (!e->sendLength) {
			e->packetAt = now + PACKET;
		}
		e->send[e->sendLength++] = v;
		if (e->sendLength == ESP_SEND) {
			sendPacket(e, net);
			e->packetAt = NEVER;
		}
		return;
	}
	if (e->sending) {
		if (e->toZero && !e->escaped && v == '\\') {
			e->escaped = 1;
			return;
		}
		if (e->toZero && e->escaped && v != '0') {
			if (e->sendLength < e->sendWanted) {
				e->send[e->sendLength++] = '\\';
			}
		} else if (e->toZero && e->escaped) {
			v = 0;
		} else if (e->toZero && !v) {
			finishSending(e, net);
			return;
		}
		e->escaped = 0;
		if (e->sendLength < e->sendWanted) {
			e->send[e->sendLength++] = v;
		}
		if (e->sendLength >= e->sendWanted) {
			finishSending(e, net);
		}
		return;
	}
	if (e->answerAt != NEVER || e->opening || e->baudNext) {
		// Another command while one is being done
		if (v == '\n') {
			put(e, "busy p...\r\n");
		}
		return;
	}
	if (e->echo) {
		char const text[2] = { (char) v, 0 };
		put(e, text);
	}
	if (v == '\n') {
		while (e->lineLength && e->line[e->lineLength - 1] == '\r') {
			e->lineLength--;
		}
		e->answerAt = now + ANSWER;
		soonest(e, e->answerAt);
	} else if (e->lineLength < ESP_LINE - 1) {
		e->line[e->lineLength++] = (char) v;
	}
}

// ---- What happens by itself

static bool due(uint64_t* at, uint64_t now) {
	if (*at > now) {
		return false;
	}
	*at = NEVER;
	return true;
}

static void opened(struct Esp8266* e, const struct EspNet* net) {
	struct EspLink* const l = &e->links[e->link];
	enum EspLinkState const state = net->state(e->link, l->id);
	if (state == ESP_CONNECTING) {
		return;
	}
	e->opening = 0;
	if (state == ESP_OPEN) {
		l->state = ESP_OPEN;
		linkSays(e, e->link, "CONNECT");
		ok(e);
		return;
	}
	l->state = ESP_NONE;
	net->close(e->link, l->id);
	if (state == ESP_NO_NAME) {
		put(e, "DNS Fail\r\n");
		error(e);
	} else {
		error(e);
		linkSays(e, e->link, "CLOSED");
	}
}

// Passthrough's connection, lost and asked for again
static void again(struct Esp8266* e, const struct EspNet* net, uint64_t now) {
	struct EspLink* const l = &e->links[0];
	if (due(&e->retryAt, now)) {
		*l = (struct EspLink) { .id = now, .state = ESP_CONNECTING };
		net->open(0, now, e->host, e->port);
	}
	if (e->retryAt != NEVER) {
		return;
	}
	enum EspLinkState const state = net->state(0, l->id);
	if (state == ESP_OPEN) {
		l->state = ESP_OPEN;
	} else if (state != ESP_CONNECTING) {
		net->close(0, l->id);
		e->retryAt = now + RETRY;
	}
}

// What came from the network, when nothing else is being said
static void listen(struct Esp8266* e, const struct EspNet* net, uint64_t now) {
	for (unsigned i = 0; i < ESP_LINKS && !e->outCount && !e->packetLeft; i++) {
		struct EspLink* const l = &e->links[i];
		if (l->state != ESP_OPEN) {
			continue;
		}
		int const n = net->ready(i, l->id, l->in);
		if (n < 0 && e->passing) {
			net->close(i, l->id);
			l->state = ESP_CONNECTING;
			e->retryAt = now + RETRY;
		} else if (n < 0) {
			net->close(i, l->id);
			l->state = ESP_NONE;
			linkSays(e, i, "CLOSED");
		} else if (n) {
			e->packetLink = (uint8_t) i;
			e->packetLeft = (uint16_t) (n > PACKET_IN ? PACKET_IN : n);
			if (!e->passing) {
				char text[32];
				if (e->several) {
					snprintf(text, sizeof(text), "\r\n+IPD,%u,%u:", i, e->packetLeft);
				} else {
					snprintf(text, sizeof(text), "\r\n+IPD,%u:", e->packetLeft);
				}
				put(e, text);
			}
		}
	}
}

static bool nextOut(struct Esp8266* e, const struct EspNet* net) {
	if (e->outCount) {
		e->outByte = e->out[e->outFirst];
		e->outFirst = (uint16_t) ((e->outFirst + 1) % ESP_OUT);
		e->outCount--;
		return true;
	}
	struct EspLink* const l = &e->links[e->packetLink];
	if (e->packetLeft && l->state == ESP_OPEN && net->ready(e->packetLink, l->id, l->in) > 0) {
		e->outByte = net->byte(e->packetLink, l->id, l->in++);
		e->packetLeft--;
		return true;
	}
	e->packetLeft = 0;
	return false;
}

bool espRun(struct Esp8266* e, const struct EspNet* net, uint64_t now, uint8_t* v, unsigned* bit) {
	if (now < e->next) {
		return false;
	}
	bool given = false;
	if (e->outBusy && due(&e->outDone, now)) {
		e->outBusy = 0;
		*v = e->outByte;
		*bit = bitOf(e->baud);
		given = true;
	}
	if (due(&e->readyAt, now)) {
		put(e, "\r\nready\r\n");
	}
	if (due(&e->joinedAt, now)) {
		put(e, "WIFI CONNECTED\r\n");
	}
	if (due(&e->addressAt, now)) {
		e->joined = 1;
		put(e, "WIFI GOT IP\r\n");
	}
	if (due(&e->answerAt, now)) {
		command(e, net, now);
	}
	if (due(&e->packetAt, now) && e->passing) {
		if (e->sendLength == 3 && !memcmp(e->send, "+++", 3)) {
			e->passing = 0;
			e->sendLength = 0;
			if (e->links[0].state == ESP_CONNECTING) {
				net->close(0, e->links[0].id);
				e->links[0].state = ESP_NONE;
				e->retryAt = NEVER;
			}
		} else {
			sendPacket(e, net);
		}
	}
	if (e->passing && e->links[0].state == ESP_CONNECTING) {
		again(e, net, now);
	}
	if (e->opening) {
		opened(e, net);
	} else if (e->answerAt == NEVER && !e->sending && !e->baudNext) {
		listen(e, net, now);
	}
	if (!e->outBusy) {
		if (nextOut(e, net)) {
			e->outBusy = 1;
			e->outDone = now + 10 * (uint64_t) bitOf(e->baud);
		} else if (e->baudNext == UINT32_MAX) {
			restart(e, net, now);
		} else if (e->baudNext) {
			e->baud = e->baudNext;
			e->baudNext = 0;
		}
	}
	uint64_t next = NEVER;
	uint64_t const all[] = { e->outDone, e->readyAt, e->joinedAt, e->addressAt, e->answerAt, e->packetAt, e->retryAt };
	for (unsigned i = 0; i < sizeof(all) / sizeof(*all); i++) {
		next = all[i] < next ? all[i] : next;
	}
	e->next = next;
	return given;
}

void espLook(struct Esp8266* e, uint64_t now) {
	if (!e->held && (e->opening || anyOpen(e))) {
		soonest(e, now);
	}
}

void espLoaded(struct Esp8266* e) {
	uint8_t* const flags[] = { &e->held, &e->echo, &e->joined, &e->several, &e->passMode, &e->passing, &e->sending, &e->toZero, &e->escaped, &e->opening, &e->outBusy };
	for (unsigned i = 0; i < sizeof(flags) / sizeof(*flags); i++) {
		*flags[i] = *flags[i] != 0;
	}
	e->lineLength = e->lineLength > ESP_LINE - 1 ? ESP_LINE - 1 : e->lineLength;
	// A byte more can be put in before the count is looked at
	e->sendLength = e->sendLength > ESP_SEND - 2 ? ESP_SEND - 2 : e->sendLength;
	e->sendWanted = e->sendWanted > ESP_SEND ? ESP_SEND : e->sendWanted;
	e->outFirst %= ESP_OUT;
	e->host[sizeof(e->host) - 1] = 0;
	e->outCount = e->outCount > ESP_OUT ? ESP_OUT : e->outCount;
	e->link %= ESP_LINKS;
	e->packetLink %= ESP_LINKS;
	e->baud = e->baud < 110 || e->baud > 4608000 ? 115200 : e->baud;
	e->baudDefault = e->baudDefault < 110 || e->baudDefault > 4608000 ? 115200 : e->baudDefault;
	if (e->baudNext && e->baudNext != UINT32_MAX && (e->baudNext < 110 || e->baudNext > 4608000)) {
		e->baudNext = 0;
	}
	for (unsigned i = 0; i < ESP_LINKS; i++) {
		e->links[i].state = e->links[i].state > ESP_OPEN ? ESP_NONE : e->links[i].state;
	}
}
