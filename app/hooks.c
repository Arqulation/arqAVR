/* Copyright (c) 2026 Magnominus
 * SPDX-License-Identifier: GPL-2.0-or-later */

// What this emulator adds to the shared app (app-hooks.h has what each hook is for).

#include "app-hooks.h"
#include "rc_consoles.h"

#include <string.h>

static uint32_t cheevosConsole(const uint8_t* data, size_t size) {
	return size > 6 && !memcmp(data, "UZEBOX", 6) ? RC_CONSOLE_UZEBOX : RC_CONSOLE_ARDUBOY;
}

const struct AppHooks appHooks = {
	.cheevosConsole = cheevosConsole,
};
