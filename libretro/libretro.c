/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "libretro.h"
#include "files.h"
#include "options.h"
#include "cart/cart.h"
#include "arduboy/arduboy.h"
#include "uzebox/uzebox.h"

#include <file/archive_file.h>
#include <file/file_path.h>
#include <lists/string_list.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

// The libretro core: the Arduboy and the Uzebox. The game's file says which it is for (cart.h). The
// core's name comes from CMakeLists.txt (ARQ_NAME).

#define EXTENSIONS "hex|arduboy|uze"

static retro_environment_t environ_cb;
static retro_video_refresh_t video_cb;
static retro_audio_sample_batch_t audio_batch_cb;
static retro_input_poll_t input_poll_cb;
static retro_input_state_t input_state_cb;
static retro_log_printf_t log_cb;

static struct Cart cart;
static bool loaded;
static struct Arduboy arduboy;
static struct Uzebox uzebox;
static uint32_t video[UZEBOX_WIDTH * UZEBOX_HEIGHT];
static uint32_t uzeboxColors[256];

// The sections and their order are Arqulators' (docs/OPTIONS.md), the same in every arq emulator. Keys
// and values stay as they are: saved settings use them.
static struct retro_core_option_v2_definition optionDefinitions[] = {
	{ "arq_avr_arduboy_blend", "Arduboy Flicker Blending", NULL,
		"Some Arduboy games flicker their dots to make greys. This shows each dot as its average over the "
		"display's last few refreshes, so the greys hold still. Auto: 4 refreshes while a game flickers, else "
		"none. More refreshes blur what moves.",
		NULL, "video",
		{ { "auto", "Auto" }, { "disabled", "Off" }, { "2", "2 Refreshes" }, { "3", "3 Refreshes" }, { "4", "4 Refreshes" },
			{ "6", "6 Refreshes" }, { "8", "8 Refreshes" }, { NULL, NULL } },
		"auto" },
	{ NULL, NULL, NULL, NULL, NULL, NULL, { { NULL, NULL } }, NULL },
};

static struct retro_core_option_v2_category categories[] = {
	{ "video", "Video", "How the Arduboy's display looks to the eye." },
	{ NULL, NULL, NULL },
};

static struct retro_core_options_v2 options = { categories, optionDefinitions };

void retro_set_environment(retro_environment_t cb) {
	environ_cb = cb;
	static const struct retro_controller_description pads[] = {
		{ "Pad", RETRO_DEVICE_JOYPAD },
	};
	static const struct retro_controller_info info[] = {
		{ pads, 1 }, { pads, 1 }, { NULL, 0 },
	};
	cb(RETRO_ENVIRONMENT_SET_CONTROLLER_INFO, (void*) info);
	optionsGive(cb, &options);
	arqVfsSetup(cb);
}

void retro_set_video_refresh(retro_video_refresh_t cb) {
	video_cb = cb;
}

void retro_set_audio_sample(retro_audio_sample_t cb) {
	(void) cb;
}

void retro_set_audio_sample_batch(retro_audio_sample_batch_t cb) {
	audio_batch_cb = cb;
}

void retro_set_input_poll(retro_input_poll_t cb) {
	input_poll_cb = cb;
}

void retro_set_input_state(retro_input_state_t cb) {
	input_state_cb = cb;
}

void retro_init(void) {
	struct retro_log_callback log;
	log_cb = environ_cb(RETRO_ENVIRONMENT_GET_LOG_INTERFACE, &log) ? log.log : NULL;
	// The port's levels spread over 0 to 255; the resistors' own come with milestone 2
	for (unsigned i = 0; i < 256; i++) {
		uzeboxColors[i] = (i & 7) * 255 / 7 << 16 | (i >> 3 & 7) * 255 / 7 << 8 | (i >> 6) * 255 / 3;
	}
}

void retro_deinit(void) {
}

unsigned retro_api_version(void) {
	return RETRO_API_VERSION;
}

void retro_get_system_info(struct retro_system_info* info) {
	memset(info, 0, sizeof(*info));
	info->library_name = ARQ_NAME;
	info->library_version = ARQ_VERSION;
	info->valid_extensions = EXTENSIONS;
	info->need_fullpath = false;
	info->block_extract = false;
}

static bool isUzebox(void) {
	return cart.machine == CART_UZEBOX;
}

