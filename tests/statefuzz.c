/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "arduboy/arduboy.h"
#include "cart/cart.h"
#include "uzebox/uzebox.h"

#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

// statefuzz seconds seed game [link]: loads the game's state again and again with bytes of it damaged, and runs
// on from each. To be built with -fsanitize=address,undefined, which stop it at anything unsafe; one
// that gets it stuck is an error too. With link, two linked Arduboys, each and the bus between them damaged.

static uint64_t noise;

static uint32_t pick(uint32_t below) {
	noise ^= noise << 13;
	noise ^= noise >> 7;
	noise ^= noise << 17;
	return (uint32_t) (noise >> 32) % below;
}

static double seconds(void) {
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return (double) t.tv_sec + (double) t.tv_nsec / 1e9;
}

static volatile unsigned at;

static void stuck(int signal) {
	(void) signal;
	printf("round %u is stuck\n", at);
	fflush(stdout);
	abort();
}

static void damage(uint8_t* state, size_t size) {
	static const uint8_t values[] = { 0, 1, 0x7F, 0x80, 0xFF };
	for (unsigned n = 1 + pick(40); n; n--) {
		size_t const place = pick((uint32_t) size);
		// A run of bytes takes out a whole field
		for (unsigned i = 0, run = 1 + pick(8), v = values[pick(5)], same = pick(2); i < run && place + i < size; i++) {
			state[place + i] = (uint8_t) (same ? v : pick(256));
		}
	}
}

// A network that does anything
static void anyOpen(unsigned link, uint64_t id, const char* host, unsigned port) {
	(void) link, (void) id, (void) port;
	if (strlen(host) > 127) {
		abort();
	}
}
static enum EspLinkState anyState(unsigned link, uint64_t id) {
	(void) link, (void) id;
	return (enum EspLinkState) pick(5);
}
static int anyReady(unsigned link, uint64_t id, uint32_t at) {
	(void) link, (void) id, (void) at;
	return (int) pick(3000) - 1;
}
static uint8_t anyByte(unsigned link, uint64_t id, uint32_t at) {
	(void) link, (void) id, (void) at;
	return (uint8_t) pick(256);
}
static bool anySend(unsigned link, uint64_t id, uint32_t at, const uint8_t* bytes, unsigned count) {
	(void) id, (void) at;
	unsigned sum = 0;
	for (unsigned i = 0; i < count; i++) {
		sum += bytes[i];
	}
	return link < ESP_LINKS && sum != 1;
}
static void anyClose(unsigned link, uint64_t id) {
	(void) link, (void) id;
}
static const struct EspNet anyNet = { anyOpen, anyState, anyReady, anyByte, anySend, anyClose };

