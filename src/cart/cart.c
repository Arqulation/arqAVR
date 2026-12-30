/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "cart/card.h"
#include "cart/cart.h"

#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <zlib.h>

#define ARDUBOY_FLASH 0x8000
#define UZEBOX_FLASH 0x10000
// The .uze header, and the most a file in a package may unpack to (the FX's chip is 16 MiB)
#define UZE_HEADER 512
#define MEMBER_MOST (16u << 20)
// The most the files on an SD card may come to, and the sizes a card image may have
#define CARD_MOST (256u << 20)
#define CARD_LEAST (256u << 10)
#define CARD_IMAGE_MOST (1u << 30)

static uint32_t le16(const uint8_t* p) {
	return p[0] | p[1] << 8;
}

static uint32_t le32(const uint8_t* p) {
	return le16(p) | le16(p + 2) << 16;
}

// ---- .zip, read from memory (an .arduboy is one too, and is itself found inside a .zip)

struct Zip {
	const uint8_t* data;
	size_t size;
	size_t directory;
	unsigned count;
};

struct Member {
	const char* name;  // not terminated
	size_t nameLength;
	unsigned method;
	uint32_t crc, packed, size, header;
};

static bool zipOpen(struct Zip* z, const uint8_t* data, size_t size) {
	if (size < 22 || memcmp(data, "PK\3\4", 4)) {
		return false;
	}
	// The end record is last, before a comment of up to 64K
	for (size_t at = size - 22;; at--) {
		if (!memcmp(data + at, "PK\5\6", 4)) {
			*z = (struct Zip) { data, size, le32(data + at + 16), le16(data + at + 10) };
			return z->directory < at;
		}
		if (!at || size - at > 22 + 0xFFFF) {
			return false;
		}
	}
}

// The member at *at in the directory, *at moved to the next; false when the directory is damaged.
static bool zipNext(const struct Zip* z, size_t* at, struct Member* m) {
	if (*at > z->size || z->size - *at < 46 || memcmp(z->data + *at, "PK\1\2", 4)) {
		return false;
	}
	const uint8_t* const p = z->data + *at;
	size_t const length = 46 + (size_t) le16(p + 28) + le16(p + 30) + le16(p + 32);
	if (z->size - *at < length) {
		return false;
	}
	*m = (struct Member) { (const char*) p + 46, le16(p + 28), le16(p + 10), le32(p + 16), le32(p + 20), le32(p + 24),
		le32(p + 42) };
	*at += length;
	return true;
}

// The member unpacked, with a zero after it, for the caller to free; NULL when it's damaged.
static uint8_t* zipRead(const struct Zip* z, const struct Member* m) {
	if (m->header > z->size || z->size - m->header < 30 || memcmp(z->data + m->header, "PK\3\4", 4) || m->size > MEMBER_MOST) {
		return NULL;
	}
	size_t const start = (size_t) m->header + 30 + le16(z->data + m->header + 26) + le16(z->data + m->header + 28);
	if (start > z->size || z->size - start < m->packed) {
		return NULL;
	}
	uint8_t* const out = malloc((size_t) m->size + 1);
	if (!out) {
		return NULL;
	}
	bool good = false;
	if (m->method == 0 && m->packed == m->size) {
		memcpy(out, z->data + start, m->size);
		good = true;
	} else if (m->method == 8) {
		z_stream s = { .next_in = (Bytef*) (z->data + start), .avail_in = m->packed, .next_out = out, .avail_out = m->size + 1 };
		if (inflateInit2(&s, -MAX_WBITS) == Z_OK) {
			good = inflate(&s, Z_FINISH) == Z_STREAM_END && s.total_out == m->size;
			inflateEnd(&s);
		}
	}
	if (!good || crc32(0, out, m->size) != m->crc) {
		free(out);
		return NULL;
	}
	out[m->size] = 0;
	return out;
}

static bool nameIs(const struct Member* m, const char* name) {
	size_t const n = strlen(name);
	return m->nameLength == n && !strncasecmp(m->name, name, n);
}