void retro_get_system_av_info(struct retro_system_av_info* info) {
	memset(info, 0, sizeof(*info));
	if (isUzebox()) {
		info->geometry = (struct retro_game_geometry) { UZEBOX_WIDTH, UZEBOX_HEIGHT, UZEBOX_WIDTH, UZEBOX_HEIGHT, 4.0f / 3 };
		info->timing.fps = UZEBOX_HZ / UZEBOX_FRAME;
		info->timing.sample_rate = info->timing.fps * UZEBOX_SAMPLES;
	} else {
		info->geometry = (struct retro_game_geometry) { ARDUBOY_WIDTH, ARDUBOY_HEIGHT, ARDUBOY_WIDTH, ARDUBOY_HEIGHT, 2 };
		info->timing.fps = (double) ARDUBOY_HZ / ARDUBOY_FRAME;
		info->timing.sample_rate = info->timing.fps * ARDUBOY_SAMPLES;
	}
}

void retro_set_controller_port_device(unsigned port, unsigned device) {
	(void) port;
	(void) device;
}

void retro_reset(void) {
	if (isUzebox()) {
		uzeboxReset(&uzebox);
	} else {
		arduboyReset(&arduboy);
	}
}

static bool down(unsigned port, unsigned id) {
	return input_state_cb(port, RETRO_DEVICE_JOYPAD, 0, id) != 0;
}

static void drawArduboy(void) {
	static const struct OptionChoice blends[] = { { "disabled", 0 }, { "2", 2 }, { "3", 3 }, { "4", 4 }, { "6", 6 }, { "8", 8 } };
	static uint8_t score;
	int const chosen = optionChoice(environ_cb, "arq_avr_arduboy_blend", blends, sizeof(blends) / sizeof(*blends), -1);
	unsigned const blend = chosen < 0 ? ssdAutoBlend(&arduboy.s.display, &score) : (unsigned) chosen;
	static uint8_t picture[ARDUBOY_HEIGHT][ARDUBOY_WIDTH];
	ssdPicture(&arduboy.s.display, blend, picture);
	const uint8_t* const in = &picture[0][0];
	for (unsigned i = 0; i < ARDUBOY_WIDTH * ARDUBOY_HEIGHT; i++) {
		video[i] = in[i] * 0x010101u;
	}
	video_cb(video, ARDUBOY_WIDTH, ARDUBOY_HEIGHT, ARDUBOY_WIDTH * sizeof(*video));
}

static void drawUzebox(void) {
	const uint8_t* const in = &uzebox.picture[0][0];
	for (unsigned i = 0; i < UZEBOX_WIDTH * UZEBOX_HEIGHT; i++) {
		video[i] = uzeboxColors[in[i]];
	}
	video_cb(video, UZEBOX_WIDTH, UZEBOX_HEIGHT, UZEBOX_WIDTH * sizeof(*video));
}

static void playMono(const int16_t* in, size_t count) {
	int16_t out[2 * (ARDUBOY_SAMPLES > UZEBOX_SAMPLES_MOST ? ARDUBOY_SAMPLES : UZEBOX_SAMPLES_MOST)];
	for (size_t i = 0; i < count; i++) {
		out[2 * i] = out[2 * i + 1] = in[i];
	}
	audio_batch_cb(out, count);
}

void retro_run(void) {
	input_poll_cb();
	optionsRefresh(environ_cb);
	if (isUzebox()) {
		uint16_t pads[2] = { 0, 0 };
		// libretro's buttons are numbered in the order a SNES pad sends them
		for (unsigned port = 0; port < 2; port++) {
			for (unsigned id = RETRO_DEVICE_ID_JOYPAD_B; id <= RETRO_DEVICE_ID_JOYPAD_R; id++) {
				pads[port] |= (uint16_t) (down(port, id) << id);
			}
		}
		uzeboxRun(&uzebox, pads);
		drawUzebox();
		playMono(uzebox.sound, uzebox.samples);
		return;
	}
	static const struct { uint8_t button, id; } map[] = {
		{ ARDUBOY_UP, RETRO_DEVICE_ID_JOYPAD_UP }, { ARDUBOY_DOWN, RETRO_DEVICE_ID_JOYPAD_DOWN },
		{ ARDUBOY_LEFT, RETRO_DEVICE_ID_JOYPAD_LEFT }, { ARDUBOY_RIGHT, RETRO_DEVICE_ID_JOYPAD_RIGHT },
		{ ARDUBOY_A, RETRO_DEVICE_ID_JOYPAD_B }, { ARDUBOY_B, RETRO_DEVICE_ID_JOYPAD_A },
	};
	uint8_t buttons = 0;
	for (size_t i = 0; i < sizeof(map) / sizeof(*map); i++) {
		buttons |= down(0, map[i].id) ? map[i].button : 0;
	}
	arduboyRun(&arduboy, buttons);
	drawArduboy();
	playMono(arduboy.sound, ARDUBOY_SAMPLES);
}