int main(int argc, char** argv) {
	static uint8_t file[32 << 20];
	static struct Cart cart;
	static struct Arduboy a, b;
	static struct Uzebox u;
	bool const linked = argc == 5;
	FILE* const f = argc >= 4 ? fopen(argv[3], "rb") : NULL;
	size_t const size = f ? fread(file, 1, sizeof(file), f) : 0;
	const char* why;
	if (!f || !cartLoad(&cart, file, size, NULL, &why)) {
		return 2;
	}
	fclose(f);
	bool const ardu = cart.machine == CART_ARDUBOY;
	uint16_t const none[2] = { 0, 0 };
	if (ardu) {
		arduboyInit(&a, cart.flash);
		arduboyFx(&a, cart.fxData, cart.fxDataSize, cart.fxSave, cart.fxSaveSize);
		if (linked) {
			arduboyInit(&b, cart.flash);
			arduboyFx(&b, cart.fxData, cart.fxDataSize, cart.fxSave, cart.fxSaveSize);
			arduboyLink(&a, &b);
		}
	} else {
		uzeboxInit(&u, cart.flash);
		uzeboxCard(&u, cart.card, cart.cardSize, cart.cardSectors);
	}
	for (unsigned i = 0; i < 200; i++) {
		if (linked) {
			arduboyRunLinked(&a, &b, 0, 0);
		} else if (ardu) {
			arduboyRun(&a, 0);
		} else {
			uzeboxRun(&u, none);
		}
	}
	size_t const bytes = ardu ? arduboyStateSize(&a) : uzeboxStateSize(&u);
	uint8_t* const state = ardu ? (uint8_t*) &a.s : (uint8_t*) &u.s;
	uint8_t* const good = malloc(bytes);
	memcpy(good, state, bytes);
	static struct ArduboyState other;
	other = b.s;
	noise = strtoull(argv[2], NULL, 0) * 0x9E3779B97F4A7C15 + 1;
	signal(SIGALRM, stuck);
	double const end = seconds() + atof(argv[1]);
	unsigned round = 0;
	double slowest = 0;
	for (; seconds() < end; round++) {
		memcpy(state, good, bytes);
		// Half of them only in the machine's own fields, which are most of what can go wrong
		size_t const own = ardu ? sizeof(a.s) - sizeof(a.s.fxChanged) : sizeof(u.s) - sizeof(u.s.cardChanged);
		damage(state, pick(2) ? bytes : own < bytes ? own : bytes);
		double const before = seconds();
		at = round;
		alarm(5);
		for (unsigned i = 0; i < 3; i++) {
			static uint8_t picture[64][128];
			if (!ardu) {
				uzeboxPlugMouse(&u, round & 1, true);
				uzeboxPlugMouse(&u, ~round & 1, false);
				uzeboxPlugKeyboard(&u, round & 2);
				if (!i) {
					damage((uint8_t*) u.mice, sizeof(u.mice));
					damage((uint8_t*) &u.keyboard, sizeof(u.keyboard));
					uzeboxPlugWifi(&u, round & 4 ? &anyNet : NULL);
					damage((uint8_t*) &u.serial, sizeof(u.serial));
					damage((uint8_t*) &u.wifi, sizeof(u.wifi));
					// The game is likely to leave the port alone, so it is on now and then
					u.s.data[0xC1] = (uint8_t) (round & 8 ? 0x18 : u.s.data[0xC1]);
				}
				snesMouseMove(&u.mice[round & 1], (int) pick(60000) - 30000, (int) pick(60000) - 30000, pick(4));
			}
			if (ardu) {
				if (!i && linked) {
					b.s = other;
					damage((uint8_t*) &b.s, bytes);
					// Both use the bus now, whatever the game does
					a.s.data[0xBC] = b.s.data[0xBC] = 0xC5;
					damage((uint8_t*) &a.twi, sizeof(a.twi));
					damage((uint8_t*) &b.twi, sizeof(b.twi));
					arduboyLoaded(&b);
				}
				if (!i) {
					arduboyLoaded(&a);
				}
				if (!i && linked && a.s.frameStart != b.s.frameStart) {
					// As the core does with these
					b.s = a.s;
					arduboyLink(&a, &b);
				}
				if (linked) {
					arduboyRunLinked(&a, &b, (uint8_t) pick(256), (uint8_t) pick(256));
				} else {
					arduboyRun(&a, (uint8_t) pick(256));
				}
				ssdPicture(&a.s.display, i * 4, picture);
			} else {
				if (!i) {
					uzeboxLoaded(&u);
				}
				uint16_t const pads[2] = { (uint16_t) pick(4096), 0 };
				uint8_t held[16];
				for (unsigned k = 0; k < sizeof(held); k++) {
					held[k] = (uint8_t) pick(256);
				}
				uzeKeyboardFrame(&u.keyboard, held);
				uzeboxRun(&u, pads);
			}
		}
		double const took = seconds() - before;
		slowest = took > slowest ? took : slowest;
	}
	printf("seed %s: %u damaged states, all safe; the slowest three frames took %.2f s\n", argv[2], round, slowest);
	free(good);
	cartFree(&cart);
	return 0;
}
