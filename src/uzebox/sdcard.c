/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "uzebox/sdcard.h"
#include "avr/loaded.h"

#include <zlib.h>

enum { IDLE, READ_WAIT, READ_DATA, READ_CRC, REGISTER_WAIT, REGISTER_DATA, REGISTER_CRC, WRITE_WAIT, WRITE_DATA, BUSY, PHASES };
enum { R_IDLE = 1, R_ILLEGAL = 4, R_CRC = 8, R_ADDRESS = 0x20, R_PARAMETER = 0x40 };
enum { TOKEN = 0xFE, TOKEN_MANY = 0xFC, TOKEN_STOP = 0xFD };
// Bytes before a block that is read, and while one is written. A card may take from none to many.
enum { READ_GAP = 4, WRITE_BUSY = 64 };

void sdImageMake(struct SdImage* image, const uint8_t* bytes, size_t size, uint32_t sectors) {
	*image = (struct SdImage) { bytes, size, sectors, 0 };
	if (sectors) {
		uint32_t const mark = (uint32_t) crc32(crc32(0, (const Bytef*) &sectors, 4), bytes, (uInt) size);
		image->mark = mark ? mark : 1;
	}
}

// ---- Its sectors

static unsigned changedCount(const struct SdImage* image, const struct SdChanges* changes) {
	return changes->mark != image->mark ? 0 : changes->used > SD_CHANGED_MOST ? SD_CHANGED_MOST : changes->used;
}

static uint8_t* changed(const struct SdImage* image, struct SdChanges* changes, uint32_t sector) {
	for (unsigned i = changedCount(image, changes); i--;) {
		if (changes->list[i].sector == sector) {
			return changes->list[i].bytes;
		}
	}
	return NULL;
}

static uint8_t cardByte(const struct SdImage* image, struct SdChanges* changes, uint32_t address) {
	const uint8_t* const own = changed(image, changes, address / SD_SECTOR);
	return own ? own[address % SD_SECTOR] : address < image->size ? image->bytes[address] : 0;
}

static bool writeSector(const struct SdImage* image, struct SdChanges* changes, uint32_t sector, const uint8_t* bytes) {
	uint8_t* to = changed(image, changes, sector);
	if (!to) {
		unsigned const n = changedCount(image, changes);
		if (n == SD_CHANGED_MOST) {
			return false;
		}
		changes->mark = image->mark;
		changes->used = n + 1;
		changes->list[n].sector = sector;
		to = changes->list[n].bytes;
	}
	memcpy(to, bytes, SD_SECTOR);
	return true;
}

// ---- Checks (4.5)

static uint8_t crc7(const uint8_t* p, unsigned n) {
	uint8_t crc = 0;
	while (n--) {
		crc ^= *p++;
		for (unsigned i = 0; i < 8; i++) {
			crc = (uint8_t) (crc & 0x80 ? (crc << 1) ^ 0x12 : crc << 1);
		}
	}
	return crc | 1;
}

static uint16_t crc16(uint16_t crc, uint8_t v) {
	crc ^= (uint16_t) (v << 8);
	for (unsigned i = 0; i < 8; i++) {
		crc = (uint16_t) (crc & 0x8000 ? (crc << 1) ^ 0x1021 : crc << 1);
	}
	return crc;
}

// ---- Commands

void sdPowerUp(struct SdCard* c) {
	memset(c, 0, sizeof(*c));
	c->length = SD_SECTOR;
}

void sdSelect(struct SdCard* c, bool selected) {
	if (selected != c->selected) {
		c->commandCount = 0;
		c->selected = selected;
	}
}

static void answer(struct SdCard* c, uint8_t v) {
	c->out[c->outCount++] = v;
}

static void sendRegister(struct SdCard* c, unsigned length) {
	c->phase = REGISTER_WAIT;
	c->wait = READ_GAP;
	c->address = length;
}

static void putBits(uint8_t* reg, unsigned high, unsigned low, unsigned v) {
	for (unsigned i = low; i <= high; i++, v >>= 1) {
		reg[15 - i / 8] |= (uint8_t) ((v & 1) << i % 8);
	}
}

static void makeCsd(uint8_t* reg, uint32_t sectors) {
	putBits(reg, 119, 112, 0x26);  // 1.5 ms to a block
	putBits(reg, 103, 96, 0x32);   // 25 MHz
	putBits(reg, 95, 84, 0x115);   // reads, writes and the application's commands
	putBits(reg, 83, 80, 9);       // 512 bytes
	putBits(reg, 79, 79, 1);       // parts of a block can be read
	putBits(reg, 73, 62, sectors / 512 - 1);
	putBits(reg, 61, 50, 0xDB6);
	putBits(reg, 49, 47, 7);
	putBits(reg, 46, 46, 1);
	putBits(reg, 45, 39, 0x7F);
	putBits(reg, 28, 26, 2);
	putBits(reg, 25, 22, 9);
	reg[15] = crc7(reg, 15);
}

