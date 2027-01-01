/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "uzebox/esp8266.h"
#include "uzebox/net.h"
#include "uzebox/usart.h"

#include <arpa/inet.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

// wifitest: the Uzebox's serial port by the ATmega644's data sheet, its Wi-Fi adapter by Espressif's AT manual and
// examples, and the connections' replay, with a server of its own on this computer.

static unsigned checks, failed;

static void check(bool good, const char* what) {
	checks++;
	if (!good) {
		failed++;
		printf("FAILED: %s\n", what);
	}
}

// ---- The network the module's tests have: one connection, which a test fills and reads

static enum EspLinkState fakeState;
static char fakeIn[9000], fakeOut[9000], fakeHost[140];
static uint32_t fakeCame, fakeWent, fakeOpens, fakeCloses;
static bool fakeEnded;

static void fakeOpen(unsigned link, uint64_t id, const char* host, unsigned port) {
	(void) id;
	snprintf(fakeHost, sizeof(fakeHost), "%u %s %u", link, host, port);
	fakeOpens++;
	fakeCame = fakeWent = 0;
	fakeEnded = false;
}
static enum EspLinkState fakeStateOf(unsigned link, uint64_t id) {
	(void) link, (void) id;
	return fakeState;
}
static int fakeReady(unsigned link, uint64_t id, uint32_t at) {
	(void) link, (void) id;
	return at == fakeCame && fakeEnded ? -1 : (int) (fakeCame - at);
}
static uint8_t fakeByte(unsigned link, uint64_t id, uint32_t at) {
	(void) link, (void) id;
	return (uint8_t) fakeIn[at];
}
static bool fakeSend(unsigned link, uint64_t id, uint32_t at, const uint8_t* bytes, unsigned count) {
	(void) link, (void) id;
	memcpy(fakeOut + at, bytes, count);
	fakeWent = at + count;
	fakeOut[fakeWent] = 0;
	return true;
}
static void fakeClose(unsigned link, uint64_t id) {
	(void) link, (void) id;
	fakeCloses++;
}
static const struct EspNet fake = { fakeOpen, fakeStateOf, fakeReady, fakeByte, fakeSend, fakeClose };

static void arrive(const char* text) {
	strcpy(fakeIn + fakeCame, text);
	fakeCame += (uint32_t) strlen(text);
}

// ---- The module, driven as the console would

#define CLOCK 28636364u
#define FRAME 476840u
static struct Esp8266 esp;
static uint64_t now;
static unsigned speed;  // the console's bit, in cycles
static char heard[20000];
static size_t heardLength;

static void until(uint64_t to) {
	while (now < to) {
		uint64_t const step = esp.next < to ? esp.next : to;
		now = step > now ? step : now;
		uint8_t v;
		unsigned bit;
		if (esp.next <= now && espRun(&esp, &fake, esp.next, &v, &bit)) {
			bool stop;
			v = usartSampled(v, bit, speed, &stop);
			heard[heardLength++] = (char) v;
			heard[heardLength] = 0;
		}
	}
}

static void wait(unsigned milliseconds) {
	uint64_t const to = now + (uint64_t) CLOCK * milliseconds / 1000;
	while (now < to) {
		uint64_t const frame = (now / FRAME + 1) * FRAME;
		until(frame < to ? frame : to);
		if (now == frame) {
			espLook(&esp, now);
		}
	}
}

static void forget(void) {
	heardLength = 0;
	heard[0] = 0;
}

static void type(const char* text) {
	for (; *text; text++) {
		until(now + 10 * speed);
		espByte(&esp, &fake, (uint8_t) *text, speed, now);
	}
}

// Types it and has exactly that back within a tenth of a second
static void expect(const char* typed, const char* answer) {
	forget();
	type(typed);
	wait(100);
	char what[400];
	snprintf(what, sizeof(what), "%s gives %s, not %s", typed, answer, heard);
	check(!strcmp(heard, answer), what);
}

#define OK "\r\nOK\r\n"
#define ERROR "\r\nERROR\r\n"