static bool nameEnds(const struct Member* m, const char* end) {
	size_t const n = strlen(end);
	return m->nameLength >= n && !strncasecmp(m->name + m->nameLength - n, end, n);
}

// The first member named name, or whose name ends with it when ending is set
static bool zipFind(const struct Zip* z, const char* name, bool ending, struct Member* m) {
	size_t at = z->directory;
	for (unsigned i = 0; i < z->count && zipNext(z, &at, m); i++) {
		if (ending ? nameEnds(m, name) : nameIs(m, name)) {
			return true;
		}
	}
	return false;
}

// ---- Intel HEX

static int hexByte(const uint8_t* p) {
	int v = 0;
	for (int i = 0; i < 2; i++) {
		int const c = p[i], lower = c | 0x20;
		if (c >= '0' && c <= '9') {
			v = v << 4 | (c - '0');
		} else if (lower >= 'a' && lower <= 'f') {
			v = v << 4 | (lower - 'a' + 10);
		} else {
			return -1;
		}
	}
	return v;
}

static bool readHex(struct Cart* cart, const uint8_t* data, size_t size, const char** error) {
	uint32_t base = 0;
	bool any = false;
	for (size_t at = 0; at < size;) {
		if (data[at] != ':') {
			// Between records: the line's end, or text some tools leave
			at++;
			continue;
		}
		at++;
		uint8_t record[5 + 255];
		unsigned length = 5, sum = 0;
		for (unsigned i = 0; i < length; i++, at += 2) {
			int const b = size - at >= 2 ? hexByte(data + at) : -1;
			if (b < 0) {
				*error = "a record of its Intel HEX is cut short";
				return false;
			}
			record[i] = (uint8_t) b;
			sum += (unsigned) b;
			if (!i) {
				length += (unsigned) b;
			}
		}
		if (sum & 0xFF) {
			*error = "a record of its Intel HEX has a wrong checksum";
			return false;
		}
		unsigned const count = record[0];
		uint32_t const address = record[1] << 8 | record[2];
		switch (record[3]) {
		case 0:
			for (unsigned i = 0; i < count; i++) {
				uint32_t const to = base + ((address + i) & 0xFFFF);
				if (to >= cart->flashSize) {
					*error = "its program is larger than the chip's flash";
					return false;
				}
				cart->flash[to] = record[4 + i];
				if (to >= cart->programEnd) {
					cart->programEnd = to + 1;
				}
				any = true;
			}
			break;
		case 1:
			at = size;
			break;
		case 2:
		case 4:
			if (count != 2) {
				*error = "an address record of its Intel HEX is damaged";
				return false;
			}
			base = (uint32_t) (record[4] << 8 | record[5]) << (record[3] == 2 ? 4 : 16);
			break;
		default:
			// 3 and 5 give a start address, which the AVR has no use for
			break;
		}
	}
	if (!any) {
		*error = "it has no Intel HEX records";
	}
	return any;
}

// A .hex doesn't say which machine it is for. The Uzebox's chip has 28 vectors, each a JMP, where the Arduboy's has
// 43 (ATmega644 data sheet, table 10-1; ATmega32U4, table 9-1), and twice the flash.
static bool readLooseHex(struct Cart* cart, const uint8_t* data, size_t size, const char** error) {
	cart->flashSize = UZEBOX_FLASH;
	if (!readHex(cart, data, size, error)) {
		return false;
	}
	unsigned vectors = 0;
	while (vectors < 43 && (cart->flash[4 * vectors] & 0xFE) == 0x0C && (cart->flash[4 * vectors + 1] & 0xFE) == 0x94) {
		vectors++;
	}
	if (vectors == 28 || cart->programEnd > ARDUBOY_FLASH) {
		cart->machine = CART_UZEBOX;
	} else {
		cart->flashSize = ARDUBOY_FLASH;
	}
	return true;
}