static void execute(struct SdCard* c, const struct SdImage* image) {
	uint8_t const index = c->command[0] & 0x3F;
	uint32_t const argument = (uint32_t) c->command[1] << 24 | c->command[2] << 16 | c->command[3] << 8 | c->command[4];
	bool const good = crc7(c->command, 5) == c->command[5];
	bool const application = c->application;
	c->commandCount = 0;
	if (!c->spi && (index || !good)) {
		return;  // until CMD0 it listens for the SD bus
	}
	bool const stopped = c->phase == READ_WAIT || c->phase == READ_DATA || c->phase == READ_CRC;
	c->phase = IDLE;
	c->application = false;
	// The answer comes a byte after the command: the kernel's own driver doesn't look at the first
	c->outAt = c->outCount = 0;
	answer(c, 0xFF);
	if (index == 12) {
		answer(c, 0xFF);
	}
	uint8_t const idle = c->idle ? R_IDLE : 0;
	if ((c->checks || index == 8) && !good) {
		answer(c, idle | R_CRC);
		return;
	}
	bool const early = !index || index == 1 || index == 8 || index == 55 || index == 58 || index == 59 || (application && index == 41);
	if (c->idle && !early) {
		answer(c, idle | R_ILLEGAL);
		return;
	}
	if (application) {
		switch (index) {
		case 13:
			memset(c->reg, 0, sizeof(c->reg));
			answer(c, 0);
			answer(c, 0);
			sendRegister(c, 64);
			return;
		case 22:
			for (unsigned i = 0; i < 4; i++) {
				c->reg[i] = (uint8_t) (c->written >> 8 * (3 - i));
			}
			answer(c, 0);
			sendRegister(c, 4);
			return;
		case 23: case 42:
			answer(c, 0);
			return;
		case 41:
			break;
		case 51: {
			// Version 2.00, one and four bits wide
			static const uint8_t scr[8] = { 0x02, 0x05 };
			memcpy(c->reg, scr, 8);
			answer(c, 0);
			sendRegister(c, 8);
			return;
		}
		default:
			break;  // the command without CMD55 (4.3.9)
		}
	}
	switch (index) {
	case 0:
		c->spi = c->idle = true;
		c->checks = false;
		c->tries = 0;
		c->length = SD_SECTOR;
		answer(c, R_IDLE);
		break;
	case 41:
		if (!application) {
			answer(c, idle | R_ILLEGAL);
			break;
		}
		// fall through
	case 1:
		// Still starting up the first time it is asked
		c->idle = c->idle && !c->tries++;
		answer(c, c->idle ? R_IDLE : 0);
		break;
	case 8: {
		// The supply it is told of: only 2.7 to 3.6 V is one it knows
		bool const known = (c->command[3] & 0xF) == 1;
		answer(c, idle);
		answer(c, 0);
		answer(c, 0);
		answer(c, known ? 1 : 0);
		answer(c, c->command[4]);
		break;
	}
	case 9:
		memset(c->reg, 0, sizeof(c->reg));
		makeCsd(c->reg, image->sectors);
		answer(c, 0);
		sendRegister(c, 16);
		break;
	case 10: {
		// No maker's, its name, and made in January 2026
		static const uint8_t cid[15] = { 0, 'A', 'Q', 'A', 'V', 'R', 'S', 'D', 0x10, 0, 0, 0, 1, 0x01, 0xA1 };
		memcpy(c->reg, cid, 15);
		c->reg[15] = crc7(cid, 15);
		answer(c, 0);
		sendRegister(c, 16);
		break;
	}
	case 12:
		answer(c, stopped ? 0 : R_ILLEGAL);
		break;
	case 13:
		answer(c, 0);
		answer(c, 0);
		break;
	case 16:
		if (!argument || argument > SD_SECTOR) {
			answer(c, R_PARAMETER);
			break;
		}
		c->length = (uint16_t) argument;
		answer(c, 0);
		break;
	case 17: case 18: case 24: case 25: {
		bool const write = index >= 24;
		unsigned const length = write ? SD_SECTOR : c->length;
		if (argument / SD_SECTOR >= image->sectors) {
			answer(c, R_PARAMETER);
			break;
		}
		// Part of a block can be read, not written, and neither crosses into the next
		if (argument % SD_SECTOR + length > SD_SECTOR) {
			answer(c, R_ADDRESS);
			break;
		}
		c->address = argument;
		c->many = index == 18 || index == 25;
		c->count = 0;
		c->phase = write ? WRITE_WAIT : READ_WAIT;
		c->wait = READ_GAP;
		if (write) {
			c->written = 0;
		}
		answer(c, 0);
		break;
	}
	case 55:
		c->application = true;
		answer(c, idle);
		break;
	case 58:
		// Powered up unless it is still starting, not high capacity, 2.7 to 3.6 V
		answer(c, idle);
		answer(c, c->idle ? 0 : 0x80);
		answer(c, 0xFF);
		answer(c, 0x80);
		answer(c, 0);
		break;
	case 59:
		c->checks = argument & 1;
		answer(c, idle);
		break;
	default:
		answer(c, idle | R_ILLEGAL);
		break;
	}
}

