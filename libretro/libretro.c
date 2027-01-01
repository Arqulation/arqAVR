/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "libretro.h"
#include "files.h"
#include "options.h"
#include "stickdpad.h"
#include "cart/cart.h"
#include "arduboy/arduboy.h"
#include "uzebox/net.h"
#include "uzebox/uzebox.h"
#include "avr/gdb.h"

#include <file/archive_file.h>
#include <file/file_path.h>
#include <lists/string_list.h>

#include <stdio.h>
#include <stdlib.h>
#include <math.h>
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
// The second player's, when two are linked
static struct Arduboy secondArduboy;
static enum { LINK_OFF, LINK_BESIDE, LINK_BELOW } linked;
static bool secondSaved;  // the second's EEPROM has been given
static struct Uzebox uzebox;
static uint32_t video[UZEBOX_WIDTH * UZEBOX_HEIGHT];
static uint32_t uzeboxColors[256];
static void describeInputs(void);
static void plugIn(void);

// The first is every frontend's own default
#define DEVICE_AUTO RETRO_DEVICE_JOYPAD
#define DEVICE_PAD RETRO_DEVICE_SUBCLASS(RETRO_DEVICE_JOYPAD, 0)
#define DEVICE_MOUSE RETRO_DEVICE_SUBCLASS(RETRO_DEVICE_MOUSE, 0)
// The Uzebox's port 2 only
#define DEVICE_KEYBOARD RETRO_DEVICE_SUBCLASS(RETRO_DEVICE_KEYBOARD, 0)
static unsigned devices[2] = { DEVICE_AUTO, DEVICE_AUTO };

// The sections and their order are Arqulators' (docs/OPTIONS.md), the same in every arq emulator. Keys
// and values stay as they are: saved settings use them.
static struct retro_core_option_v2_definition optionDefinitions[] = {
	{ "arq_avr_arduboy_screen", "Arduboy Screen Chip", NULL,
		"The chip that drives the Arduboy's display. Only for programs built for a home-made Arduboy with another one: "
		"the rest need the SSD1306. Applies on Restart.",
		NULL, "system",
		{ { "ssd1306", "SSD1306 (Arduboy)" }, { "ssd1309", "SSD1309" }, { "sh1106", "SH1106" }, { NULL, NULL } },
		"ssd1306" },
	{ "arq_avr_arduboy_blend", "Arduboy Flicker Blending", NULL,
		"Some Arduboy games flicker their dots to make greys. This shows each dot as its average over the "
		"display's last few refreshes, so the greys hold still. Auto: 4 refreshes while a game flickers, else "
		"none. More refreshes blur what moves.",
		NULL, "video",
		{ { "auto", "Auto" }, { "disabled", "Off" }, { "2", "2 Refreshes" }, { "3", "3 Refreshes" }, { "4", "4 Refreshes" },
			{ "6", "6 Refreshes" }, { "8", "8 Refreshes" }, { NULL, NULL } },
		"auto" },
	{ "arq_avr_arduboy_color", "Arduboy Screen Color", NULL,
		"The color the Arduboy's display lights up in. The console's own is white.",
		NULL, "video",
		{ { "white", "White" }, { "blue", "Blue" }, { "yellow", "Yellow" }, { "green", "Green" }, { "amber", "Amber" }, { NULL, NULL } },
		"white" },
	{ "arq_avr_arduboy_light", "Arduboy RGB Light", NULL,
		"Some Arduboy games flash the light beside its display. Edge: the picture's edge glows in the light's "
		"colour while it is on. Corner: a small light in the top right corner. Both cover a few dots of the picture.",
		NULL, "video",
		{ { "edge", "Edge" }, { "corner", "Corner" }, { "disabled", "Off" }, { NULL, NULL } },
		"edge" },
	{ "arq_avr_uzebox_colors", "Uzebox Colors", NULL,
		"Console: the levels the Uzebox's own resistors make, where blue is a little weaker and white slightly warm. "
		"Full Blue: blue as strong as red and green.",
		NULL, "video",
		{ { "console", "Console" }, { "full_blue", "Full Blue" }, { NULL, NULL } },
		"console" },
	{ "arq_avr_rotation", "Screen Rotation", NULL,
		"Turns the picture clockwise, for games played with the screen on its side. The Arduboy's D-pad turns with it. "
		"Auto: as the game's file asks, which only some Uzebox games' do.",
		NULL, "video",
		{ { "auto", "Auto" }, { "disabled", "Off" }, { "90", "90 Degrees" }, { "180", "180 Degrees" }, { "270", "270 Degrees" }, { NULL, NULL } },
		"auto" },
	{ "arq_avr_mirror", "Screen Mirroring", NULL,
		"Swaps the picture's sides, for a game made for a screen seen in a mirror. It is mirrored first and turned "
		"after. Auto: as the game's file asks, which only some Uzebox games' do.",
		NULL, "video",
		{ { "auto", "Auto" }, { "disabled", "Off" }, { "horizontal", "Left to Right" }, { "vertical", "Top to Bottom" }, { "both", "Both" },
			{ NULL, NULL } },
		"auto" },
	{ "arq_avr_left_stick_dpad", "Left Stick as D-Pad", NULL,
		"The left stick presses the D-pad too. Off: the game ignores the left stick.",
		NULL, "input",
		{ { "enabled", "On" }, { "disabled", "Off" }, { NULL, NULL } },
		"enabled" },
	{ "arq_avr_uzebox_mouse_speed", "Uzebox Mouse Speed", NULL,
		"How far the Uzebox's mouse goes for a move of yours, or of the left stick.",
		NULL, "input",
		{ { "50", "50%" }, { "75", "75%" }, { "100", "100%" }, { "150", "150%" }, { "200", "200%" }, { NULL, NULL } },
		"100" },
	{ "arq_avr_arduboy_link", "Linked Arduboys", NULL,
		"Runs a second Arduboy with the same game, joined to the first by a link cable, for games two play that way. "
		"Player 2's controller works it. It starts with a copy of the first's save and then keeps its own. Slower. "
		"Applies on Restart.",
		NULL, "link",
		{ { "disabled", "Off" }, { "beside", "Screens Side by Side" }, { "below", "Screens One Above the Other" }, { NULL, NULL } },
		"disabled" },
	{ "arq_avr_uzebox_wifi", "Uzebox Wi-Fi Adapter", NULL,
		"Plugs in the Uzebox's Wi-Fi adapter, for the few programs that use it. The program can then connect to any "
		"address, on the internet or your own network, and you're told of each. It needs no network name or password: "
		"it uses this device's connection. Not in netplay.",
		NULL, "link",
		{ { "disabled", "Off" }, { "enabled", "On" }, { NULL, NULL } },
		"disabled" },
	{ "arq_avr_gdb", "GDB Server", NULL,
		"For people who write games: lets GDB on this computer stop, step and look into the program, at port 2159 "
		"(target remote :2159). It can't be reached from elsewhere. The game stops when GDB connects, and runs slower "
		"until it leaves. Not with linked Arduboys.",
		NULL, "advanced",
		{ { "disabled", "Off" }, { "enabled", "On" }, { NULL, NULL } },
		"disabled" },
	{ NULL, NULL, NULL, NULL, NULL, NULL, { { NULL, NULL } }, NULL },
};