static void module(void) {
	speed = CLOCK / 115200;
	espStart(&esp, now);
	type("AT\r\n");  // not up yet
	wait(1000);
	check(!strcmp(heard, "\r\nready\r\n"), "it says it is ready, and nothing to what came before");
	expect("AT\r\n", "AT\r\n" OK);
	expect("ATE0\r\n", "ATE0\r\n" OK);
	expect("AT\r\n", OK);
	expect("AT+NOTHING\r\n", ERROR);
	expect("AT+CWJAP\r\n", ERROR);
	expect("AT+CWJAP?\r\n", "No AP\r\n" OK);
	expect("AT+CIPSTART=\"TCP\",\"a.b\",80\r\n", "no ip\r\n" ERROR);
	forget();
	wait(4000);
	check(!strcmp(heard, "WIFI CONNECTED\r\nWIFI GOT IP\r\n"), "it joins its network");
	expect("AT+CWMODE_DEF=1\r\n", OK);
	expect("AT+CWJAP_DEF=\"a\\\"b\",\"c\\,d\"\r\n", "WIFI DISCONNECT\r\nWIFI CONNECTED\r\nWIFI GOT IP\r\n" OK);
	check(!esp.line[0] && !esp.line[14], "the password isn't kept");
	expect("AT+CIPMUX?\r\n", "+CIPMUX:0\r\n" OK);
	expect("AT+CIPSTATUS\r\n", "STATUS:2\r\n" OK);

	// A new speed: the answer comes at the old one
	expect("AT+UART_CUR=57600,8,1,0,0\r\n", OK);
	expect("AT\r\n", "");
	speed = CLOCK / 57600;
	type("\r\n");  // after what it took that for
	wait(100);
	expect("AT\r\n", OK);
	expect("AT+UART_CUR?\r\n", "+UART_CUR:57600,8,1,0,0\r\n" OK);
	expect("AT+UART_DEF?\r\n", "+UART_DEF:115200,8,1,0,0\r\n" OK);
	expect("AT+UART_CUR=50,8,1,0,0\r\n", ERROR);

	// Connections
	expect("AT+CIPSEND=4\r\n", "link is not valid\r\n" ERROR);
	expect("AT+CIPSTART=\"UDP\",\"a.b\",80\r\n", ERROR);
	expect("AT+CIPSTART=0,\"TCP\",\"a.b\",80\r\n", ERROR);
	check(!fakeOpens, "none of those is asked for");
	fakeState = ESP_CONNECTING;
	expect("AT+CIPSTART=\"TCP\",\"a.b\",80\r\n", "");
	check(!strcmp(fakeHost, "0 a.b 80"), "the address asked for");
	expect("AT\r\n", "busy p...\r\n");
	forget();
	fakeState = ESP_NO_NAME;
	wait(100);
	check(!strcmp(heard, "DNS Fail\r\n" ERROR), "no such name");
	fakeState = ESP_FAILED;
	expect("AT+CIPSTART=\"TCP\",\"a.b\",80\r\n", ERROR "CLOSED\r\n");
	fakeState = ESP_OPEN;
	expect("AT+CIPSTART=\"TCP\",\"a.b\",80,7200\r\n", "CONNECT\r\n" OK);
	expect("AT+CIPSTART=\"TCP\",\"a.b\",80\r\n", "ALREADY CONNECTED\r\n" ERROR);
	expect("AT+CIPMUX=1\r\n", "link is builded\r\n" ERROR);
	expect("AT+CIPSEND=4\r\n", OK "> ");
	expect("test", "\r\nRecv 4 bytes\r\n\r\nSEND OK\r\n");
	check(!strcmp(fakeOut, "test"), "what was sent");
	expect("AT+CIPSENDEX=20\r\n", OK "> ");
	expect("a\\0", "");
	forget();
	espByte(&esp, &fake, 0, speed, now);
	wait(100);
	check(!strcmp(heard, "\r\nRecv 2 bytes\r\n\r\nSEND OK\r\n") && fakeWent == 6 && !memcmp(fakeOut, "testa\0", 6), "SENDEX ends at a zero");
	forget();
	arrive("hello");
	wait(100);
	check(!strcmp(heard, "\r\n+IPD,5:hello"), "what came is given");
	forget();
	char big[3001];
	memset(big, 'x', 3000);
	big[3000] = 0;
	arrive(big);
	wait(1500);
	check(heardLength == 3000 + 3 * 12 - 2 && !strncmp(heard, "\r\n+IPD,1460:x", 13), "more comes in packets");
	forget();
	arrive("bye");
	fakeEnded = true;
	wait(100);
	check(!strcmp(heard, "\r\n+IPD,3:byeCLOSED\r\n"), "the other side's end comes after what it sent");
	expect("AT+CIPCLOSE\r\n", ERROR);

	// Five
	expect("AT+CIPMUX=1\r\n", OK);
	expect("AT+CIPMODE=1\r\n", ERROR);
	expect("AT+CIPSTART=\"TCP\",\"a.b\",80\r\n", ERROR);
	expect("AT+CIPSTART=5,\"TCP\",\"a.b\",80\r\n", ERROR);
	expect("AT+CIPSTART=4,\"TCP\",\"a.b\",80\r\n", "4,CONNECT\r\n" OK);
	forget();
	arrive("hi");
	wait(100);
	check(!strcmp(heard, "\r\n+IPD,4,2:hi"), "which connection it came by");
	expect("AT+CIPSEND=4,2\r\n", OK "> ");
	expect("yo", "\r\nRecv 2 bytes\r\n\r\nSEND OK\r\n");
	expect("AT+CIPCLOSE=5\r\n", "4,CLOSED\r\n" OK);
	expect("AT+CIPMUX=0\r\n", OK);

	// Passthrough
	expect("AT+CIPSEND\r\n", ERROR);
	expect("AT+CIPMODE=1\r\n", OK);
	expect("AT+CIPSTART=\"TCP\",\"a.b\",23\r\n", "CONNECT\r\n" OK);
	expect("AT+CIPSEND\r\n", OK "\r\n>");
	expect("AT\r\n", "");
	check(!strcmp(fakeOut, "AT\r\n"), "everything goes through");
	forget();
	arrive("raw +IPD");
	wait(100);
	check(!strcmp(heard, "raw +IPD"), "both ways");
	expect("a+++", "");
	check(!strcmp(fakeOut, "AT\r\na+++"), "+++ with more isn't the end");
	unsigned const opens = fakeOpens;
	fakeEnded = true;
	wait(3000);
	check(fakeOpens == opens + 1 && !strcmp(heard, ""), "a lost one is asked for again");
	expect("+++", "");
	wait(1000);
	expect("AT+CIPCLOSE\r\n", "CLOSED\r\n" OK);

	// A state put back goes on the same
	struct Esp8266 const kept = esp;
	uint64_t const then = now;
	expect("AT+GMR\r\n", "AT version:1.7.4.0(arqAVR)\r\nSDK version:3.0.4(arqAVR)\r\ncompile time:arqAVR\r\n" OK);
	struct Esp8266 const first = esp;
	esp = kept;
	espLoaded(&esp);
	now = then;
	expect("AT+GMR\r\n", "AT version:1.7.4.0(arqAVR)\r\nSDK version:3.0.4(arqAVR)\r\ncompile time:arqAVR\r\n" OK);
	check(!memcmp(&first, &esp, sizeof(esp)), "the same state after the same frames");

	// Resets
	forget();
	espResetLine(&esp, &fake, true, now);
	wait(1000);
	type("AT\r\n");
	check(!heardLength, "held in reset it is silent");
	espResetLine(&esp, &fake, false, now);
	speed = CLOCK / 115200;
	wait(1000);
	check(!strcmp(heard, "\r\nready\r\n"), "and then starts, at its own speed");
	expect("AT+RST\r\n", "AT+RST\r\n" OK);
	wait(1000);
	check(!strcmp(heard, "AT+RST\r\n" OK "\r\nready\r\n"), "told to, it starts again");
}