// ---- Its bytes

// What it sends next, whatever comes in
static uint8_t send(struct SdCard* c, const struct SdImage* image, struct SdChanges* changes) {
	if (c->outAt < c->outCount) {
		return c->out[c->outAt++];
	}
	switch (c->phase) {
	case READ_WAIT:
	case REGISTER_WAIT:
		if (c->wait) {
			c->wait--;
			return 0xFF;
		}
		c->phase++;
		c->count = 0;
		c->crc = 0;
		return TOKEN;
	case READ_DATA:
	case REGISTER_DATA: {
		bool const reg = c->phase == REGISTER_DATA;
		uint8_t const v = reg ? c->reg[c->count] : cardByte(image, changes, c->address + c->count);
		c->crc = crc16(c->crc, v);
		if (++c->count == (reg ? c->address : c->length)) {
			c->phase++;
			c->count = 0;
		}
		return v;
	}
	case READ_CRC:
	case REGISTER_CRC: {
		uint8_t const v = (uint8_t) (c->count ? c->crc : c->crc >> 8);
		if (c->count++) {
			bool const more = c->phase == READ_CRC && c->many;
			c->phase = IDLE;
			if (more) {
				c->address += c->length;
				if (c->address / SD_SECTOR < image->sectors) {
					c->phase = READ_WAIT;
					c->wait = READ_GAP;
				}
			}
		}
		return v;
	}
	case BUSY:
		if (c->wait) {
			c->wait--;
			return 0;
		}
		c->phase = c->many ? WRITE_WAIT : IDLE;
		return 0xFF;
	default:
		return 0xFF;
	}
}

static void blockWritten(struct SdCard* c, const struct SdImage* image, struct SdChanges* changes) {
	uint16_t crc = 0;
	for (unsigned i = 0; i < SD_SECTOR; i++) {
		crc = crc16(crc, c->block[i]);
	}
	c->outAt = c->outCount = 0;
	if (c->checks && crc != (c->block[SD_SECTOR] << 8 | c->block[SD_SECTOR + 1])) {
		answer(c, 0xEB);
	} else if (c->address / SD_SECTOR >= image->sectors || !writeSector(image, changes, c->address / SD_SECTOR, c->block)) {
		answer(c, 0xED);
	} else {
		answer(c, 0xE5);
		c->address += SD_SECTOR;
		c->written++;
	}
	c->phase = BUSY;
	c->wait = WRITE_BUSY;
}

uint8_t sdByte(struct SdCard* c, const struct SdImage* image, struct SdChanges* changes, uint8_t in) {
	if (!c->selected || !image->sectors) {
		return 0xFF;
	}
	bool const answering = c->outAt < c->outCount;
	uint8_t const phase = c->phase;
	uint8_t const out = send(c, image, changes);
	if (phase == WRITE_DATA) {
		c->block[c->count++] = in;
		if (c->count == SD_SECTOR + 2) {
			blockWritten(c, image, changes);
		}
		return out;
	}
	if (phase == BUSY) {
		return out;  // it takes nothing meanwhile
	}
	if (phase == WRITE_WAIT && !answering && !c->commandCount) {
		if (in == (c->many ? TOKEN_MANY : TOKEN)) {
			c->phase = WRITE_DATA;
			c->count = 0;
			return out;
		}
		if (c->many && in == TOKEN_STOP) {
			c->many = false;
			c->phase = BUSY;
			c->wait = WRITE_BUSY;
			c->outAt = c->outCount = 0;
			answer(c, 0xFF);
			return out;
		}
	}
	// A command begins with 01
	if (c->commandCount || (in & 0xC0) == 0x40) {
		c->command[c->commandCount++] = in;
		if (c->commandCount == 6) {
			execute(c, image);
		}
	}
	return out;
}

void sdLoaded(struct SdCard* c) {
	loadedBool(&c->selected);
	loadedBool(&c->spi);
	loadedBool(&c->idle);
	loadedBool(&c->checks);
	loadedBool(&c->application);
	loadedBool(&c->many);
	c->phase = c->phase < PHASES ? c->phase : IDLE;
	c->commandCount = c->commandCount < 6 ? c->commandCount : 0;
	c->outCount = c->outCount <= sizeof(c->out) ? c->outCount : 0;
	c->length = c->length && c->length <= SD_SECTOR ? c->length : SD_SECTOR;
	// What each phase counts to
	bool const reg = c->phase == REGISTER_WAIT || c->phase == REGISTER_DATA;
	unsigned const most = c->phase == READ_DATA ? c->length : c->phase == REGISTER_DATA ? c->address : c->phase == WRITE_DATA ? SD_SECTOR + 2 : 2;
	if ((reg && (!c->address || c->address > sizeof(c->reg))) || c->count >= most) {
		c->count = 0;
		c->phase = c->phase == READ_WAIT || c->phase == WRITE_WAIT || c->phase == BUSY ? c->phase : IDLE;
	}
}