static struct retro_core_option_v2_category categories[] = {
	{ "system", "System", "What the Arduboy is built with." },
	{ "video", "Video", "The Arduboy's display and light, and the Uzebox's colors." },
	{ "input", "Input", "How your controller works the console's." },
	{ "link", "Link", "Two Arduboys played together, and the Uzebox's network." },
	{ "advanced", "Advanced", "For people who write games." },
	{ NULL, NULL, NULL },
};

static struct retro_core_options_v2 options = { categories, optionDefinitions };

void retro_set_environment(retro_environment_t cb) {
	environ_cb = cb;
	static const struct retro_controller_description pads[] = {
		{ "Auto", DEVICE_AUTO }, { "Pad", DEVICE_PAD }, { "Uzebox Mouse", DEVICE_MOUSE }, { "Uzebox Keyboard", DEVICE_KEYBOARD },
	};
	static const struct retro_controller_info info[] = {
		{ pads, 3 }, { pads, 4 }, { NULL, 0 },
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
}

// The port's pins through the resistors of the Uzebox's schematic (V5.0) into 75 ohms: 806, 1580 and 3160 for
// red and green, 806 and 1580 for blue. A low pin pulls down as hard as a high one pulls up, so the levels add.
static void uzeboxPalette(bool fullBlue) {
	double const strong = 1 / 806.0, middle = 1 / 1580.0, weak = 1 / 3160.0, load = 1 / 75.0;
	double const three = strong + middle + weak, two = strong + middle;
	double const white = three / (three + load), blueWhite = fullBlue ? two / (two + load) : white;
	unsigned most[8], blue[4];
	for (unsigned i = 0; i < 8; i++) {
		double const on = (i & 4 ? strong : 0) + (i & 2 ? middle : 0) + (i & 1 ? weak : 0);
		most[i] = (unsigned) (on / (three + load) / white * 255 + 0.5);
	}
	for (unsigned i = 0; i < 4; i++) {
		double const on = (i & 2 ? strong : 0) + (i & 1 ? middle : 0);
		blue[i] = (unsigned) (on / (two + load) / blueWhite * 255 + 0.5);
	}
	for (unsigned i = 0; i < 256; i++) {
		uzeboxColors[i] = most[i & 7] << 16 | most[i >> 3 & 7] << 8 | blue[i >> 6];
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

static int turnedNow;  // the quarters the picture is turned clockwise, as the frontend was last told

static unsigned arduboysWide(void) {
	return linked == LINK_BESIDE ? 2 * ARDUBOY_WIDTH : ARDUBOY_WIDTH;
}

static unsigned arduboysHigh(void) {
	return linked == LINK_BELOW ? 2 * ARDUBOY_HEIGHT : ARDUBOY_HEIGHT;
}

void retro_get_system_av_info(struct retro_system_av_info* info) {
	memset(info, 0, sizeof(*info));
	if (isUzebox()) {
		info->geometry = (struct retro_game_geometry) { UZEBOX_WIDTH, UZEBOX_HEIGHT, UZEBOX_WIDTH, UZEBOX_HEIGHT, 4.0f / 3 * UZEBOX_WIDTH / 720 };  // 1440 cycles as 4:3
		info->timing.fps = UZEBOX_HZ / UZEBOX_FRAME;
		info->timing.sample_rate = info->timing.fps * UZEBOX_SAMPLES;
	} else {
		unsigned const width = arduboysWide(), height = arduboysHigh();
		info->geometry = (struct retro_game_geometry) { width, height, width, height, (float) width / height };
		info->timing.fps = (double) ARDUBOY_HZ / ARDUBOY_FRAME;
		info->timing.sample_rate = info->timing.fps * ARDUBOY_SAMPLES;
	}
	// The sizes are before the turn and the shape is after it, as frontends take them
	if (turnedNow & 1) {
		info->geometry.aspect_ratio = 1 / info->geometry.aspect_ratio;
	}
}

void retro_set_controller_port_device(unsigned port, unsigned device) {
	if (port < 2) {
		devices[port] = device == DEVICE_PAD || device == DEVICE_MOUSE || (port && device == DEVICE_KEYBOARD) ? device : DEVICE_AUTO;
		if (loaded) {
			plugIn();
		}
	}
}

void retro_reset(void) {
	if (isUzebox()) {
		uzeboxReset(&uzebox);
	} else {
		arduboyReset(&arduboy);
		if (linked) {
			arduboyReset(&secondArduboy);
		}
	}
}

// The pad's buttons, a bit for each at its libretro number, the left stick with the D-pad unless it is off
static unsigned padHeld(unsigned port) {
	static const struct OptionChoice sticks[] = { { "enabled", 1 }, { "disabled", 0 } };
	unsigned held = 0;
	for (unsigned id = RETRO_DEVICE_ID_JOYPAD_B; id <= RETRO_DEVICE_ID_JOYPAD_R; id++) {
		held |= (input_state_cb(port, RETRO_DEVICE_JOYPAD, 0, id) != 0) << id;
	}
	if (optionChoice(environ_cb, "arq_avr_left_stick_dpad", sticks, sizeof(sticks) / sizeof(*sticks), 1)) {
		held |= stickDpadHeld(input_state_cb, port);
	}
	return held;
}

// The light over the picture: along its edge, fading over two dots, or a disc in its corner
static void drawLight(const uint8_t on[3], uint32_t* out, unsigned pitch) {
	enum { LIGHT_OFF, LIGHT_EDGE, LIGHT_CORNER };
	static const struct OptionChoice places[] = { { "disabled", LIGHT_OFF }, { "edge", LIGHT_EDGE }, { "corner", LIGHT_CORNER } };
	int const place = optionChoice(environ_cb, "arq_avr_arduboy_light", places, sizeof(places) / sizeof(*places), LIGHT_EDGE);
	unsigned const most = on[0] > on[1] ? (on[0] > on[2] ? on[0] : on[2]) : on[1] > on[2] ? on[1] : on[2];
	if (place == LIGHT_OFF || !most) {
		return;
	}
	// The time it is on is its light; a screen's levels are that to the power of 1 / 2.2
	unsigned color[3];
	for (unsigned i = 0; i < 3; i++) {
		color[i] = (unsigned) (pow(on[i] / 255.0, 1 / 2.2) * 255 + 0.5);
	}
	unsigned const strength = (unsigned) (pow(most / 255.0, 1 / 2.2) * 256);
	for (unsigned y = 0; y < ARDUBOY_HEIGHT; y++) {
		for (unsigned x = 0; x < ARDUBOY_WIDTH; x++) {
			unsigned const right = ARDUBOY_WIDTH - 1 - x, below = ARDUBOY_HEIGHT - 1 - y;
			unsigned const side = x < right ? x : right, end = y < below ? y : below, in = side < end ? side : end;
			// Of 256, how much of the dot is the light's
			unsigned cover = place == LIGHT_EDGE ? (in == 0 ? 208 : in == 1 ? 80 : 0) :
				right < 4 && y < 4 && !((right == 0 || right == 3) && (y == 0 || y == 3)) ? 256 : 0;
			if (!cover) {
				continue;
			}
			cover = cover * strength >> 8;
			uint32_t* const dot = &out[y * pitch + x];
			uint32_t mixed = 0;
			for (unsigned i = 0; i < 3; i++) {
				unsigned const was = *dot >> (16 - 8 * i) & 255;
				mixed = mixed << 8 | ((was * (256 - cover) + color[i] * cover) >> 8);
			}
			*dot = mixed;
		}
	}
}

static void mirrorPicture(unsigned width, unsigned height) {
	static const struct OptionChoice choices[] = { { "disabled", 0 }, { "horizontal", 1 }, { "vertical", 2 }, { "both", 3 } };
	int const ways = optionChoice(environ_cb, "arq_avr_mirror", choices, sizeof(choices) / sizeof(*choices), cart.mirror);
	unsigned const across = ways & 1 ? width - 1 : 0, down = ways & 2 ? height - 1 : 0;
	for (unsigned y = 0; ways && y < (down ? height / 2 : height); y++) {
		for (unsigned x = 0; x < (down ? width : width / 2); x++) {
			uint32_t* const a = &video[y * width + x];
			uint32_t* const b = &video[(down ? down - y : y) * width + (across ? across - x : x)];
			uint32_t const was = *a;
			*a = *b;
			*b = was;
		}
	}
}

// The quarters the picture is turned clockwise, the frontend told when that changes
static unsigned turnPicture(void) {
	static const struct OptionChoice choices[] = { { "disabled", 0 }, { "90", 1 }, { "180", 2 }, { "270", 3 } };
	int const turns = optionChoice(environ_cb, "arq_avr_rotation", choices, sizeof(choices) / sizeof(*choices), cart.turns);
	if (turns != turnedNow) {
		// libretro counts the other way
		unsigned const back = (4 - (unsigned) turns) & 3;
		environ_cb(RETRO_ENVIRONMENT_SET_ROTATION, (void*) &back);
		turnedNow = turns;
		struct retro_system_av_info info;
		retro_get_system_av_info(&info);
		environ_cb(RETRO_ENVIRONMENT_SET_GEOMETRY, &info.geometry);
	}
	return (unsigned) turns;
}

// The D-pad as the console turned that way has it: what points up on the screen is another of its directions
static unsigned turnDpad(unsigned held, unsigned turns) {
	static const uint8_t around[4] = { RETRO_DEVICE_ID_JOYPAD_UP, RETRO_DEVICE_ID_JOYPAD_RIGHT, RETRO_DEVICE_ID_JOYPAD_DOWN, RETRO_DEVICE_ID_JOYPAD_LEFT };
	unsigned out = held & ~0xF0u;
	for (unsigned i = 0; i < 4; i++) {
		out |= (held >> around[(i + turns) & 3] & 1) << around[i];
	}
	return out;
}

static uint8_t arduboyHeld(unsigned port, unsigned turns) {
	static const struct { uint8_t button, id; } map[] = {
		{ ARDUBOY_UP, RETRO_DEVICE_ID_JOYPAD_UP }, { ARDUBOY_DOWN, RETRO_DEVICE_ID_JOYPAD_DOWN },
		{ ARDUBOY_LEFT, RETRO_DEVICE_ID_JOYPAD_LEFT }, { ARDUBOY_RIGHT, RETRO_DEVICE_ID_JOYPAD_RIGHT },
		{ ARDUBOY_A, RETRO_DEVICE_ID_JOYPAD_B }, { ARDUBOY_B, RETRO_DEVICE_ID_JOYPAD_A },
	};
	unsigned const held = turnDpad(padHeld(port), turns);
	uint8_t buttons = 0;
	for (size_t i = 0; i < sizeof(map) / sizeof(*map); i++) {
		buttons |= held >> map[i].id & 1 ? map[i].button : 0;
	}
	return buttons;
}

static bool mouseIn(unsigned port) {
	return isUzebox() && (devices[port] == DEVICE_MOUSE || (devices[port] == DEVICE_AUTO && port == 0 && cart.mouse));
}

static bool keyboardIn(void) {
	return isUzebox() && devices[1] == DEVICE_KEYBOARD;
}

// The keys are asked for each frame; this only has a frontend leave the keyboard to the game
static void RETRO_CALLCONV keyPressed(bool down, unsigned key, uint32_t character, uint16_t modifiers) {
	(void) down;
	(void) key;
	(void) character;
	(void) modifiers;
}

static void readKeyboard(void) {
	// The second port's, where RetroArch's netplay carries them, or the first's, where other frontends give them
	uint8_t held[16] = { 0 };
	for (unsigned i = 0; uzeKeyboardKeys[i]; i++) {
		held[i >> 3] |= (uint8_t) (((input_state_cb(1, RETRO_DEVICE_KEYBOARD, 0, uzeKeyboardKeys[i]) | input_state_cb(0, RETRO_DEVICE_KEYBOARD, 0, uzeKeyboardKeys[i])) != 0) << (i & 7));
	}
	uzeKeyboardFrame(&uzebox.keyboard, held);
}

// Before a state is loaded into them, so not left to the next frame
static void plugIn(void) {
	for (unsigned port = 0; port < 2 && isUzebox(); port++) {
		uzeboxPlugMouse(&uzebox, port, mouseIn(port));
	}
	static bool told;
	if (keyboardIn() != told) {
		told = keyboardIn();
		struct retro_keyboard_callback keys = { told ? keyPressed : NULL };
		environ_cb(RETRO_ENVIRONMENT_SET_KEYBOARD_CALLBACK, &keys);
	}
	if (isUzebox()) {
		uzeboxPlugKeyboard(&uzebox, told);
	}
	describeInputs();
}

// The mouse, moved by the player's own, the left stick or the D-pad
static void moveMouse(unsigned port) {
	static const struct OptionChoice speeds[] = { { "50", 50 }, { "75", 75 }, { "100", 100 }, { "150", 150 }, { "200", 200 } };
	int const speed = optionChoice(environ_cb, "arq_avr_uzebox_mouse_speed", speeds, sizeof(speeds) / sizeof(*speeds), 100);
#define HELD(id) (input_state_cb(port, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_##id) != 0)
#define OWN(id) input_state_cb(port, RETRO_DEVICE_MOUSE, 0, RETRO_DEVICE_ID_MOUSE_##id)
	int const dpad[2] = { HELD(RIGHT) - HELD(LEFT), HELD(DOWN) - HELD(UP) };
	int const own[2] = { OWN(X), OWN(Y) };
	int way[2];
	for (unsigned i = 0; i < 2; i++) {
		// The stick from a fifth of its way, up to 5 counts a frame, slower near the middle; the D-pad 2
		int const at = input_state_cb(port, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_LEFT, i ? RETRO_DEVICE_ID_ANALOG_Y : RETRO_DEVICE_ID_ANALOG_X);
		int const past = (at < 0 ? -at : at) - 6554;
		int const push = past > 0 ? past / 262 : 0;  // to 100
		way[i] = (own[i] * 100 + (at < 0 ? -1 : 1) * push * push / 20 + dpad[i] * 200) * speed / 100;
	}
	snesMouseMove(&uzebox.mice[port], way[0], way[1],
		(OWN(LEFT) || HELD(B) ? SNESMOUSE_LEFT : 0) | (OWN(RIGHT) || HELD(A) ? SNESMOUSE_RIGHT : 0));
#undef HELD
#undef OWN
}

static void drawOne(const struct Arduboy* a, uint32_t* out, unsigned pitch) {
	static const struct OptionChoice blends[] = { { "disabled", 0 }, { "2", 2 }, { "3", 3 }, { "4", 4 }, { "6", 6 }, { "8", 8 } };
	int const chosen = optionChoice(environ_cb, "arq_avr_arduboy_blend", blends, sizeof(blends) / sizeof(*blends), -1);
	unsigned const blend = chosen >= 0 ? (unsigned) chosen : a->s.flicker & 0x80 ? 4 : 0;
	static uint8_t picture[ARDUBOY_HEIGHT][ARDUBOY_WIDTH];
	ssdPicture(&a->s.display, blend, picture);
	static const struct OptionChoice colors[] = {
		{ "white", 0xFFFFFF }, { "blue", 0x5CB8FF }, { "yellow", 0xFFE24A }, { "green", 0x6CFF7A }, { "amber", 0xFFB02E },
	};
	uint32_t const color = (uint32_t) optionChoice(environ_cb, "arq_avr_arduboy_color", colors, sizeof(colors) / sizeof(*colors), 0xFFFFFF);
	const uint8_t* const in = &picture[0][0];
	for (unsigned i = 0; i < ARDUBOY_WIDTH * ARDUBOY_HEIGHT; i++) {
		uint32_t const v = in[i];
		out[i / ARDUBOY_WIDTH * pitch + i % ARDUBOY_WIDTH] = v * (color >> 16) / 255 << 16 | v * (color >> 8 & 255) / 255 << 8 | v * (color & 255) / 255;
	}
	drawLight(a->light, out, pitch);
}

static void drawArduboy(void) {
	unsigned const width = arduboysWide(), height = arduboysHigh();
	drawOne(&arduboy, video, width);
	if (linked) {
		drawOne(&secondArduboy, video + (linked == LINK_BESIDE ? ARDUBOY_WIDTH : ARDUBOY_HEIGHT * width), width);
	}
	mirrorPicture(width, height);
	video_cb(video, width, height, width * sizeof(*video));
}

static void drawUzebox(void) {
	static const struct OptionChoice kinds[] = { { "console", 0 }, { "full_blue", 1 } };
	static int drawn = -1;
	int const kind = optionChoice(environ_cb, "arq_avr_uzebox_colors", kinds, sizeof(kinds) / sizeof(*kinds), 0);
	if (kind != drawn) {
		drawn = kind;
		uzeboxPalette(kind);
	}
	const uint8_t* const in = &uzebox.picture[0][0];
	for (unsigned i = 0; i < UZEBOX_WIDTH * UZEBOX_HEIGHT; i++) {
		video[i] = uzeboxColors[in[i]];
	}
	mirrorPicture(UZEBOX_WIDTH, UZEBOX_HEIGHT);
	video_cb(video, UZEBOX_WIDTH, UZEBOX_HEIGHT, UZEBOX_WIDTH * sizeof(*video));
}

static void playMono(const int16_t* in, size_t count) {
	int16_t out[2 * (ARDUBOY_SAMPLES > UZEBOX_SAMPLES_MOST ? ARDUBOY_SAMPLES : UZEBOX_SAMPLES_MOST)];
	for (size_t i = 0; i < count; i++) {
		out[2 * i] = out[2 * i + 1] = in[i];
	}
	audio_batch_cb(out, count);
}

// Cheats: what each puts in memory, every frame. The addresses are those achievements use: the Arduboy's RAM from
// 100h, the Uzebox's from 0. The value has 2, 4 or 8 digits, its lowest byte first in memory.

struct Cheat {
	uint32_t at, value;
	uint8_t bytes;
};
static struct Cheat cheats[256];
static unsigned cheatCount;

static void addCheats(const char* code) {
	uint32_t const least = isUzebox() ? 0 : 0x100, end = isUzebox() ? UZEBOX_DATA - UZEBOX_RAM : ARDUBOY_DATA;
	while (code && *code && cheatCount < sizeof(cheats) / sizeof(*cheats)) {
		unsigned at, value;
		int from = 0, to = 0;
		bool const read = sscanf(code, " %8x%*[ :=?]%n%8x%n", &at, &from, &value, &to) == 2;
		int const digits = to - from;
		if (read && (digits == 2 || digits == 4 || digits == 8) && at >= least && at < end && end - at >= (unsigned) digits / 2) {
			cheats[cheatCount++] = (struct Cheat) { at, value, (uint8_t) (digits / 2) };
		} else if (log_cb) {
			log_cb(RETRO_LOG_WARN, ARQ_NAME ": a cheat wasn't understood: it's an address in RAM and a value, as in 0123:63.\n");
		}
		code = strpbrk(code, "+\n;");
		code = code ? code + 1 : NULL;
	}
}

static void pokeCheats(void) {
	uint8_t* const ram = isUzebox() ? uzebox.s.data + UZEBOX_RAM : arduboy.s.data;
	for (unsigned i = 0; i < cheatCount; i++) {
		for (unsigned k = 0; k < cheats[i].bytes; k++) {
			ram[cheats[i].at + k] = (uint8_t) (cheats[i].value >> 8 * k);
		}
	}
}

// Whether this frame is shown: not while run-ahead or netplay runs frames ahead or again
static bool frameShown(void) {
	int enabled = 0;
	return !environ_cb(RETRO_ENVIRONMENT_GET_AUDIO_VIDEO_ENABLE, &enabled) || enabled & RETRO_AV_ENABLE_VIDEO;
}

#define GDB_PORT 2159  // registered for it, as gdbremote
static struct AvrDebug debug;
static bool debugAsked;

static struct GdbTarget debugTarget(void) {
	return isUzebox() ?
		(struct GdbTarget) { &debug, &uzebox.s.cpu, uzebox.s.data, UZEBOX_DATA, cart.flash, cart.flashSize, uzebox.s.eeprom, UZEBOX_EEPROM } :
		(struct GdbTarget) { &debug, &arduboy.s.cpu, arduboy.s.data, ARDUBOY_DATA, cart.flash, cart.flashSize, arduboy.s.eeprom, ARDUBOY_EEPROM };
}

static void debugOption(void) {
	static const struct OptionChoice choices[] = { { "disabled", 0 }, { "enabled", 1 } };
	bool const on = optionChoice(environ_cb, "arq_avr_gdb", choices, sizeof(choices) / sizeof(*choices), 0) && !linked;
	if (on != debugAsked) {
		debugAsked = on;
		if (!on) {
			gdbClose();
		} else if (!gdbOpen(GDB_PORT)) {
			struct retro_message message = { "The GDB server didn't start: port 2159 is taken.", 240 };
			environ_cb(RETRO_ENVIRONMENT_SET_MESSAGE, &message);
		}
	}
	if (!gdbAttached()) {
		arduboy.debug = uzebox.debug = NULL;
	}
}

// Each device of a netplay session runs the console, and the network would answer each differently
static void wifiOption(void) {
	static const struct OptionChoice choices[] = { { "disabled", 0 }, { "enabled", 1 } };
	if (!isUzebox()) {
		return;
	}
	int context = RETRO_SAVESTATE_CONTEXT_NORMAL;
	bool const on = optionChoice(environ_cb, "arq_avr_uzebox_wifi", choices, sizeof(choices) / sizeof(*choices), 0) &&
		!(environ_cb(RETRO_ENVIRONMENT_GET_SAVESTATE_CONTEXT, &context) && context == RETRO_SAVESTATE_CONTEXT_ROLLBACK_NETPLAY);
	const struct EspNet* const net = on ? netGet() : NULL;
	if (!net && uzebox.net) {
		netCloseAll();
	}
	uzeboxPlugWifi(&uzebox, net);
	if (net) {
		netPoll();
		const char* const host = netAsked();
		if (host) {
			char text[192];
			snprintf(text, sizeof(text), "The game is connecting to %s", host);
			struct retro_message message = { text, 240 };
			environ_cb(RETRO_ENVIRONMENT_SET_MESSAGE, &message);
		}
	}
}

// Runs the frame, or what of it a debugger lets it. False when the frame isn't over: it goes on in the next call.
static bool runFrame(const uint16_t pads[2]) {
	struct GdbTarget const target = debugTarget();
	unsigned const start = gdbIsOpen() ? gdbMilliseconds() : 0;
	for (;;) {
		if (gdbIsOpen()) {
			unsigned const gone = gdbMilliseconds() - start;
			gdbServe(&target, gone < 12 ? 12 - gone : 0);
			arduboy.debug = uzebox.debug = gdbAttached() ? &debug : NULL;
			if (gdbAttached() && debug.stopped) {
				return false;
			}
		}
		if (isUzebox()) {
			uzeboxRun(&uzebox, pads);
		} else {
			arduboyRun(&arduboy, (uint8_t) pads[0]);
		}
		if (!(isUzebox() ? uzebox.midFrame : arduboy.midFrame)) {
			return true;
		}
		gdbTell(&target);
	}
}

static void playSilence(void) {
	static const int16_t none[ARDUBOY_SAMPLES > UZEBOX_SAMPLES_MOST ? ARDUBOY_SAMPLES : UZEBOX_SAMPLES_MOST];
	playMono(none, isUzebox() ? UZEBOX_SAMPLES : ARDUBOY_SAMPLES);
}

// ---- The second Arduboy's save, which the frontend doesn't know of: a file beside the first's

static char secondPath[4096];
static uint8_t secondKept[sizeof(struct ArduboyState) - offsetof(struct ArduboyState, eeprom)];
static unsigned secondWait;

static void secondName(const struct retro_game_info* game) {
	const char* folder = NULL;
	secondPath[0] = 0;
	if (!game->path || !environ_cb(RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY, &folder) || !folder || !*folder) {
		return;
	}
	// Of archive#file, the archive's name
	const char* const hash = strrchr(game->path, '#');
	size_t n = hash ? (size_t) (hash - game->path) : strlen(game->path), from = n;
	while (from && game->path[from - 1] != '/' && game->path[from - 1] != '\\') {
		from--;
	}
	for (size_t dot = n; dot > from + 1; dot--) {
		if (game->path[dot - 1] == '.') {
			n = dot - 1;
			break;
		}
	}
	if ((size_t) snprintf(secondPath, sizeof(secondPath) - 4, "%s/%.*s (Arduboy 2).srm", folder, (int) (n - from), game->path + from) >= sizeof(secondPath) - 4) {
		secondPath[0] = 0;
	}
}

// Its own save, or the first's when it has none yet
static void secondBegin(void) {
	size_t const size = arduboySaveSize(&secondArduboy);
	size_t length = 0;
	uint8_t* const save = secondPath[0] ? arqReadFile(secondPath, &length) : NULL;
	bool const own = save && length == size;
	memcpy(secondArduboy.s.eeprom, own ? save : arduboy.s.eeprom, size);
	memcpy(secondKept, secondArduboy.s.eeprom, size);
	free(save);
}

static void secondKeep(void) {
	size_t const size = arduboySaveSize(&secondArduboy);
	if (!linked || !secondSaved || !secondPath[0] || !memcmp(secondKept, secondArduboy.s.eeprom, size)) {
		return;
	}
	char fresh[sizeof(secondPath)];
	snprintf(fresh, sizeof(fresh), "%.*s.new", (int) sizeof(fresh) - 5, secondPath);
	FILE* const f = fopen(fresh, "wb");
	bool good = f && fwrite(secondArduboy.s.eeprom, 1, size, f) == size;
	good = f && !fclose(f) && good;
#ifdef _WIN32
	if (good) {
		remove(secondPath);
	}
#endif
	if (good && !rename(fresh, secondPath)) {
		memcpy(secondKept, secondArduboy.s.eeprom, size);
	} else {
		remove(fresh);
	}
}

void retro_run(void) {
	input_poll_cb();
	optionsRefresh(environ_cb);
	debugOption();
	wifiOption();
	pokeCheats();
	bool const shown = frameShown();
	unsigned const turns = turnPicture();
	if (isUzebox()) {
		uint16_t pads[2] = { 0, 0 };
		// libretro's buttons are numbered in the order a SNES pad sends them
		for (unsigned port = 0; port < 2; port++) {
			if (uzebox.moused[port]) {
				moveMouse(port);
			} else if (port && uzebox.keyed) {
				readKeyboard();
			} else {
				pads[port] = (uint16_t) padHeld(port);
			}
		}
		uzebox.hidden = !shown;
		bool const whole = runFrame(pads);
		if (shown) {
			drawUzebox();
		} else {
			video_cb(video, UZEBOX_WIDTH, UZEBOX_HEIGHT, UZEBOX_WIDTH * sizeof(*video));
		}
		if (whole) {
			playMono(uzebox.sound, uzebox.samples);
		} else {
			playSilence();
		}
		return;
	}
	if (linked && !secondSaved) {
		// Here and not at the load: the frontend puts the save in after it
		secondBegin();
		secondSaved = true;
	}
	if (linked && shown && ++secondWait >= 300) {
		secondWait = 0;
		secondKeep();
	}
	bool whole = true;
	uint8_t const buttons[2] = { arduboyHeld(0, turns), linked ? arduboyHeld(1, turns) : 0 };
	if (linked) {
		arduboyRunLinked(&arduboy, &secondArduboy, buttons[0], buttons[1]);
		for (unsigned i = 0; i < ARDUBOY_SAMPLES; i++) {
			int const both = arduboy.sound[i] + secondArduboy.sound[i];
			arduboy.sound[i] = (int16_t) (both > 32767 ? 32767 : both < -32768 ? -32768 : both);
		}
	} else {
		whole = runFrame((const uint16_t[2]) { buttons[0], 0 });
	}
	if (shown) {
		drawArduboy();
	} else {
		video_cb(video, arduboysWide(), arduboysHigh(), arduboysWide() * sizeof(*video));
	}
	if (whole) {
		playMono(arduboy.sound, ARDUBOY_SAMPLES);
	} else {
		playSilence();
	}
}

static void put16(uint8_t* p, unsigned v) {
	p[0] = (uint8_t) v;
	p[1] = (uint8_t) (v >> 8);
}

static void put32(uint8_t* p, uint32_t v) {
	put16(p, v & 0xFFFF);
	put16(p + 2, v >> 16);
}

// A .7z's files as a .zip that packs nothing, which cart.h reads with all that comes beside a game. For the caller to free.
static uint8_t* sevenZip(const char* archive, size_t* size) {
	enum { LOCAL = 30, CENTRAL = 46, END = 22, MOST = 256 << 20 };
	struct string_list* const files = file_archive_get_file_list(archive, NULL);
	uint8_t* zip = NULL;
	uint8_t* directory = NULL;
	size_t at = 0, listed = 0;
	unsigned count = 0;
	bool good = files != NULL;
	for (size_t i = 0; good && i < files->size && count < 0xFFFF; i++) {
		const char* const name = files->elems[i].data;
		size_t const n = strlen(name);
		char inner[4096];
		void* data = NULL;
		int64_t length = 0;
		if (!n || name[n - 1] == '/' || (size_t) snprintf(inner, sizeof(inner), "%s#%s", archive, name) >= sizeof(inner) ||
			!file_archive_compressed_read(inner, &data, NULL, &length) || !data || length <= 0) {
			free(data);
			continue;
		}
		if ((uint64_t) length > MOST - at) {
			free(data);
			break;
		}
		uint8_t* const more = realloc(zip, at + LOCAL + n + (size_t) length);
		zip = more ? more : zip;
		uint8_t* const longer = realloc(directory, listed + CENTRAL + n);
		directory = longer ? longer : directory;
		good = more && longer;
		if (good) {
			uint8_t* const local = zip + at;
			uint8_t* const central = directory + listed;
			memset(local, 0, LOCAL);
			memset(central, 0, CENTRAL);
			memcpy(local, "PK\3\4", 4);
			memcpy(central, "PK\1\2", 4);
			uint32_t const crc = (uint32_t) crc32(0, data, (uInt) length);
			for (unsigned k = 0; k < 2; k++) {
				uint8_t* const sums = k ? central + 16 : local + 14;
				put32(sums, crc);
				put32(sums + 4, (uint32_t) length);
				put32(sums + 8, (uint32_t) length);
				put16(sums + 12, (unsigned) n);
				memcpy(k ? central + CENTRAL : local + LOCAL, name, n);
			}
			put32(central + 42, (uint32_t) at);
			memcpy(local + LOCAL + n, data, (size_t) length);
			at += LOCAL + n + (size_t) length;
			listed += CENTRAL + n;
			count++;
		}
		free(data);
	}
	uint8_t* const whole = good && count ? realloc(zip, at + listed + END) : NULL;
	if (whole) {
		uint8_t* const end = whole + at + listed;
		memcpy(whole + at, directory, listed);
		memset(end, 0, END);
		memcpy(end, "PK\5\6", 4);
		put16(end + 8, count);
		put16(end + 10, count);
		put32(end + 12, (uint32_t) listed);
		put32(end + 16, (uint32_t) at);
	} else {
		free(zip);
	}
	*size = whole ? at + listed + END : 0;
	free(directory);
	if (files) {
		string_list_free(files);
	}
	return whole;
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

// An SD card's image beside a Uzebox game, or its archive: game.img
static void cardBeside(const char* path) {
	char name[4096];
	const char* const dot = strrchr(path, '.');
	size_t const n = dot && !strpbrk(dot, "/\\") ? (size_t) (dot - path) : strlen(path);
	if (n + 5 > sizeof(name)) {
		return;
	}
	snprintf(name, sizeof(name), "%.*s.img", (int) n, path);
	size_t size;
	uint8_t* const image = arqReadFile(name, &size);
	if (image && !cartGiveCard(&cart, image, size)) {
		free(image);
		if (log_cb) log_cb(RETRO_LOG_WARN, ARQ_NAME ": the SD card image isn't 256 KiB to 1 GiB, so it isn't used\n");
	}
}

static int linkWanted(void) {
	static const struct OptionChoice links[] = { { "disabled", LINK_OFF }, { "beside", LINK_BESIDE }, { "below", LINK_BELOW } };
	return optionChoice(environ_cb, "arq_avr_arduboy_link", links, sizeof(links) / sizeof(*links), LINK_OFF);
}

static void buildArduboy(struct Arduboy* a) {
	static const struct OptionChoice screens[] = { { "ssd1306", SCREEN_SSD1306 }, { "ssd1309", SCREEN_SSD1309 }, { "sh1106", SCREEN_SH1106 } };
	arduboyInit(a, cart.flash);
	arduboyBoard(a, (enum ScreenChip) optionChoice(environ_cb, "arq_avr_arduboy_screen", screens, sizeof(screens) / sizeof(*screens), SCREEN_SSD1306), cart.mini);
	arduboyFx(a, cart.fxData, cart.fxDataSize, cart.fxSave, cart.fxSaveSize);
}

static bool loadCart(const struct retro_game_info* game, const char** why) {
	cartPreferMini(linkWanted() != LINK_OFF);
	// A file the frontend took from an archive is named archive#file. The archive is read again, for the
	// FX data beside the program.
	char archive[4096] = "";
	const char* const hash = game->path ? strrchr(game->path, '#') : NULL;
	if (hash && (size_t) (hash - game->path) < sizeof(archive)) {
		snprintf(archive, sizeof(archive), "%.*s", (int) (hash - game->path), game->path);
	}
	bool const seven = arqHasExtension(archive, "7z");
	if (seven || arqHasExtension(archive, "zip")) {
		size_t size;
		uint8_t* const data = seven ? sevenZip(archive, &size) : arqReadFile(archive, &size);
		bool const good = data && cartLoad(&cart, data, size, hash + 1, why);
		free(data);
		if (good) {
			if (isUzebox()) {
				cardBeside(archive);
			}
			return true;
		}
	}
	uint8_t* own = NULL;
	const uint8_t* data = game->data;
	size_t size = game->size;
	if (game->path && arqHasExtension(game->path, "7z")) {
		data = own = sevenZip(game->path, &size);
	} else if (!data) {
		data = own = arqReadFile(game->path, &size);
	}
	*why = "it can't be read";
	bool const good = data && cartLoad(&cart, data, size, NULL, why);
	if (good && game->path) {
		cartGiveItself(&cart, *archive ? hash + 1 : game->path, data, size);
	}
	free(own);
	if (good && game->path && !*archive && !cart.fxData && !isUzebox()) {
		fxBeside(game->path);
	}
	if (good && game->path && isUzebox()) {
		cardBeside(*archive ? archive : game->path);
	}
	return good;
}

static void describeInputs(void) {
#define PAD(port, id, name) { port, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_##id, name }
#define CROSS(port) PAD(port, UP, "Up"), PAD(port, DOWN, "Down"), PAD(port, LEFT, "Left"), PAD(port, RIGHT, "Right")
#define SNES(port) CROSS(port), PAD(port, B, "B"), PAD(port, A, "A"), PAD(port, Y, "Y"), PAD(port, X, "X"), \
	PAD(port, L, "L"), PAD(port, R, "R"), PAD(port, SELECT, "Select"), PAD(port, START, "Start")
#define STICK(port) { port, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_LEFT, RETRO_DEVICE_ID_ANALOG_X, "D-Pad X" }, \
	{ port, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_LEFT, RETRO_DEVICE_ID_ANALOG_Y, "D-Pad Y" }
#define ARD(port) CROSS(port), STICK(port), PAD(port, B, "A"), PAD(port, A, "B")
	static struct retro_input_descriptor ard[2][24] = { { ARD(0) }, { ARD(0), ARD(1) } };
#define MOUSE(port) CROSS(port), PAD(port, B, "Mouse Left Button"), PAD(port, A, "Mouse Right Button"), \
	{ port, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_LEFT, RETRO_DEVICE_ID_ANALOG_X, "Mouse X" }, \
	{ port, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_LEFT, RETRO_DEVICE_ID_ANALOG_Y, "Mouse Y" }
	static struct retro_input_descriptor uze[2][3][32] = {
		{ { SNES(0), STICK(0), SNES(1), STICK(1) }, { SNES(0), STICK(0), MOUSE(1) }, { SNES(0), STICK(0) } },
		{ { MOUSE(0), SNES(1), STICK(1) }, { MOUSE(0), MOUSE(1) }, { MOUSE(0) } },
	};
	environ_cb(RETRO_ENVIRONMENT_SET_INPUT_DESCRIPTORS, isUzebox() ? uze[mouseIn(0)][keyboardIn() ? 2 : mouseIn(1)] : ard[linked != LINK_OFF]);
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
	linked = isUzebox() ? LINK_OFF : linkWanted();
	secondSaved = false;
	secondWait = 0;
	secondName(game);
	turnedNow = 0;
	turnPicture();
	if (isUzebox()) {
		uzeboxInit(&uzebox, cart.flash);
		uzeboxCard(&uzebox, cart.card, cart.cardSize, cart.cardSectors);
	} else {
		buildArduboy(&arduboy);
		if (linked) {
			buildArduboy(&secondArduboy);
			arduboyLink(&arduboy, &secondArduboy);
			// Two switched on together would be in step to the cycle, as no two are, and take the same turn on the bus
			secondArduboy.s.noise = 0x9E3779B9;
		}
	}
	plugIn();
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
	secondKeep();
	gdbClose();
	netCloseAll();
	debugAsked = false;
	arduboy.debug = uzebox.debug = NULL;
	cartFree(&cart);
	cheatCount = 0;
	loaded = false;
}

unsigned retro_get_region(void) {
	return RETRO_REGION_NTSC;
}

// A state is a mark and a version, then the machine's struct as it stands
#define STATE_MARK 0x56415141u  // "AQAV"
// 1 since 0.1. When a machine's struct changes its number goes up and older states are converted. The Uzebox's 2 has
// the mice after the machine, its 3 the keyboard after them and its 4 the serial port and the Wi-Fi adapter; older ones
// load with those at rest.
#define ARDUBOY_STATE 1u
#define UZEBOX_STATE 4u

static void* machineState(size_t* size) {
	*size = isUzebox() ? uzeboxStateSize(&uzebox) : arduboyStateSize(&arduboy);
	return isUzebox() ? (void*) &uzebox.s : (void*) &arduboy.s;
}

// The mark, the version, the machine and the game's checksum
static void stateHeader(uint32_t header[4]) {
	header[0] = STATE_MARK;
	header[1] = isUzebox() ? UZEBOX_STATE : ARDUBOY_STATE;
	header[2] = cart.machine | (linked ? 0x100u : 0);
	header[3] = (uint32_t) crc32(0, cart.flash, cart.flashSize);
}

_Static_assert(offsetof(struct Uzebox, keyboard) == offsetof(struct Uzebox, mice) + sizeof(uzebox.mice), "saved as one");
_Static_assert(offsetof(struct Uzebox, serial) == offsetof(struct Uzebox, keyboard) + sizeof(uzebox.keyboard), "saved as one");
_Static_assert(offsetof(struct Uzebox, wifi) == offsetof(struct Uzebox, serial) + sizeof(uzebox.serial), "saved as one");

// What comes after the machine, in a state of that version: the Uzebox's ports, or the second Arduboy and both ends of
// the link
static size_t restSize(uint32_t version) {
	if (linked) {
		return arduboyStateSize(&secondArduboy) + 2 * sizeof(struct Twi);
	}
	return !isUzebox() || version < 2 ? 0 : sizeof(uzebox.mice) + (version < 3 ? 0 : sizeof(uzebox.keyboard)) +
		(version < 4 ? 0 : sizeof(uzebox.serial) + sizeof(uzebox.wifi));
}

size_t retro_serialize_size(void) {
	size_t size;
	machineState(&size);
	return loaded ? 16 + size + restSize(UZEBOX_STATE) : 0;
}

bool retro_serialize(void* data, size_t size) {
	size_t length;
	const void* const state = machineState(&length);
	if (!loaded || size < 16 + length + restSize(UZEBOX_STATE)) {
		return false;
	}
	uint32_t header[4];
	stateHeader(header);
	memcpy(data, header, 16);
	memcpy((uint8_t*) data + 16, state, length);
	uint8_t* const rest = (uint8_t*) data + 16 + length;
	if (linked) {
		size_t const second = arduboyStateSize(&secondArduboy);
		memcpy(rest, &secondArduboy.s, second);
		memcpy(rest + second, &arduboy.twi, sizeof(struct Twi));
		memcpy(rest + second + sizeof(struct Twi), &secondArduboy.twi, sizeof(struct Twi));
	} else if (isUzebox()) {
		memcpy(rest, &uzebox.mice, restSize(UZEBOX_STATE));
	}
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
	uint32_t version;
	memcpy(&version, (const uint8_t*) data + 4, 4);
	if (isUzebox() && version && version < UZEBOX_STATE) {
		header[1] = version;
	}
	if (memcmp(data, header, 16) || size < 16 + length + restSize(version)) {
		return false;
	}
	memcpy(state, (const uint8_t*) data + 16, length);
	if (isUzebox()) {
		memset(&uzebox.mice, 0, restSize(UZEBOX_STATE));
		memcpy(&uzebox.mice, (const uint8_t*) data + 16 + length, restSize(version));
		uzeboxLoaded(&uzebox);
	} else {
		if (linked) {
			const uint8_t* const rest = (const uint8_t*) data + 16 + length;
			size_t const second = arduboyStateSize(&secondArduboy);
			memcpy(&secondArduboy.s, rest, second);
			memcpy(&arduboy.twi, rest + second, sizeof(struct Twi));
			memcpy(&secondArduboy.twi, rest + second + sizeof(struct Twi), sizeof(struct Twi));
			secondSaved = true;
		}
		arduboyLoaded(&arduboy);
		if (linked) {
			arduboyLoaded(&secondArduboy);
			if (secondArduboy.s.frameStart != arduboy.s.frameStart) {
				// Only a damaged state has their clocks apart, and side by side they can't run so
				secondArduboy.s = arduboy.s;
				arduboyLink(&arduboy, &secondArduboy);
			}
		}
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
		return !loaded ? 0 : isUzebox() ? uzeboxSaveSize(&uzebox) : arduboySaveSize(&arduboy);
	case RETRO_MEMORY_SYSTEM_RAM:
		return !loaded ? 0 : isUzebox() ? UZEBOX_DATA - UZEBOX_RAM : ARDUBOY_DATA;
	default:
		return 0;
	}
}

void retro_cheat_reset(void) {
	cheatCount = 0;
}

void retro_cheat_set(unsigned index, bool enabled, const char* code) {
	(void) index;
	if (enabled && loaded) {
		addCheats(code);
	}
}