static bool looksHex(const uint8_t* data, size_t size) {
	size_t at = 0;
	while (at < size && at < 64 && (data[at] == '\r' || data[at] == '\n' || data[at] == ' ')) {
		at++;
	}
	return size - at >= 11 && data[at] == ':' && hexByte(data + at + 1) >= 0;
}

// ---- .uze

static bool readUze(struct Cart* cart, const uint8_t* data, size_t size, const char** error) {
	uint32_t const program = le32(data + 8);
	if (!program || program > UZEBOX_FLASH || program > size - UZE_HEADER) {
		*error = "its .uze header gives a wrong size";
		return false;
	}
	if (crc32(0, data + UZE_HEADER, program) != le32(data + 0x14E)) {
		*error = "its program doesn't match its .uze header's checksum";
		return false;
	}
	cart->machine = CART_UZEBOX;
	cart->flashSize = UZEBOX_FLASH;
	memcpy(cart->flash, data + UZE_HEADER, program);
	cart->programEnd = program;
	cart->mouse = data[0x193] & 1;
	cart->turns = data[0x194] & 1 ? 1 : data[0x194] & 2 ? 2 : data[0x194] & 4 ? 3 : 0;
	cart->mirror = data[0x194] >> 3 & 3;
	return true;
}

// Whether a .uze has more than its program: files packed in after it, which the game reads from itself on the card
static bool carriesFiles(const uint8_t* data, size_t size) {
	if (size <= UZE_HEADER || memcmp(data, "UZEBOX", 6)) {
		return false;
	}
	uint32_t const program = le32(data + 8);
	for (size_t i = UZE_HEADER + (size_t) program; i < size; i++) {
		if (data[i] && data[i] != 0xFF) {
			return true;
		}
	}
	return false;
}

// ---- .arduboy: a .zip with an info.json that lists the game's builds

// Just enough JSON for info.json: the end of the value at p (strings, nested objects and arrays).
static const char* jsonSkip(const char* p) {
	int depth = 0;
	bool string = false;
	for (; *p; p++) {
		if (string) {
			if (*p == '\\' && p[1]) {
				p++;
			} else if (*p == '"') {
				string = false;
				if (!depth) {
					return p + 1;
				}
			}
		} else if (*p == '"') {
			string = true;
		} else if (*p == '{' || *p == '[') {
			depth++;
		} else if (*p == '}' || *p == ']') {
			if (!depth) {
				return p;
			}
			if (!--depth) {
				return p + 1;
			}
		} else if (*p == ',' && !depth) {
			return p;
		}
	}
	return p;
}

static const char* jsonSpace(const char* p) {
	return p + strspn(p, " \t\r\n");
}

// The value of key in the object at p, NULL without one.
static const char* jsonField(const char* p, const char* key) {
	p = jsonSpace(p);
	if (*p != '{') {
		return NULL;
	}
	size_t const n = strlen(key);
	for (p = jsonSpace(p + 1); *p == '"';) {
		const char* const name = p + 1;
		p = jsonSkip(p);
		bool const it = (size_t) (p - name) == n + 1 && !strncmp(name, key, n);
		p = jsonSpace(p);
		if (*p != ':') {
			return NULL;
		}
		p = jsonSpace(p + 1);
		if (it) {
			return p;
		}
		p = jsonSpace(jsonSkip(p));
		if (*p == ',') {
			p = jsonSpace(p + 1);
		}
	}
	return NULL;
}

// The string in the object at p's key, its simple escapes undone; false without one that fits.
static bool jsonString(const char* p, const char* key, char* out, size_t size) {
	p = jsonField(p, key);
	if (!p || *p != '"') {
		return false;
	}
	size_t n = 0;
	for (p++; *p && *p != '"'; p++) {
		if (*p == '\\' && p[1]) {
			p++;
		}
		if (n + 1 >= size) {
			return false;
		}
		out[n++] = *p;
	}
	out[n] = 0;
	return n > 0;
}

