/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef UZEBOX_NET_H
#define UZEBOX_NET_H

// The Wi-Fi adapter's network: this computer's own, by TCP over IPv4. Each connection keeps the last 64K that went each
// way, so a machine put back a little goes through them again without the other side knowing. If it then sends
// something else, the connection is closed.

#include "uzebox/esp8266.h"

// NULL where there is none (Windows)
const struct EspNet* netGet(void);
// Once a frame
void netPoll(void);
void netCloseAll(void);
// The address a game has just asked for, as HOST:PORT, once; or NULL
const char* netAsked(void);

#endif