static void port(void) {
	// UCSR0A to C and the speed, as programs for the adapter set them: 115200 in double speed
	uint8_t d[6] = { 2, 0x18, 6, 0, 30, 0 };
	struct Usart s;
	bool stop;
	usartReset(&s);
	check(usartBit(d) == 248, "a bit's length");
	check(usartStatus(&s, d[0]) == 0x22, "empty and ready after a reset");
	bool same = true;
	for (unsigned v = 0; v < 256; v++) {
		same &= usartSampled((uint8_t) v, CLOCK / 115200, 248, &stop) == v && stop;
		same &= usartSampled((uint8_t) v, 248, CLOCK / 115200, &stop) == v && stop;
	}
	check(same, "every byte gets through, both ways");
	check(usartSampled('A', CLOCK / 9600, 248, &stop) == 0 && !stop, "a slower one is a break");
	check(usartSampled('U', CLOCK / 57600, 248, &stop) != 'U', "at half the speed it is another");

	usartWrite(&s, d, 1, 1000);
	check(s.done == 1000 + 2480 && usartStatus(&s, 0) == 0x20, "the first goes at once");
	usartWrite(&s, d, 2, 1100);
	check(usartStatus(&s, 0) == 0, "the second waits");
	usartWrite(&s, d, 3, 1200);
	check(usartShifted(&s, d) == 1 && s.done == 1000 + 2 * 2480 && usartStatus(&s, 0) == 0x20, "and follows it");
	check(usartShifted(&s, d) == 2 && usartStatus(&s, 0) == 0x60, "a third then was lost; all has gone");

	for (uint8_t v = 10; v < 14; v++) {
		usartReceive(&s, d, v, 248);
	}
	check((usartStatus(&s, 0) & 0x88) == 0x88, "the fourth is an overrun");
	check(usartRead(&s) == 10 && !(usartStatus(&s, 0) & 8), "which ends as one is read");
	check(usartRead(&s) == 11 && usartRead(&s) == 12 && !(usartStatus(&s, 0) & 0x80), "three were kept");
	d[1] = 8;
	usartReceive(&s, d, 1, 248);
	check(!(usartStatus(&s, 0) & 0x80), "off, it receives nothing");
}