// The first game in a .7z (cart.h reads a .zip itself), for the caller to free
static uint8_t* sevenZip(const char* archive, const char* wanted, size_t* size) {
	struct string_list* const games = wanted ? NULL : file_archive_get_file_list(archive, EXTENSIONS);
	const char* const name = wanted ? wanted : games && games->size ? games->elems[0].data : NULL;
	char inner[4096];
	void* data = NULL;
	int64_t length = 0;
	if (name && (size_t) snprintf(inner, sizeof(inner), "%s#%s", archive, name) < sizeof(inner)) {
		file_archive_compressed_read(inner, &data, NULL, &length);
	}
	if (games) {
		string_list_free(games);
	}
	*size = data && length > 0 ? (size_t) length : 0;
	return data;
}

// The FX data of a loose .hex: the .bin beside it with the same name
static void fxBeside(const char* path) {
	char name[4096];
	size_t const n = strlen(path);
	if (!arqHasExtension(path, "hex") || n >= sizeof(name)) {
		return;
	}
	memcpy(name, path, n + 1);
	memcpy(name + n - 3, "bin", 3);
	size_t size;
	uint8_t* const data = arqReadFile(name, &size);
	if (data) {
		cartGiveFx(&cart, data, size);
		free(data);
	}
}

static bool loadCart(const struct retro_game_info* game, const char** why) {
	// A file the frontend took from an archive is named archive#file. The archive is read again, for the
	// FX data beside the program.
	char archive[4096] = "";
	const char* const hash = game->path ? strrchr(game->path, '#') : NULL;
	if (hash && (size_t) (hash - game->path) < sizeof(archive)) {
		snprintf(archive, sizeof(archive), "%.*s", (int) (hash - game->path), game->path);
	}
	if (arqHasExtension(archive, "zip")) {
		size_t size;
		uint8_t* const data = arqReadFile(archive, &size);
		bool const good = data && cartLoad(&cart, data, size, hash + 1, why);
		free(data);
		if (good) {
			return true;
		}
	}
	uint8_t* own = NULL;
	const uint8_t* data = game->data;
	size_t size = game->size;
	if (game->path && arqHasExtension(game->path, "7z")) {
		data = own = sevenZip(game->path, NULL, &size);
	} else if (!data && arqHasExtension(archive, "7z")) {
		data = own = sevenZip(archive, hash + 1, &size);
	} else if (!data) {
		data = own = arqReadFile(game->path, &size);
	}
	*why = "it can't be read";
	bool const good = data && cartLoad(&cart, data, size, NULL, why);
	free(own);
	if (good && game->path && !*archive && !cart.fxData && !isUzebox()) {
		fxBeside(game->path);
	}
	return good;
}

static void describeInputs(void) {
#define PAD(port, id, name) { port, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_##id, name }
#define CROSS(port) PAD(port, UP, "Up"), PAD(port, DOWN, "Down"), PAD(port, LEFT, "Left"), PAD(port, RIGHT, "Right")
#define SNES(port) CROSS(port), PAD(port, B, "B"), PAD(port, A, "A"), PAD(port, Y, "Y"), PAD(port, X, "X"), \
	PAD(port, L, "L"), PAD(port, R, "R"), PAD(port, SELECT, "Select"), PAD(port, START, "Start")
	static struct retro_input_descriptor ard[] = { CROSS(0), PAD(0, B, "A"), PAD(0, A, "B"), { 0, 0, 0, 0, NULL } };
	static struct retro_input_descriptor uze[] = { SNES(0), SNES(1), { 0, 0, 0, 0, NULL } };
	environ_cb(RETRO_ENVIRONMENT_SET_INPUT_DESCRIPTORS, isUzebox() ? uze : ard);
}

// The memory achievements see, at the addresses rcheevos gives it (consoleinfo.c)
static void describeMemory(void) {
	static struct retro_memory_descriptor ard[] = {
		{ .flags = RETRO_MEMDESC_SYSTEM_RAM, .ptr = arduboy.s.data, .start = 0, .len = ARDUBOY_DATA },
		{ .flags = RETRO_MEMDESC_SAVE_RAM, .ptr = arduboy.s.eeprom, .start = 0x80000000u, .len = ARDUBOY_EEPROM },
	};
	static struct retro_memory_descriptor uze[] = {
		{ .flags = RETRO_MEMDESC_SYSTEM_RAM, .ptr = uzebox.s.data + UZEBOX_RAM, .start = 0, .len = UZEBOX_DATA - UZEBOX_RAM },
	};
	struct retro_memory_map map = { isUzebox() ? uze : ard, isUzebox() ? 1 : 2 };
	environ_cb(RETRO_ENVIRONMENT_SET_MEMORY_MAPS, &map);
}