static uint8_t* packageFile(const struct Zip* z, const char* build, const char* key, size_t* size) {
	char name[256];
	struct Member m;
	if (!jsonString(build, key, name, sizeof(name)) || !zipFind(z, name, false, &m)) {
		return NULL;
	}
	uint8_t* const data = zipRead(z, &m);
	*size = data ? m.size : 0;
	return data;
}

static bool miniFirst;

static bool readPackage(struct Cart* cart, const struct Zip* z, const struct Member* info, const char** error) {
	char* const json = (char*) zipRead(z, info);
	if (!json) {
		*error = "its info.json is damaged";
		return false;
	}
	// The build for the FX, which has everything the first Arduboy has, then the first Arduboy's, then
	// whatever is first. The Mini's before all of them for a link: the others' FX flash is on one of its pins.
	const char* best = NULL;
	int bestRank = 0;
	const char* p = jsonField(json, "binaries");
	if (p && *p == '[') {
		for (p = jsonSpace(p + 1); *p == '{';) {
			char device[64] = "";
			jsonString(p, "device", device, sizeof(device));
			bool const mini = !strcasecmp(device, "ArduboyMini");
			int const rank = mini && miniFirst ? 4 : !strcasecmp(device, "ArduboyFX") ? 3 : !strcasecmp(device, "Arduboy") ? 2 : 1;
			if (rank > bestRank) {
				best = p;
				bestRank = rank;
				cart->mini = mini;
			}
			p = jsonSpace(jsonSkip(p));
			if (*p == ',') {
				p = jsonSpace(p + 1);
			}
		}
	}
	bool good = false;
	size_t size = 0;
	uint8_t* const program = best ? packageFile(z, best, "filename", &size) : NULL;
	if (program) {
		good = readHex(cart, program, size, error);
		if (good) {
			cart->fxData = packageFile(z, best, "flashdata", &cart->fxDataSize);
			cart->fxSave = packageFile(z, best, "flashsave", &cart->fxSaveSize);
		}
	} else {
		*error = "its package has no program that can be read";
	}
	free(program);
	free(json);
	return good;
}

// ----

// Files that come with a game but aren't for it
static bool forReading(const struct Member* m) {
	static const char* const ends[] = { ".txt", ".md", ".nfo", ".diz", ".pdf", ".htm", ".html", ".url", ".png", ".jpg", ".jpeg", ".gif" };
	for (unsigned i = 0; i < sizeof(ends) / sizeof(*ends); i++) {
		if (nameEnds(m, ends[i])) {
			return true;
		}
	}
	return false;
}

// The files zipped with a Uzebox game are its SD card, with the game. Other games and texts go on it too, but
// don't make one of themselves, and nor does the game unless it has files in it.
static void readCard(struct Cart* cart, const struct Zip* z, const struct Member* game) {
	static struct CardFile files[CARD_FILES_MOST];
	unsigned count = 0;
	size_t total = 0;
	bool wanted = false;
	size_t at = z->directory;
	struct Member m;
	for (unsigned i = 0; i < z->count && count < CARD_FILES_MOST && zipNext(z, &at, &m); i++) {
		const char* name = m.name;
		for (size_t k = 0; k < m.nameLength; k++) {
			name = m.name[k] == '/' ? m.name + k + 1 : name;
		}
		// Not folders, nor the hidden files a Mac adds
		if (name == m.name + m.nameLength || *name == '.' || m.size > CARD_MOST - total) {
			continue;
		}
		uint8_t* const bytes = zipRead(z, &m);
		if (bytes) {
			files[count++] = (struct CardFile) { m.name, m.nameLength, bytes, m.size };
			total += m.size;
			wanted |= m.header == game->header ? carriesFiles(bytes, m.size) : !forReading(&m) && !nameEnds(&m, ".uze") && !nameEnds(&m, ".hex") && !nameEnds(&m, ".arduboy");
		}
	}
	if (wanted) {
		cart->card = cardMake(files, count, &cart->cardSize, &cart->cardSectors);
	}
	while (count) {
		free((void*) files[--count].bytes);
	}
}

