/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "arduboy/w25q.h"

#include <string.h>

enum {
	WRITE_STATUS = 0x01, PROGRAM = 0x02, READ = 0x03, WRITE_DISABLE = 0x04, STATUS_1 = 0x05, WRITE_ENABLE = 0x06, FAST_READ = 0x0B,
	STATUS_3 = 0x15, ERASE_SECTOR = 0x20, STATUS_2 = 0x35, ERASE_HALF_BLOCK = 0x52, IDS = 0x90, JEDEC = 0x9F,
	WAKE = 0xAB, SLEEP = 0xB9, ERASE_BLOCK = 0xD8,
};

void w25qFit(struct W25qImage* image, const uint8_t* data, size_t dataSize, const uint8_t* save, size_t saveSize) {
	*image = (struct W25qImage) { 0 };
	if (!data || !dataSize || dataSize > W25Q_SIZE || saveSize > W25Q_SIZE - dataSize) {
		return;
	}
	uint32_t const saveRoom = save ? ((uint32_t) saveSize + W25Q_SECTOR - 1) & ~(W25Q_SECTOR - 1) : 0;
	uint32_t const dataRoom = ((uint32_t) dataSize + 0xFF) & ~0xFFu;
	if (saveRoom + dataRoom > W25Q_SIZE) {
		return;
	}
	image->save = save;
	image->saveSize = save ? (uint32_t) saveSize : 0;
	image->saveAt = W25Q_SIZE - saveRoom;
	image->data = data;
	image->dataSize = (uint32_t) dataSize;
	image->dataAt = W25Q_SIZE - saveRoom - dataRoom;
	image->fitted = true;
}

static uint8_t given(const struct W25qImage* image, uint32_t at) {
	if (at - image->dataAt < image->dataSize) {
		return image->data[at - image->dataAt];
	}
	return at - image->saveAt < image->saveSize ? image->save[at - image->saveAt] : 0xFF;
}

static uint8_t readAt(const struct W25qImage* image, const struct W25qChanged* changed, uint32_t at) {
	uint32_t const sector = at / W25Q_SECTOR + 1;
	for (unsigned i = 0; i < W25Q_CHANGED && changed->sector[i]; i++) {
		if (changed->sector[i] == sector) {
			return changed->bytes[i][at % W25Q_SECTOR];
		}
	}
	return given(image, at);
}

// The sector's own copy, made when it is first changed. NULL when there is no more room.
static uint8_t* writable(const struct W25qImage* image, struct W25qChanged* changed, uint32_t at) {
	uint32_t const sector = at / W25Q_SECTOR + 1;
	for (unsigned i = 0; i < W25Q_CHANGED; i++) {
		if (!changed->sector[i]) {
			changed->sector[i] = sector;
			for (uint32_t k = 0; k < W25Q_SECTOR; k++) {
				changed->bytes[i][k] = given(image, (sector - 1) * W25Q_SECTOR + k);
			}
		}
		if (changed->sector[i] == sector) {
			return changed->bytes[i];
		}
	}
	return NULL;
}

static void erase(const struct W25qImage* image, struct W25qChanged* changed, uint32_t at, uint32_t size) {
	for (uint32_t k = at & ~(size - 1), end = k + size; k < end; k += W25Q_SECTOR) {
		uint8_t* const bytes = writable(image, changed, k);
		if (!bytes) {
			return;
		}
		memset(bytes, 0xFF, W25Q_SECTOR);
	}
}

void w25qSelect(struct W25q* f, const struct W25qImage* image, struct W25qChanged* changed, bool selected, uint64_t now, uint32_t clock) {
	if (f->selected == selected) {
		return;
	}
	f->selected = selected;
	if (selected) {
		f->count = 0;
		return;
	}
	// A write starts as the select rises, if the whole of its command came. The times are the typical ones.
	unsigned tenths = 0;  // of a millisecond
	switch (f->count ? f->command : 0) {
	case WRITE_ENABLE: f->enabled = true; return;
	case WRITE_DISABLE: f->enabled = false; return;
	case SLEEP: f->asleep = true; return;
	case WAKE: f->asleep = false; return;
	case PROGRAM:
		if (f->enabled && f->count > 4) {
			uint8_t* const bytes = writable(image, changed, f->address);
			for (unsigned i = 0; bytes && i < 256; i++) {
				bytes[(f->address & 0xF00) + i] &= f->page[i];
			}
			tenths = 4;
		}
		break;
	case ERASE_SECTOR:
	case ERASE_HALF_BLOCK:
	case ERASE_BLOCK:
		if (f->enabled && f->count == 4) {
			erase(image, changed, f->address, f->command == ERASE_SECTOR ? W25Q_SECTOR : f->command == ERASE_BLOCK ? 0x10000 : 0x8000);
			tenths = f->command == ERASE_SECTOR ? 450 : f->command == ERASE_BLOCK ? 1500 : 1200;
		}
		break;
	}
	if (tenths) {
		f->enabled = false;
		f->busyUntil = now + (uint64_t) clock / 10000 * tenths;
	}
}

uint8_t w25qByte(struct W25q* f, const struct W25qImage* image, const struct W25qChanged* changed, uint8_t in, uint64_t now) {
	uint32_t const n = f->count;
	f->count += n < 0xFFFFFFFF;
	bool const busy = now < f->busyUntil;
	if (!n) {
		// Busy it answers its status only, and powered down it only wakes. 0 is no command
		f->command = (busy && in != STATUS_1 && in != STATUS_2 && in != STATUS_3) || (f->asleep && in != WAKE) ? 0 : in;
		if (in == PROGRAM) {
			memset(f->page, 0xFF, sizeof(f->page));
		}
		return 0xFF;
	}
	switch (f->command) {
	case STATUS_1: return (uint8_t) (busy | f->enabled << 1);
	case STATUS_2: case STATUS_3: return 0;
	case JEDEC: return (const uint8_t[3]) { 0xEF, 0x40, 0x18 }[(n - 1) % 3];
	case WAKE: return n > 3 ? 0x17 : 0xFF;
	case IDS: return n > 3 ? (n & 1 ? 0x17 : 0xEF) : 0xFF;
	case READ: case FAST_READ: case PROGRAM: case ERASE_SECTOR: case ERASE_HALF_BLOCK: case ERASE_BLOCK:
		break;
	default:
		return 0xFF;
	}
	if (n <= 3) {
		f->address = (f->address << 8 | in) & (W25Q_SIZE - 1);
		return 0xFF;
	}
	if (f->command == PROGRAM) {
		// Past the page's end it goes on at its start
		f->page[f->address & 0xFF] = in;
		f->address = (f->address & ~0xFFu) | ((f->address + 1) & 0xFF);
	} else if (f->command == READ || (f->command == FAST_READ && n > 4)) {
		uint8_t const out = readAt(image, changed, f->address);
		f->address = (f->address + 1) & (W25Q_SIZE - 1);
		return out;
	}
	return 0xFF;
}