bool retro_load_game(const struct retro_game_info* game) {
	enum retro_pixel_format format = RETRO_PIXEL_FORMAT_XRGB8888;
	if (!game || !environ_cb(RETRO_ENVIRONMENT_SET_PIXEL_FORMAT, &format)) {
		return false;
	}
	const char* why = NULL;
	if (!loadCart(game, &why)) {
		arqLoadError(environ_cb, log_cb, ARQ_NAME, "The game didn't load: %s.", why);
		return false;
	}
	loaded = true;
	if (isUzebox()) {
		uzeboxInit(&uzebox, cart.flash);
	} else {
		arduboyInit(&arduboy, cart.flash);
		arduboyFx(&arduboy, cart.fxData, cart.fxDataSize, cart.fxSave, cart.fxSaveSize);
	}
	describeInputs();
	describeMemory();
	return true;
}

bool retro_load_game_special(unsigned type, const struct retro_game_info* info, size_t count) {
	(void) type;
	(void) info;
	(void) count;
	return false;
}

void retro_unload_game(void) {
	cartFree(&cart);
	loaded = false;
}

unsigned retro_get_region(void) {
	return RETRO_REGION_NTSC;
}

// A state is a mark and a version, then the machine's struct as it stands
#define STATE_MARK 0x56415141u  // "AQAV"
#define STATE_VERSION 0u        // 0 until the first release: states aren't kept between builds

static void* machineState(size_t* size) {
	*size = isUzebox() ? sizeof(uzebox.s) : arduboyStateSize(&arduboy);
	return isUzebox() ? (void*) &uzebox.s : (void*) &arduboy.s;
}

// The mark, the version, the machine and the game's checksum
static void stateHeader(uint32_t header[4]) {
	header[0] = STATE_MARK;
	header[1] = STATE_VERSION;
	header[2] = cart.machine;
	header[3] = (uint32_t) crc32(0, cart.flash, cart.flashSize);
}

size_t retro_serialize_size(void) {
	size_t size;
	machineState(&size);
	return loaded ? 16 + size : 0;
}

bool retro_serialize(void* data, size_t size) {
	size_t length;
	const void* const state = machineState(&length);
	if (!loaded || size < 16 + length) {
		return false;
	}
	uint32_t header[4];
	stateHeader(header);
	memcpy(data, header, 16);
	memcpy((uint8_t*) data + 16, state, length);
	return true;
}

bool retro_unserialize(const void* data, size_t size) {
	size_t length;
	void* const state = machineState(&length);
	uint32_t header[4];
	if (!loaded || size < 16 + length) {
		return false;
	}
	stateHeader(header);
	if (memcmp(data, header, 16)) {
		return false;
	}
	memcpy(state, (const uint8_t*) data + 16, length);
	if (isUzebox()) {
		uzeboxLoaded(&uzebox);
	} else {
		arduboyLoaded(&arduboy);
	}
	return true;
}

void* retro_get_memory_data(unsigned id) {
	switch (id) {
	case RETRO_MEMORY_SAVE_RAM:
		return !loaded ? NULL : isUzebox() ? uzebox.s.eeprom : arduboy.s.eeprom;
	case RETRO_MEMORY_SYSTEM_RAM:
		return !loaded ? NULL : isUzebox() ? uzebox.s.data + UZEBOX_RAM : arduboy.s.data;
	default:
		return NULL;
	}
}

size_t retro_get_memory_size(unsigned id) {
	switch (id) {
	case RETRO_MEMORY_SAVE_RAM:
		return !loaded ? 0 : isUzebox() ? UZEBOX_EEPROM : arduboySaveSize(&arduboy);
	case RETRO_MEMORY_SYSTEM_RAM:
		return !loaded ? 0 : isUzebox() ? UZEBOX_DATA - UZEBOX_RAM : ARDUBOY_DATA;
	default:
		return 0;
	}
}

void retro_cheat_reset(void) {
}

void retro_cheat_set(unsigned index, bool enabled, const char* code) {
	(void) index;
	(void) enabled;
	(void) code;
}