// ---- The real connections

static enum EspLinkState settle(const struct EspNet* net, uint64_t id) {
	enum EspLinkState state = ESP_CONNECTING;
	for (unsigned i = 0; i < 1000 && state == ESP_CONNECTING; i++) {
		usleep(10000);
		state = net->state(0, id);
	}
	return state;
}

static int arrived(const struct EspNet* net, uint64_t id, uint32_t at, int least) {
	int n = 0;
	for (unsigned i = 0; i < 300 && n >= 0 && n < least; i++) {
		usleep(10000);
		netPoll();
		n = net->ready(0, id, at);
	}
	return n;
}

static void connections(void) {
	const struct EspNet* const net = netGet();
	int const server = socket(AF_INET, SOCK_STREAM, 0);
	struct sockaddr_in at = { .sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK) };
	socklen_t size = sizeof(at);
	if (bind(server, (struct sockaddr*) &at, sizeof(at)) || listen(server, 4) || getsockname(server, (struct sockaddr*) &at, &size)) {
		check(false, "the test's own server");
		return;
	}
	unsigned const number = ntohs(at.sin_port);
	char text[16] = { 0 };
	net->open(0, 77, "127.0.0.1", number);
	check(netAsked() && !netAsked(), "the address is told once");
	check(settle(net, 77) == ESP_OPEN, "it connects");
	int const peer = accept(server, NULL, NULL);
	check(net->send(0, 77, 0, (const uint8_t*) "abcd", 4) && recv(peer, text, 4, MSG_WAITALL) == 4 && !memcmp(text, "abcd", 4), "it sends");
	check(send(peer, "12345", 5, 0) == 5 && arrived(net, 77, 0, 5) == 5 && net->byte(0, 77, 4) == '5', "it receives");

	// The machine put back to before both
	net->open(0, 77, "127.0.0.1", number);
	check(net->state(0, 77) == ESP_OPEN && net->ready(0, 77, 0) == 5 && net->byte(0, 77, 0) == '1', "what came is there again");
	check(net->send(0, 77, 2, (const uint8_t*) "cdef", 4) && recv(peer, text, 2, MSG_WAITALL) == 2 && !memcmp(text, "ef", 2), "only what is new is sent");
	check(send(peer, "6", 1, 0) == 1 && !shutdown(peer, SHUT_WR) && arrived(net, 77, 5, 1) == 1, "the last of it");
	check(arrived(net, 77, 6, 1) == -1 && net->ready(0, 77, 5) == 1, "then the other side's end");
	net->close(0, 77);
	check(net->ready(0, 77, 0) == 6, "closed, what came is still there to go back to");
	close(peer);

	// Another history
	net->open(0, 78, "localhost", number);
	check(settle(net, 78) == ESP_OPEN, "a name is found");
	int const second = accept(server, NULL, NULL);
	net->send(0, 78, 0, (const uint8_t*) "abcd", 4);
	check(!net->send(0, 78, 2, (const uint8_t*) "XY", 2) && net->ready(0, 78, 0) == -1, "something else in its place ends it");
	check(net->ready(0, 5, 0) == -1 && net->state(0, 5) == ESP_FAILED, "one that isn't there is closed");
	close(second);
	close(server);
	net->open(0, 79, "127.0.0.1", number);
	check(settle(net, 79) == ESP_FAILED, "nobody answers");
	net->open(0, 80, "nothing.invalid", 80);
	netCloseAll();  // while it still looks
}

int main(void) {
	port();
	module();
	connections();
	printf("%u checks, %u failed\n", checks, failed);
	return failed != 0;
}