static bool readAny(struct Cart* cart, const uint8_t* data, size_t size, const char* wanted, int depth, const char** error) {
	if (size > UZE_HEADER && !memcmp(data, "UZEBOX", 6)) {
		return readUze(cart, data, size, error);
	}
	struct Zip z;
	if (zipOpen(&z, data, size)) {
		struct Member m;
		if (zipFind(&z, "info.json", false, &m)) {
			return readPackage(cart, &z, &m, error);
		}
		bool const found = (wanted && zipFind(&z, wanted, false, &m)) || zipFind(&z, ".arduboy", true, &m) ||
			zipFind(&z, ".uze", true, &m) || zipFind(&z, ".hex", true, &m);
		if (!found || depth) {
			*error = "no game was found in the archive";
			return false;
		}
		uint8_t* const inner = zipRead(&z, &m);
		if (!inner) {
			*error = "the game in the archive is damaged";
			return false;
		}
		struct Member const game = m;
		bool const good = readAny(cart, inner, m.size, NULL, depth + 1, error);
		free(inner);
		// An FX game's data, beside its program
		if (good && cart->machine == CART_ARDUBOY && !cart->fxData) {
			if (zipFind(&z, "fxdata.bin", true, &m)) {
				cart->fxData = zipRead(&z, &m);
				cart->fxDataSize = cart->fxData ? m.size : 0;
			}
			if (zipFind(&z, "fxsave.bin", true, &m)) {
				cart->fxSave = zipRead(&z, &m);
				cart->fxSaveSize = cart->fxSave ? m.size : 0;
			}
		}
		if (good && cart->machine == CART_UZEBOX) {
			readCard(cart, &z, &game);
		}
		return good;
	}
	if (looksHex(data, size)) {
		return readLooseHex(cart, data, size, error);
	}
	*error = "it isn't a .hex, .arduboy or .uze game";
	return false;
}

void cartPreferMini(bool mini) {
	miniFirst = mini;
}

bool cartLoad(struct Cart* cart, const uint8_t* data, size_t size, const char* wanted, const char** error) {
	memset(cart, 0, sizeof(*cart));
	memset(cart->flash, 0xFF, sizeof(cart->flash));
	cart->machine = CART_ARDUBOY;
	cart->flashSize = ARDUBOY_FLASH;
	*error = NULL;
	if (!readAny(cart, data, size, wanted, 0, error)) {
		cartFree(cart);
		return false;
	}
	return true;
}

bool cartGiveFx(struct Cart* cart, const uint8_t* data, size_t size) {
	if (cart->machine != CART_ARDUBOY || !size || size > MEMBER_MOST) {
		return false;
	}
	uint8_t* const copy = malloc(size);
	if (!copy) {
		return false;
	}
	memcpy(copy, data, size);
	free(cart->fxData);
	cart->fxData = copy;
	cart->fxDataSize = size;
	return true;
}

bool cartGiveCard(struct Cart* cart, uint8_t* image, size_t size) {
	// The card's size register counts in steps of 256 KiB
	if (cart->machine != CART_UZEBOX || size < CARD_LEAST || size > CARD_IMAGE_MOST) {
		return false;
	}
	free(cart->card);
	cart->card = image;
	cart->cardSize = size;
	cart->cardSectors = (uint32_t) ((size + CARD_LEAST - 1) / CARD_LEAST * (CARD_LEAST / 512));
	return true;
}

void cartGiveItself(struct Cart* cart, const char* name, const uint8_t* data, size_t size) {
	if (cart->machine == CART_UZEBOX && !cart->card && size <= CARD_MOST && carriesFiles(data, size)) {
		struct CardFile const file = { name, strlen(name), data, size };
		cart->card = cardMake(&file, 1, &cart->cardSize, &cart->cardSectors);
	}
}

void cartFree(struct Cart* cart) {
	free(cart->fxData);
	free(cart->fxSave);
	free(cart->card);
	cart->fxData = cart->fxSave = cart->card = NULL;
	cart->fxDataSize = cart->fxSaveSize = cart->cardSize = 0;
	cart->cardSectors = 0;
}
