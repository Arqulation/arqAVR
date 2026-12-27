/* Copyright (c) 2026 Magnominus
 * SPDX-License-Identifier: GPL-2.0-or-later */

// What this emulator adds to the shared app (app-hooks.h has what each hook is for).

#include "app-hooks.h"
#include "rc_consoles.h"
#include "rc_hash.h"

#include <string.h>

static uint32_t cheevosConsole(const uint8_t* data, size_t size) {
	return size > 6 && !memcmp(data, "UZEBOX", 6) ? RC_CONSOLE_UZEBOX : RC_CONSOLE_ARDUBOY;
}

// An .arduboy package is a zip, and RetroAchievements hashes the .hex and .bin files in it. rcheevos reads one
// only from a file, so this gives it the data as one.
static struct {
	const uint8_t* data;
	size_t size, at;
} package;

static void* packageOpen(const char* path) {
	(void) path;
	package.at = 0;
	return &package;
}

static void packageSeek(void* file, int64_t offset, int origin) {
	(void) file;
	int64_t const from = origin == SEEK_CUR ? (int64_t) package.at : origin == SEEK_END ? (int64_t) package.size : 0;
	int64_t const to = from + offset;
	package.at = to < 0 ? 0 : (size_t) to;
}

static int64_t packageTell(void* file) {
	(void) file;
	return (int64_t) package.at;
}

static size_t packageRead(void* file, void* out, size_t bytes) {
	(void) file;
	size_t const left = package.at < package.size ? package.size - package.at : 0;
	size_t const n = bytes < left ? bytes : left;
	memcpy(out, package.data + package.at, n);
	package.at += n;
	return n;
}

static void packageClose(void* file) {
	(void) file;
}

static bool cheevosHash(char hash[33], const uint8_t* data, size_t size) {
	if (size < 4 || memcmp(data, "PK\3\4", 4)) {
		return false;
	}
	package.data = data;
	package.size = size;
	rc_hash_iterator_t iterator;
	rc_hash_initialize_iterator(&iterator, "game.arduboy", NULL, 0);
	iterator.callbacks.filereader = (rc_hash_filereader_t) { packageOpen, packageSeek, packageTell, packageRead, packageClose };
	bool const made = rc_hash_generate(hash, RC_CONSOLE_ARDUBOY, &iterator);
	rc_hash_destroy_iterator(&iterator);
	return made;
}

const struct AppHooks appHooks = {
	.cheevosHash = cheevosHash,
	.cheevosConsole = cheevosConsole,
};
