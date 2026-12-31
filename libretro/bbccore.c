/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "bbccore.h"
#include "colors.h"

#include "bbc/bbc.h"
#include "disks.h"
#include "electron/electron.h"
#include "keys.h"
#include "options.h"
#include "oskline.h"
#include "roms.h"
#include "tapes.h"

#include <file/archive_file.h>
#include <file/file_path.h>
#include <lists/string_list.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <zlib.h>
#include <strings.h>

static retro_environment_t environ_cb;
static struct Bbc bbc;
static struct Electron electron;
static bool loaded, onTape;
static bool isElectron;  // the game's machine is an Electron
// A cartridge's ROMs, first the higher bank's. onTape is set with one too: it's without disks
static uint8_t cartridge[BBCC_ROMS_MOST][BBC_BANK];
static unsigned cartridgeRoms;
static uint16_t colors[16];
static uint16_t video[BBC_WIDTH * BBC_HEIGHT];

// --- Keys, by the number the BBC has for each: its row in the high digit, its column in the low

enum { BK_SHIFT = 0x00, BK_CTRL = 0x01, BK_RETURN = 0x49, BK_SPACE = 0x62, BK_ESCAPE = 0x70, BK_DELETE = 0x59, BK_COPY = 0x69, BK_TAB = 0x60,
	BK_CAPS = 0x40, BK_SHIFTLOCK = 0x50, BK_UP = 0x39, BK_DOWN = 0x29, BK_LEFT = 0x19, BK_RIGHT = 0x79, BK_BREAK = 0x80, KEYS };

static const struct KeysName keyNames[] = {
	{ "Return", BK_RETURN }, { "Space", BK_SPACE }, { "Escape", BK_ESCAPE }, { "Tab", BK_TAB }, { "Delete", BK_DELETE }, { "Copy", BK_COPY },
	{ "Up", BK_UP }, { "Down", BK_DOWN }, { "Left", BK_LEFT }, { "Right", BK_RIGHT }, { "Shift", BK_SHIFT }, { "Ctrl", BK_CTRL },
	{ "Caps Lock", BK_CAPS }, { "Shift Lock", BK_SHIFTLOCK }, { "Break", BK_BREAK },
	{ "A", 0x41 }, { "B", 0x64 }, { "C", 0x52 }, { "D", 0x32 }, { "E", 0x22 }, { "F", 0x43 }, { "G", 0x53 }, { "H", 0x54 }, { "I", 0x25 },
	{ "J", 0x45 }, { "K", 0x46 }, { "L", 0x56 }, { "M", 0x65 }, { "N", 0x55 }, { "O", 0x36 }, { "P", 0x37 }, { "Q", 0x10 }, { "R", 0x33 },
	{ "S", 0x51 }, { "T", 0x23 }, { "U", 0x35 }, { "V", 0x63 }, { "W", 0x21 }, { "X", 0x42 }, { "Y", 0x44 }, { "Z", 0x61 },
	{ "0", 0x27 }, { "1", 0x30 }, { "2", 0x31 }, { "3", 0x11 }, { "4", 0x12 }, { "5", 0x13 }, { "6", 0x34 }, { "7", 0x24 }, { "8", 0x15 }, { "9", 0x26 },
	{ "f0", 0x20 }, { "f1", 0x71 }, { "f2", 0x72 }, { "f3", 0x73 }, { "f4", 0x14 }, { "f5", 0x74 }, { "f6", 0x75 }, { "f7", 0x16 }, { "f8", 0x76 }, { "f9", 0x77 },
	{ "-", 0x17 }, { "^", 0x18 }, { "\\", 0x78 }, { "@", 0x47 }, { "[", 0x38 }, { "_", 0x28 }, { ";", 0x57 }, { ":", 0x48 }, { "]", 0x58 },
	{ ",", 0x66 }, { ".", 0x67 }, { "/", 0x68 }, { NULL, 0 },
};

// The letters and digits by what they say, the signs by where they are
static const struct KeysHeld heldKeys[] = {
	{ RETROK_a, 0x41, -1 }, { RETROK_b, 0x64, -1 }, { RETROK_c, 0x52, -1 }, { RETROK_d, 0x32, -1 }, { RETROK_e, 0x22, -1 }, { RETROK_f, 0x43, -1 },
	{ RETROK_g, 0x53, -1 }, { RETROK_h, 0x54, -1 }, { RETROK_i, 0x25, -1 }, { RETROK_j, 0x45, -1 }, { RETROK_k, 0x46, -1 }, { RETROK_l, 0x56, -1 },
	{ RETROK_m, 0x65, -1 }, { RETROK_n, 0x55, -1 }, { RETROK_o, 0x36, -1 }, { RETROK_p, 0x37, -1 }, { RETROK_q, 0x10, -1 }, { RETROK_r, 0x33, -1 },
	{ RETROK_s, 0x51, -1 }, { RETROK_t, 0x23, -1 }, { RETROK_u, 0x35, -1 }, { RETROK_v, 0x63, -1 }, { RETROK_w, 0x21, -1 }, { RETROK_x, 0x42, -1 },
	{ RETROK_y, 0x44, -1 }, { RETROK_z, 0x61, -1 },
	{ RETROK_0, 0x27, -1 }, { RETROK_1, 0x30, -1 }, { RETROK_2, 0x31, -1 }, { RETROK_3, 0x11, -1 }, { RETROK_4, 0x12, -1 }, { RETROK_5, 0x13, -1 },
	{ RETROK_6, 0x34, -1 }, { RETROK_7, 0x24, -1 }, { RETROK_8, 0x15, -1 }, { RETROK_9, 0x26, -1 },
	{ RETROK_KP0, 0x27, -1 }, { RETROK_KP1, 0x30, -1 }, { RETROK_KP2, 0x31, -1 }, { RETROK_KP3, 0x11, -1 }, { RETROK_KP4, 0x12, -1 },
	{ RETROK_KP5, 0x13, -1 }, { RETROK_KP6, 0x34, -1 }, { RETROK_KP7, 0x24, -1 }, { RETROK_KP8, 0x15, -1 }, { RETROK_KP9, 0x26, -1 },
	{ RETROK_KP_PERIOD, 0x67, -1 }, { RETROK_KP_MINUS, 0x17, -1 }, { RETROK_KP_DIVIDE, 0x68, -1 }, { RETROK_KP_PLUS, 0x57, BK_SHIFT },
	{ RETROK_KP_MULTIPLY, 0x48, BK_SHIFT }, { RETROK_KP_ENTER, BK_RETURN, -1 },
	{ RETROK_MINUS, 0x17, -1 }, { RETROK_EQUALS, 0x18, -1 }, { RETROK_LEFTBRACKET, 0x38, -1 }, { RETROK_RIGHTBRACKET, 0x58, -1 },
	{ RETROK_BACKSLASH, 0x78, -1 }, { RETROK_SEMICOLON, 0x57, -1 }, { RETROK_QUOTE, 0x48, -1 }, { RETROK_BACKQUOTE, 0x47, -1 }, { RETROK_HOME, 0x28, -1 },
	{ RETROK_COMMA, 0x66, -1 }, { RETROK_PERIOD, 0x67, -1 }, { RETROK_SLASH, 0x68, -1 }, { RETROK_SPACE, BK_SPACE, -1 },
	{ RETROK_RETURN, BK_RETURN, -1 }, { RETROK_ESCAPE, BK_ESCAPE, -1 }, { RETROK_TAB, BK_TAB, -1 }, { RETROK_BACKSPACE, BK_DELETE, -1 },
	{ RETROK_DELETE, BK_DELETE, -1 }, { RETROK_END, BK_COPY, -1 }, { RETROK_LEFT, BK_LEFT, -1 }, { RETROK_RIGHT, BK_RIGHT, -1 },
	{ RETROK_UP, BK_UP, -1 }, { RETROK_DOWN, BK_DOWN, -1 }, { RETROK_LSHIFT, BK_SHIFT, -1 }, { RETROK_RSHIFT, BK_SHIFT, -1 },
	{ RETROK_LCTRL, BK_CTRL, -1 }, { RETROK_RCTRL, BK_CTRL, -1 }, { RETROK_CAPSLOCK, BK_CAPS, -1 }, { RETROK_LALT, BK_SHIFTLOCK, -1 },
	{ RETROK_F1, 0x71, -1 }, { RETROK_F2, 0x72, -1 }, { RETROK_F3, 0x73, -1 }, { RETROK_F4, 0x14, -1 }, { RETROK_F5, 0x74, -1 }, { RETROK_F6, 0x75, -1 },
	{ RETROK_F7, 0x16, -1 }, { RETROK_F8, 0x76, -1 }, { RETROK_F9, 0x77, -1 }, { RETROK_F10, 0x20, -1 }, { RETROK_F12, BK_BREAK, -1 },
	{ RETROK_UNKNOWN, -1, -1 },
};

// The Electron's keys for the BBC's: its column in the high digit and its row in the low, and what's held with it. It has
// fewer, with more on each: the function keys are the digits' with Func, which is also Caps Lock
enum { EK_SHIFT = 0xD3, EK_CTRL = 0xD2, EK_FUNC = 0xD1 };
static const struct { uint8_t bbc, key, with; } electronKeys[] = {
	{ BK_SHIFT, EK_SHIFT, 0 }, { BK_CTRL, EK_CTRL, 0 }, { BK_TAB, EK_FUNC, 0 }, { BK_CAPS, EK_FUNC, 0 }, { BK_ESCAPE, 0xD0, 0 }, { BK_RETURN, 0x12, 0 },
	{ BK_DELETE, 0x13, 0 }, { BK_COPY, 0x01, 0 }, { BK_SPACE, 0x03, 0 }, { BK_RIGHT, 0x00, 0 }, { BK_LEFT, 0x10, 0 }, { BK_DOWN, 0x11, 0 }, { BK_UP, 0x21, 0 },
	{ 0x17, 0x20, 0 }, { 0x48, 0x22, 0 }, { 0x57, 0x32, 0 }, { 0x68, 0x33, 0 }, { 0x67, 0x43, 0 }, { 0x66, 0x53, 0 },
	{ 0x18, 0x10, EK_SHIFT }, { 0x47, 0x30, EK_SHIFT }, { 0x38, 0x01, EK_SHIFT }, { 0x28, 0x11, EK_SHIFT }, { 0x78, 0x00, EK_CTRL }, { 0x58, 0x01, EK_CTRL },
	{ 0x27, 0x30, 0 }, { 0x37, 0x31, 0 }, { 0x26, 0x40, 0 }, { 0x36, 0x41, 0 }, { 0x56, 0x42, 0 }, { 0x15, 0x50, 0 }, { 0x25, 0x51, 0 }, { 0x46, 0x52, 0 },
	{ 0x24, 0x60, 0 }, { 0x35, 0x61, 0 }, { 0x45, 0x62, 0 }, { 0x65, 0x63, 0 }, { 0x34, 0x70, 0 }, { 0x44, 0x71, 0 }, { 0x54, 0x72, 0 }, { 0x55, 0x73, 0 },
	{ 0x13, 0x80, 0 }, { 0x23, 0x81, 0 }, { 0x53, 0x82, 0 }, { 0x64, 0x83, 0 }, { 0x12, 0x90, 0 }, { 0x33, 0x91, 0 }, { 0x43, 0x92, 0 }, { 0x63, 0x93, 0 },
	{ 0x11, 0xA0, 0 }, { 0x22, 0xA1, 0 }, { 0x32, 0xA2, 0 }, { 0x52, 0xA3, 0 }, { 0x31, 0xB0, 0 }, { 0x21, 0xB1, 0 }, { 0x51, 0xB2, 0 }, { 0x42, 0xB3, 0 },
	{ 0x30, 0xC0, 0 }, { 0x10, 0xC1, 0 }, { 0x41, 0xC2, 0 }, { 0x61, 0xC3, 0 },
	{ 0x20, 0x30, EK_FUNC }, { 0x71, 0xC0, EK_FUNC }, { 0x72, 0xB0, EK_FUNC }, { 0x73, 0xA0, EK_FUNC }, { 0x14, 0x90, EK_FUNC }, { 0x74, 0x80, EK_FUNC },
	{ 0x75, 0x70, EK_FUNC }, { 0x16, 0x60, EK_FUNC }, { 0x76, 0x50, EK_FUNC }, { 0x77, 0x40, EK_FUNC },
};

// The keyboard on the screen, laid out as the BBC's
#define K(label, row, x, width, key) { label, row, x, width, 0, key }
static const struct OskKey keyboardKeys[] = {
	K("F0", 0, 1, 3, 0x20), K("F1", 0, 4, 3, 0x71), K("F2", 0, 7, 3, 0x72), K("F3", 0, 10, 3, 0x73), K("F4", 0, 13, 3, 0x14), K("F5", 0, 16, 3, 0x74),
	K("F6", 0, 19, 3, 0x75), K("F7", 0, 22, 3, 0x16), K("F8", 0, 25, 3, 0x76), K("F9", 0, 28, 3, 0x77), K("BRK", 0, 31, 4, BK_BREAK),
	K("ESC", 1, 0, 3, BK_ESCAPE), K("1\n!", 1, 3, 2, 0x30), K("2\n\"", 1, 5, 2, 0x31), K("3\n#", 1, 7, 2, 0x11), K("4\n$", 1, 9, 2, 0x12), K("5\n%", 1, 11, 2, 0x13),
	K("6\n&", 1, 13, 2, 0x34), K("7\n'", 1, 15, 2, 0x24), K("8\n(", 1, 17, 2, 0x15), K("9\n)", 1, 19, 2, 0x26), K("0", 1, 21, 2, 0x27), K("-\n=", 1, 23, 2, 0x17),
	K("\3\n\4", 1, 25, 3, 0x18), K("\\\n|", 1, 28, 2, 0x78), K("{", 1, 30, 2, BK_LEFT), K("}", 1, 32, 2, BK_RIGHT),
	K("TAB", 2, 0, 4, BK_TAB), K("Q", 2, 4, 2, 0x10), K("W", 2, 6, 2, 0x21), K("E", 2, 8, 2, 0x22), K("R", 2, 10, 2, 0x33), K("T", 2, 12, 2, 0x23),
	K("Y", 2, 14, 2, 0x44), K("U", 2, 16, 2, 0x35), K("I", 2, 18, 2, 0x25), K("O", 2, 20, 2, 0x36), K("P", 2, 22, 2, 0x37), K("@", 2, 24, 2, 0x47),
	K("[\n\5", 2, 26, 2, 0x38), K("_", 2, 28, 3, 0x28), K("^", 2, 31, 2, BK_UP), K("~", 2, 33, 2, BK_DOWN),
	K("CAP", 3, 0, 3, BK_CAPS), K("CTL", 3, 3, 3, BK_CTRL), K("A", 3, 6, 2, 0x41), K("S", 3, 8, 2, 0x51), K("D", 3, 10, 2, 0x32), K("F", 3, 12, 2, 0x43),
	K("G", 3, 14, 2, 0x53), K("H", 3, 16, 2, 0x54), K("J", 3, 18, 2, 0x45), K("K", 3, 20, 2, 0x46), K("L", 3, 22, 2, 0x56), K(";\n+", 3, 24, 2, 0x57),
	K(":\n*", 3, 26, 2, 0x48), K("]\n\6", 3, 28, 2, 0x58), K("RETURN", 3, 30, 5, BK_RETURN),
	K("SHIFT\n\1", 4, 0, 5, BK_SHIFT), K("Z", 4, 5, 2, 0x61), K("X", 4, 7, 2, 0x42), K("C", 4, 9, 2, 0x52), K("V", 4, 11, 2, 0x63), K("B", 4, 13, 2, 0x64),
	K("N", 4, 15, 2, 0x55), K("M", 4, 17, 2, 0x65), K(",\n<", 4, 19, 2, 0x66), K(".\n>", 4, 21, 2, 0x67), K("/\n?", 4, 23, 2, 0x68),
	K("SPACE", 4, 25, 4, BK_SPACE), K("DEL", 4, 29, 3, BK_DELETE), K("CPY", 4, 32, 3, BK_COPY),
};
#undef K
enum { KEYBOARD_KEYS = sizeof(keyboardKeys) / sizeof(*keyboardKeys) };
static const struct OskPage keyboardPage = { "KEYBOARD", keyboardKeys, KEYBOARD_KEYS, "DEL", "RETURN" };

// The Electron's has the same keys, but some type something else with Shift: those signs are on its 0, arrows and Copy
static const struct OskPage* electronPage(void) {
	static const struct { uint8_t key; const char* label; } differ[] = {
		{ 0x27, "0\n@" }, { 0x18, "\3" }, { 0x78, "\\" }, { 0x38, "[" }, { 0x58, "]" }, { BK_LEFT, "{\n\3" }, { BK_RIGHT, "}\n|" },
		{ BK_DOWN, "~\n_" }, { BK_COPY, "CPY\n[" },
	};
	static struct OskKey keys[KEYBOARD_KEYS];
	static const struct OskPage page = { "KEYBOARD", keys, KEYBOARD_KEYS, "DEL", "RETURN" };
	memcpy(keys, keyboardKeys, sizeof(keys));
	for (unsigned i = 0; i < KEYBOARD_KEYS; i++) {
		for (size_t d = 0; d < sizeof(differ) / sizeof(*differ); d++) {
			keys[i].label = keys[i].code == differ[d].key ? differ[d].label : keys[i].label;
		}
	}
	return &page;
}

// Controller 1's buttons, each with a key: at first those most games have, Z, X, : and / to move and Return to fire
static const struct {
	unsigned id;
	const char* option;
	int key;  // until the player picks another
} buttons[] = {
	{ RETRO_DEVICE_ID_JOYPAD_UP, "arq_mos_bbc_key_up", 0x48 },
	{ RETRO_DEVICE_ID_JOYPAD_DOWN, "arq_mos_bbc_key_down", 0x68 },
	{ RETRO_DEVICE_ID_JOYPAD_LEFT, "arq_mos_bbc_key_left", 0x61 },
	{ RETRO_DEVICE_ID_JOYPAD_RIGHT, "arq_mos_bbc_key_right", 0x42 },
	{ RETRO_DEVICE_ID_JOYPAD_B, "arq_mos_bbc_key_b", BK_RETURN },
	{ RETRO_DEVICE_ID_JOYPAD_A, "arq_mos_bbc_key_a", BK_SPACE },
	{ RETRO_DEVICE_ID_JOYPAD_X, "arq_mos_bbc_key_x", BK_SHIFT },
	{ RETRO_DEVICE_ID_JOYPAD_Y, "arq_mos_bbc_key_y", BK_ESCAPE },
	{ RETRO_DEVICE_ID_JOYPAD_START, "arq_mos_bbc_key_start", BK_SPACE },
	{ RETRO_DEVICE_ID_JOYPAD_L, "arq_mos_bbc_key_l", 0x30 },
	{ RETRO_DEVICE_ID_JOYPAD_R, "arq_mos_bbc_key_r", 0x31 },
	{ RETRO_DEVICE_ID_JOYPAD_L2, "arq_mos_bbc_key_l2", -1 },
	{ RETRO_DEVICE_ID_JOYPAD_L3, "arq_mos_bbc_key_l3", -1 },
	{ RETRO_DEVICE_ID_JOYPAD_R3, "arq_mos_bbc_key_r3", -1 },
};
enum { BUTTONS = sizeof(buttons) / sizeof(*buttons) };
static int buttonKeys[BUTTONS];
_Static_assert((int) ELK_WIDTH == BBC_WIDTH && (int) ELK_HEIGHT == BBC_HEIGHT && (int) ELK_MAX_SAMPLES == BBC_MAX_SAMPLES && (int) ELK_SAMPLE_RATE == BBC_SAMPLE_RATE, "one picture and sound for both");
static bool breakHeld;
// Frames that Shift is still held for after power on, which starts a disk; and since the drive was last busy. The Electron's
// ADFS only starts one after Break, so there Shift goes down later, with the last SHIFT_FRAMES to go, and then Break
enum { BOOT_FRAMES = 60, ELECTRON_BOOT_FRAMES = 160, SHIFT_FRAMES = 70, DRIVE_STOPS = 50 };
static uint8_t bootFrames;
// A tape's command is typed instead: a key goes down every eighth frame, from this one on. typed counts the frames
enum { TYPE_FROM = 60, TYPE_EACH = 8, TYPED_MOST = 200 };
static uint8_t typed;
static unsigned driveIdle;
static int protectOption;  // -1 for by the disk

static bool pressed[KEYS];

static void press(int key) {
	if (key >= 0 && key < KEYS) {
		pressed[key] = true;
	}
}

static void pressOsk(const struct OskKey* key) {
	press((int) key->code);
}

void bbccPrepareOptions(struct retro_core_option_v2_definition* definitions) {
	keysOptions(definitions, "arq_mos_bbc_key_", keyNames);
}

static void descriptors(void) {
	static struct retro_input_descriptor d[BUTTONS + 8];
	static char names[BUTTONS][40];
	unsigned n = 0;
	for (int i = 0; i < BUTTONS; i++) {
		names[i][0] = 0;
		bool const fires = buttons[i].id == RETRO_DEVICE_ID_JOYPAD_B || buttons[i].id == RETRO_DEVICE_ID_JOYPAD_A;
		for (const struct KeysName* k = keyNames; k->name; k++) {
			if (k->key == buttonKeys[i]) {
				snprintf(names[i], sizeof(names[i]), fires ? "Joystick Fire / Key: %s" : "Key: %s", k->name);
			}
		}
		if (fires && !names[i][0]) {
			snprintf(names[i], sizeof(names[i]), "Joystick Fire");
		}
		if (names[i][0]) {
			d[n++] = (struct retro_input_descriptor) { 0, RETRO_DEVICE_JOYPAD, 0, buttons[i].id, names[i] };
		}
	}
	for (unsigned port = 0; port < 2; port++) {
		d[n++] = (struct retro_input_descriptor) { port, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_LEFT, RETRO_DEVICE_ID_ANALOG_X, "Joystick Left / Right" };
		d[n++] = (struct retro_input_descriptor) { port, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_LEFT, RETRO_DEVICE_ID_ANALOG_Y, "Joystick Up / Down" };
	}
	d[n++] = (struct retro_input_descriptor) { 1, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_B, "Joystick Fire" };
	if (oskHas()) {
		d[n++] = (struct retro_input_descriptor) { 0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_SELECT, "On-Screen Keyboard" };
	}
	d[n++] = (struct retro_input_descriptor) { 0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_R2, "Fast-Forward" };
	d[n] = (struct retro_input_descriptor) { 0 };
	environ_cb(RETRO_ENVIRONMENT_SET_INPUT_DESCRIPTORS, d);
}

static void protectDisk(void) {
	struct ArqDisk* const disk = bbc.drives.disk[0];
	// An .fsd is an original, which had no notch to write by; some look for that
	bbc.drives.protect[0] = bbc.masterDrives.protect[0] = electron.drives.protect[0] = protectOption >= 0 ? protectOption : disk && arqDiskKind(disk) == ARQ_DISK_FSD;
}

void bbccReadOptions(void) {
	const char* const picture = optionValue(environ_cb, "arq_mos_bbc_picture");
	uint32_t const light = !picture ? 0 : !strcmp(picture, "white") ? 0xFFFFFF : !strcmp(picture, "green") ? 0x40FF60 :
		!strcmp(picture, "amber") ? 0xFFB000 : 0;
	for (unsigned i = 0; i < 8; i++) {
		uint32_t c = (i & 1 ? 0xFF0000 : 0) | (i & 2 ? 0x00FF00 : 0) | (i & 4 ? 0x0000FF : 0);
		if (light) {
			// As bright as the colour is on a black and white screen
			unsigned const y = (i & 1 ? 77 : 0) + (i & 2 ? 150 : 0) + (i & 4 ? 29 : 0);
			c = ((light >> 16) * y >> 8) << 16 | ((light >> 8 & 0xFF) * y >> 8) << 8 | ((light & 0xFF) * y >> 8);
		}
		colors[i] = (uint16_t) ((c >> 8 & 0xF800) | (c >> 5 & 0x07E0) | (c >> 3 & 0x001F));
	}
	const char* const protect = optionValue(environ_cb, "arq_mos_bbc_protect");
	protectOption = !protect || !strcmp(protect, "auto") ? -1 : !strcmp(protect, "enabled");
	protectDisk();
	bbc.tapeSpeed = electron.tapeSpeed = optionIs(environ_cb, "arq_mos_bbc_tape", "original") ? 1 : 8;
	const struct OskPage* const pages[] = { isElectron ? electronPage() : &keyboardPage };
	oskUse(pages, optionIs(environ_cb, "arq_mos_bbc_osk", "disabled") ? 0 : 1);
	oskSquarePixels(false);
	oskPadThumbs(optionIs(environ_cb, "arq_mos_osk_thumbs", "buttons"));
	for (int i = 0; i < BUTTONS; i++) {
		buttonKeys[i] = keysOption(environ_cb, buttons[i].option, keyNames, buttons[i].key);
	}
	descriptors();
}

// Whether ADFS wrote the disk. What a drive read (.fdi) doesn't say, but only ADFS's is in double density, with its marks
static bool isAdfs(struct ArqDisk* disk) {
	if (arqDiskKind(disk) != ARQ_DISK_FDI) {
		return arqDiskKind(disk) == ARQ_DISK_ADFS;
	}
	const struct ArqDiskTrack* const t = arqDiskTrack(disk, 0, 0);
	uint32_t last = 0;
	for (uint32_t i = 0; i < t->count; i++) {
		last = last << 1 | (t->cells[i >> 3] >> (~i & 7) & 1);
		if (last == 0x44894489) {
			return true;
		}
	}
	return false;
}

// --- ROMs

static bool electronOn(void) {
	static const char* const sets[] = { "electron.zip", NULL };
	static uint8_t rom[2 * ELK_BANK];
	if (!romsRead(environ_cb, sets, "os_basic.ic2", 0xb997f9cb, rom, sizeof(rom))) {
		struct retro_message message = { "arqMOS: the Electron needs electron.zip in the system folder", 600 };
		environ_cb(RETRO_ENVIRONMENT_SET_MESSAGE, &message);
		return false;
	}
	memset(electron.roms.banks, 0xFF, sizeof(electron.roms.banks));
	memcpy(electron.roms.banks[10], rom, ELK_BANK);
	memcpy(electron.roms.banks[11], rom, ELK_BANK);
	memcpy(electron.roms.os, rom + ELK_BANK, ELK_BANK);
	// The Plus 1, with a cartridge in its first slot
	for (unsigned i = 0; i < cartridgeRoms; i++) {
		memcpy(electron.roms.banks[3 - i], cartridge[i], ELK_BANK);
	}
	// The Plus 3, with the ROM for the disk's kind. The DFS of the Advanced Plus 4 has its own RAM for what the other keeps at
	// 0E00 to 18FF, where many disks' programs go, so it's the better one
	struct ArqDisk* const disk = electron.drives.disk[0];
	bool const adfs = !disk || isAdfs(disk);
	static const char* const plus3[] = { "electron_plus3.zip", NULL };
	electron.plus3 = !onTape;
	static const char* const plus4[] = { "ap34.zip", "ap4.zip", "electron_plus3.zip", NULL };
	electron.plus3Ram = electron.plus3 && !adfs && romsRead(environ_cb, plus4, "acp1770-dfs-2.20.rom", 0xc42ef768, electron.roms.banks[4], ELK_BANK);
	if (electron.plus3 && !electron.plus3Ram && !romsRead(environ_cb, plus3, adfs ? "adfs.rom" : "acp_dfs1770_200.rom", adfs ? 0x3289bdc6 : 0x5a3a13c7, electron.roms.banks[4], ELK_BANK)) {
		struct retro_message message = { "arqMOS: the Electron's disks need electron_plus3.zip in the system folder", 600 };
		environ_cb(RETRO_ENVIRONMENT_SET_MESSAGE, &message);
		return false;
	}
	electron.drives.heads[0] = 2;
	electron.drives.cylinders = 82;
	electron.drives.kind = WD179X_1770;
	electron.plus1 = cartridgeRoms || optionIs(environ_cb, "arq_mos_bbc_plus1", "enabled");
	static const char* const plus1[] = { "electron_plus1.zip", NULL };
	uint8_t* const own = electron.roms.banks[12];
	if (electron.plus1 && romsRead(environ_cb, plus1, "plus1.rom", 0xac30b0ed, own, ELK_BANK / 4)) {
		for (unsigned i = 1; i < 4; i++) {
			memcpy(own + i * (ELK_BANK / 4), own, ELK_BANK / 4);
		}
	} else if (electron.plus1) {
		struct retro_message message = { "arqMOS: the Electron's joystick needs electron_plus1.zip in the system folder", 480 };
		environ_cb(RETRO_ENVIRONMENT_SET_MESSAGE, &message);
	}
	memset(electron.keys, 0, sizeof(electron.keys));
	electronPower(&electron);
	bool const starts = !optionIs(environ_cb, "arq_mos_bbc_boot", "disabled");
	bootFrames = starts && !onTape ? ELECTRON_BOOT_FRAMES : 0;
	typed = starts && onTape && !cartridgeRoms ? 0 : TYPED_MOST;
	electronInsertTape(&electron, onTape ? tapesIn() : NULL);
	return true;
}

static bool masterOn(void) {
	static const char* const sets[] = { "bbcm.zip", "saa5050.zip", NULL };
	static uint8_t rom[8][BBC_BANK];
	if (!romsRead(environ_cb, sets, "mos320.ic24", 0x0f747ebe, rom[0], sizeof(rom)) || !romsRead(environ_cb, sets, "saa5050", 0x201490f3, bbc.roms.font, BBC_FONT_SIZE)) {
		struct retro_message message = { "arqMOS: the BBC Master needs bbcm.zip and saa5050.zip in the system folder", 600 };
		environ_cb(RETRO_ENVIRONMENT_SET_MESSAGE, &message);
		return false;
	}
	memset(bbc.roms.ram, 0, sizeof(bbc.roms.ram));
	memset(bbc.roms.banks, 0xFF, sizeof(bbc.roms.banks));
	memcpy(bbc.roms.os, rom[0], BBC_BANK);
	memcpy(bbc.roms.banks[9], rom[1], 7 * BBC_BANK);
	bbc.masterDrives.heads[0] = 2;
	bbc.masterDrives.cylinders = 82;
	bbc.masterDrives.kind = WD179X_1770;
	// A cartridge has the first two banks
	for (unsigned i = 0; i < cartridgeRoms; i++) {
		memcpy(bbc.roms.banks[i], cartridge[i], BBC_BANK);
	}
	memset(bbc.keys, 0, sizeof(bbc.keys));
	bbcPower(&bbc);
	bootFrames = cartridgeRoms || optionIs(environ_cb, "arq_mos_bbc_boot", "disabled") ? 0 : BOOT_FRAMES;
	typed = TYPED_MOST;
	bbcInsertTape(&bbc, NULL);
	return true;
}

// Its clock's chip as it comes: the settings the ROMs' set has, and the time by the clock on the wall
static void masterClock(void) {
	static const char* const sets[] = { "bbcm.zip", NULL };
	uint8_t* const clock = bbc.master.clock;
	if (!romsRead(environ_cb, sets, "mos320.cmos", 0xc7f9e85a, clock, sizeof(bbc.master.clock))) {
		memset(clock, 0, sizeof(bbc.master.clock));
	}
	time_t const now = time(NULL);
	struct tm* const local = localtime(&now);
	if (local) {
		int const parts[][2] = { { 0, local->tm_sec < 60 ? local->tm_sec : 59 }, { 2, local->tm_min }, { 4, local->tm_hour }, { 6, local->tm_wday + 1 },
			{ 7, local->tm_mday }, { 8, local->tm_mon + 1 }, { 9, local->tm_year % 100 } };
		for (size_t i = 0; i < sizeof(parts) / sizeof(*parts); i++) {
			clock[parts[i][0]] = (uint8_t) (parts[i][1] / 10 << 4 | parts[i][1] % 10);
		}
	}
}

static bool powerOn(void) {
	if (isElectron) {
		return electronOn();
	}
	if (bbc.isMaster) {
		return masterOn();
	}
	static const char* const sets[] = { "bbcb.zip", "bbc_acorn8271.zip", "saa5050.zip", NULL };
	memset(&bbc.roms, 0, sizeof(bbc.roms));
	memset(bbc.roms.banks, 0xFF, sizeof(bbc.roms.banks));
	bool const later = optionIs(environ_cb, "arq_mos_bbc_dfs", "dnfs120");
	uint8_t* const filing = bbc.roms.banks[0];
	bool good = romsRead(environ_cb, sets, "os12.rom", 0x3c14fc70, bbc.roms.os, BBC_BANK) &&
		romsRead(environ_cb, sets, "basic2.rom", 0x79434781, bbc.roms.banks[15], BBC_BANK) &&
		romsRead(environ_cb, sets, "saa5050", 0x201490f3, bbc.roms.font, BBC_FONT_SIZE);
	// A tape's games have the memory that the disk's ROM would take
	good = good && (onTape || (later ? romsRead(environ_cb, sets, "dnfs120.rom", 0x8ccd2157, filing, BBC_BANK) :
		romsRead(environ_cb, sets, "dfs090.rom", 0x3ce609cf, filing, BBC_BANK / 2)));
	if (!good) {
		struct retro_message message = { "arqMOS: the BBC Micro needs bbcb.zip, bbc_acorn8271.zip and saa5050.zip in the system folder", 600 };
		environ_cb(RETRO_ENVIRONMENT_SET_MESSAGE, &message);
		return false;
	}
	if (!later && !onTape) {
		memcpy(filing + BBC_BANK / 2, filing, BBC_BANK / 2);  // an 8 KiB ROM is there twice
	}
	for (unsigned i = 0; i < cartridgeRoms; i++) {
		memcpy(bbc.roms.banks[14 - i], cartridge[i], BBC_BANK);
	}
	memset(bbc.keys, 0, sizeof(bbc.keys));
	bbcPower(&bbc);
	bool const starts = !optionIs(environ_cb, "arq_mos_bbc_boot", "disabled");
	bootFrames = starts && !onTape ? BOOT_FRAMES : 0;
	typed = starts && onTape && !cartridgeRoms ? 0 : TYPED_MOST;
	bbcInsertTape(&bbc, onTape ? tapesIn() : NULL);
	return true;
}

// --- Disks and tapes

static void insertTape(struct ArqTape* tape) {
	if (isElectron) {
		electronInsertTape(&electron, tape);
	} else {
		bbcInsertTape(&bbc, tape);
	}
}

static struct ArqDisk* openAcorn(const uint8_t* data, size_t size, const char* name) {
	(void) name;
	return arqDiskOpenAcorn(data, size);
}

static const struct DisksKind acorns = {
	openAcorn, arqDiskClose, arqDiskChanged, arqDiskChangesSize, arqDiskChangesMost, arqDiskChangesSave, arqDiskChangesLoad,
};

static void insertDisk(struct ArqDisk* disk, unsigned side) {
	(void) side;
	bbc.drives.disk[0] = bbc.masterDrives.disk[0] = electron.drives.disk[0] = disk;
	protectDisk();
	i8271Changed(&bbc.fdc);
	wd179xChanged(&electron.fdc);
}

bool bbccIsOurs(const char* path) {
	const char* const end = path ? strrchr(path, '.') : NULL;
	if (end && !strcasecmp(end, ".m3u")) {
		// The first line that isn't a comment
		FILE* const f = fopen(path, "r");
		char line[4096];
		bool ours = false;
		while (f && fgets(line, sizeof(line), f)) {
			line[strcspn(line, "\r\n")] = 0;
			if (line[0] && line[0] != '#') {
				ours = disksIs(line, BBCC_DISKS "|" BBCC_TAPES);
				break;
			}
		}
		if (f) {
			fclose(f);
		}
		return ours;
	}
	if (disksIs(path, BBCC_DISKS "|" BBCC_TAPES)) {
		return true;
	}
	if (!path || strchr(path, '#') || !path_is_compressed_file(path)) {
		return false;
	}
	struct string_list* const list = file_archive_get_file_list(path, BBCC_DISKS "|" BBCC_TAPES);
	bool const any = list && list->size;
	string_list_free(list);
	return any;
}

static void closeMedia(void) {
	if (onTape) {
		tapesClose();
	} else {
		disksClose();
	}
	onTape = false;
	bbc.drives.disk[0] = bbc.masterDrives.disk[0] = electron.drives.disk[0] = NULL;
	bbc.tape = NULL;
	electron.tape = NULL;
	isElectron = bbc.isMaster = false;
	cartridgeRoms = 0;
}

// The two machines' tapes look the same: a folder or a file named for the Electron tells them apart
static bool named(const char* path, const char* const* names) {
	for (const char* p = path; p && *p; p++) {
		for (unsigned i = 0; names[i]; i++) {
			if (!strncasecmp(p, names[i], strlen(names[i]))) {
				return true;
			}
		}
	}
	return false;
}

static bool machineNamed(const char* path, const char* option, const char* const* names) {
	const char* const machine = optionValue(environ_cb, "arq_mos_bbc_machine");
	return machine && strcmp(machine, "auto") ? !strcmp(machine, option) : named(path, names);
}

static bool electronNamed(const char* path) {
	static const char* const names[] = { "electron", NULL };
	return machineNamed(path, "electron", names);
}

static bool masterNamed(const char* path) {
	// (MAME's sets for it are bbcm_flop and bbcmc_flop; bbcmicro is the BBC Micro's own)
	static const char* const names[] = { "bbc master", "bbcmaster", "bbc_master", "bbc-master", "bbcm_", "bbcmc_", NULL };
	return machineNamed(path, "master", names);
}

static bool start(void) {
	if (!powerOn()) {
		closeMedia();
		return false;
	}
	loaded = true;
	breakHeld = false;
	driveIdle = DRIVE_STOPS;
	bbccReadOptions();
	static struct retro_memory_descriptor memory;
	static struct retro_memory_map map = { &memory, 1 };
	memory = (struct retro_memory_descriptor) { RETRO_MEMDESC_SYSTEM_RAM, bbccRam(), 0, 0, 0, 0, sizeof(bbc.ram), NULL };
	environ_cb(RETRO_ENVIRONMENT_SET_MEMORY_MAPS, &map);
	return true;
}

bool bbccLoad(retro_environment_t environment, const struct retro_game_info* game) {
	environ_cb = environment;
	bbccUnload();
	struct DisksGame const how = { .extensions = BBCC_DISKS, .cylinders = 80, .heads = 2, .insert = insertDisk, .kind = &acorns };
	static struct TapesGame const tapes = { .extensions = BBCC_TAPES, .others = BBCC_DISKS, .insert = insertTape };
	isElectron = game && electronNamed(game->path);
	onTape = tapesOpen(environ_cb, game, &tapes);
	if (!onTape && !disksOpen(environ_cb, NULL, game, &how)) {
		struct retro_message message = { "arqMOS: this isn't a BBC Micro, Master or Electron disk or tape it knows", 480 };
		environ_cb(RETRO_ENVIRONMENT_SET_MESSAGE, &message);
		return false;
	}
	// (The BBC Micro's controller can't read ADFS's disks)
	struct ArqDisk* const disk = bbc.drives.disk[0];
	bbc.isMaster = !onTape && !isElectron && disk && (isAdfs(disk) || masterNamed(game->path));
	if (bbc.isMaster) {
		masterClock();
	}
	return start();
}

// The Master's cartridges with a button, RAM in pages or a card's reader
static bool romHasMore(const uint8_t* data, size_t size) {
	static const uint32_t those[] = { 0x8c633300, 0xbab5539c, 0xa2891718, 0x36bc3af1, 0x4b8a1a44, 0xe9a8139e, 0xf9cc2e5e };
	uint32_t const crc = (uint32_t) crc32(0, data, (uInt) size);
	for (unsigned i = 0; i < sizeof(those) / sizeof(*those); i++) {
		if (crc == those[i]) {
			return true;
		}
	}
	return false;
}

bool bbccIsRom(const uint8_t* data, size_t size) {
	// The seventh byte is where the copyright message is. (One with a button has its data's lines crossed)
	return size >= 0x1000 && (!memcmp(data + data[7], "\0(C)", 4) || romHasMore(data, size));
}

bool bbccLoadRoms(retro_environment_t environment, const char* path, const uint8_t* const* roms, const size_t* sizes, unsigned count) {
	environ_cb = environment;
	bbccUnload();
	memset(cartridge, 0xFF, sizeof(cartridge));
	for (unsigned i = 0; i < count && i < BBCC_ROMS_MOST; i++) {
		if (sizes[i] > BBC_BANK || romHasMore(roms[i], sizes[i])) {
			struct retro_message message = { "arqMOS: this Acorn cartridge has more in it than ROMs, which it doesn't have yet", 480 };
			environ_cb(RETRO_ENVIRONMENT_SET_MESSAGE, &message);
			return false;
		}
		memcpy(cartridge[i], roms[i], sizes[i]);
		// A smaller ROM is there more than once
		for (size_t n = sizes[i]; n < BBC_BANK && !(sizes[i] & (sizes[i] - 1)); n += sizes[i]) {
			memcpy(cartridge[i] + n, roms[i], sizes[i]);
		}
	}
	cartridgeRoms = count < BBCC_ROMS_MOST ? count : BBCC_ROMS_MOST;
	isElectron = electronNamed(path);
	bbc.isMaster = !isElectron && masterNamed(path);
	if (bbc.isMaster) {
		masterClock();
	}
	onTape = true;
	return start();
}

void bbccUnload(void) {
	if (loaded) {
		closeMedia();
		oskUse(NULL, 0);
	}
	loaded = false;
}

bool bbccLoaded(void) {
	return loaded;
}

void bbccReset(void) {
	powerOn();
}

void bbccAvInfo(struct retro_system_av_info* info) {
	// A television shows 52 microseconds of a line and 576 lines, 4 by 3, and this is 44 and 544 of them
	info->geometry = (struct retro_game_geometry) { BBC_WIDTH, BBC_HEIGHT, BBC_WIDTH, BBC_HEIGHT, (44.0f / 52) * (4.0f / 3) * (576.0f / 544) };
	info->timing.fps = 50;
	info->timing.sample_rate = BBC_SAMPLE_RATE;
}

// --- A frame

// A joystick's axis, high to the left and up: the stick's corners reach its ends
static uint16_t axis(int stick) {
	int const past = stick > 3000 ? stick - 3000 : stick < -3000 ? stick + 3000 : 0;
	int const value = 0x8000 - past * 0x8000 / 22000;
	return (uint16_t) (value < 0 ? 0 : value > 0xFFFF ? 0xFFFF : value);
}

static void typeCommand(void) {
	char command[ACORN_TAPE_COMMAND];
	acornTapeCommand(isElectron ? electron.tape : bbc.tape, command);
	unsigned const at = typed < TYPE_FROM ? 0 : (typed - TYPE_FROM) / TYPE_EACH;
	if (at >= strlen(command)) {
		typed = TYPED_MOST;
		return;
	}
	if (typed >= TYPE_FROM && (typed - TYPE_FROM) % TYPE_EACH < TYPE_EACH / 2) {
		static const struct { char what; uint8_t key, shift; } typing[] = {
			{ '.', 0x67, 0 }, { '"', 0x31, 1 }, { '\r', BK_RETURN, 0 }, { '*', 0x48, 1 }, { 'A', 0x41, 0 }, { 'B', 0x64, 0 }, { 'C', 0x52, 0 },
			{ 'D', 0x32, 0 }, { 'E', 0x22, 0 }, { 'F', 0x43, 0 }, { 'G', 0x53, 0 }, { 'H', 0x54, 0 }, { 'I', 0x25, 0 }, { 'J', 0x45, 0 },
			{ 'K', 0x46, 0 }, { 'L', 0x56, 0 }, { 'M', 0x65, 0 }, { 'N', 0x55, 0 }, { 'O', 0x36, 0 }, { 'P', 0x37, 0 }, { 'Q', 0x10, 0 },
			{ 'R', 0x33, 0 }, { 'S', 0x51, 0 }, { 'T', 0x23, 0 }, { 'U', 0x35, 0 }, { 'V', 0x63, 0 }, { 'W', 0x21, 0 }, { 'X', 0x42, 0 },
			{ 'Y', 0x44, 0 }, { 'Z', 0x61, 0 }, { '0', 0x27, 0 }, { '1', 0x30, 0 }, { '2', 0x31, 0 }, { '3', 0x11, 0 }, { '4', 0x12, 0 },
			{ '5', 0x13, 0 }, { '6', 0x34, 0 }, { '7', 0x24, 0 }, { '8', 0x15, 0 }, { '9', 0x26, 0 },
		};
		for (size_t i = 0; i < sizeof(typing) / sizeof(*typing); i++) {
			if (typing[i].what == command[at]) {
				pressed[typing[i].key] = true;
				pressed[BK_SHIFT] |= typing[i].shift;
			}
		}
	}
	typed++;
}

static void readInput(retro_input_state_t state, retro_input_state_t keyboard) {
	memset(pressed, 0, sizeof(pressed));
	keysRead(keyboard, heldKeys, press);
	bool pad[16];
	for (unsigned id = 0; id < 16; id++) {
		pad[id] = state(0, RETRO_DEVICE_JOYPAD, 0, id) != 0;
	}
	if (oskHas()) {
		oskUpdate(oskButtons(state, 0, pad[RETRO_DEVICE_ID_JOYPAD_SELECT]));
		oskForEachDown(pressOsk);
	}
	bool const taken = oskTakesPad();
	if (taken) {
		memset(pad, 0, sizeof(pad));
	}
	for (int i = 0; i < BUTTONS; i++) {
		if (pad[buttons[i].id]) {
			press(buttonKeys[i]);
		}
	}
	for (unsigned port = 0; port < 2; port++) {
		bool const away = !port && taken;
		bbc.sticks[2 * port] = axis(away ? 0 : state(port, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_LEFT, RETRO_DEVICE_ID_ANALOG_X));
		bbc.sticks[2 * port + 1] = axis(away ? 0 : state(port, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_LEFT, RETRO_DEVICE_ID_ANALOG_Y));
	}
	bbc.fire = (pad[RETRO_DEVICE_ID_JOYPAD_A] || pad[RETRO_DEVICE_ID_JOYPAD_B] ? 1 : 0) |
		(state(1, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_B) ? 2 : 0);
	if (bootFrames) {
		bootFrames--;
		pressed[BK_SHIFT] |= bootFrames < SHIFT_FRAMES;
		pressed[BK_BREAK] |= isElectron && bootFrames == BOOT_FRAMES;
		if (bbc.isMaster) {
			// Which of its filing systems the disk is for
			struct ArqDisk* const disk = bbc.masterDrives.disk[0];
			pressed[disk && isAdfs(disk) ? 0x41 : 0x32] = true;  // A or D
		}
	}
	if (typed < TYPED_MOST) {
		typeCommand();
	}
	if (isElectron) {
		memset(electron.keys, 0, sizeof(electron.keys));
		for (size_t i = 0; i < sizeof(electronKeys) / sizeof(*electronKeys); i++) {
			if (pressed[electronKeys[i].bbc]) {
				electron.keys[electronKeys[i].key >> 4] |= (uint8_t) (1 << (electronKeys[i].key & 15));
				if (electronKeys[i].with) {
					electron.keys[electronKeys[i].with >> 4] |= (uint8_t) (1 << (electronKeys[i].with & 15));
				}
			}
		}
		for (unsigned i = 0; i < 4; i++) {
			electron.sticks[i] = (uint8_t) (bbc.sticks[i] >> 8);
		}
		electron.fire = bbc.fire;
		return;
	}
	memset(bbc.keys, 0, sizeof(bbc.keys));
	for (int key = 0; key < BK_BREAK; key++) {
		bbc.keys[key & 15] |= (uint8_t) (pressed[key] << (key >> 4));
	}
}

static void draw(unsigned width, unsigned height) {
	colorsPut(video, isElectron ? electron.picture[0] : bbc.picture[0], width * height, colors);
}

// Where the line being typed ends in the picture: the row the OS's text cursor is on (&319) in its mode (&355). A game
// with a screen of its own has the 6845's cursor off, or on the Electron another mode than the OS thinks
static unsigned typedLine(void) {
	const uint8_t* const ram = isElectron ? electron.ram : bbc.ram;
	uint8_t const row = ram[0x319], mode = ram[0x355] & 7;
	if (isElectron ? (electron.control >> 3 & 7) != mode : (bbc.crtc.regs[10] & 0x60) == 0x20) {
		return 0;
	}
	bool const tall = mode == 3 || mode >= 6;
	enum { MARGIN = 16 };
	return row < (tall ? 25 : 32) ? MARGIN + (row + 1u) * (tall ? 20 : 16) : 0;
}

void bbccRun(retro_video_refresh_t show, retro_audio_sample_batch_t audio, retro_input_state_t state, retro_input_state_t keyboard) {
	readInput(state, keyboard);
	// Break works as the key is let go
	if (breakHeld && !pressed[BK_BREAK]) {
		if (isElectron) {
			electronBreak(&electron);
		} else {
			bbcBreak(&bbc);
		}
	}
	breakHeld = pressed[BK_BREAK];
	if (isElectron) {
		electronRunFrame(&electron);
	} else {
		bbcRunFrame(&bbc);
	}
	unsigned const samples = isElectron ? electron.samples : bbc.samples;
	const int16_t* const made = isElectron ? electron.sound : bbc.sound;
	driveIdle = (isElectron ? electron.fdc.busy : bbc.isMaster ? bbc.master.fdc.busy : bbc.fdc.busy) ? 0 : driveIdle < DRIVE_STOPS ? driveIdle + 1 : DRIVE_STOPS;
	if (!onTape) {
		disksFrame(driveIdle < DRIVE_STOPS);
	}
	static int16_t sound[BBC_MAX_SAMPLES * 2];
	for (unsigned i = 0; i < samples; i++) {
		sound[2 * i] = sound[2 * i + 1] = made[i];
	}
	if (samples) {
		audio(sound, samples);
	}
	int av = RETRO_AV_ENABLE_VIDEO;
	bool dupe = false;
	if (environ_cb(RETRO_ENVIRONMENT_GET_AUDIO_VIDEO_ENABLE, &av) && !(av & RETRO_AV_ENABLE_VIDEO) &&
		environ_cb(RETRO_ENVIRONMENT_GET_CAN_DUPE, &dupe) && dupe) {
		show(NULL, BBC_WIDTH, BBC_HEIGHT, BBC_WIDTH * sizeof(uint16_t));
		return;
	}
	draw(BBC_WIDTH, BBC_HEIGHT);
	oskDrawBelow(video, BBC_WIDTH, BBC_HEIGHT, typedLine(), draw);
	show(video, BBC_WIDTH, BBC_HEIGHT, BBC_WIDTH * sizeof(uint16_t));
}

// --- States: the machine, the on-screen keyboard, Break, what starts a disk or a tape, and the disks or the tape that's in

enum { EXTRA = OSK_STATE_SIZE + 3 };

static size_t machineSize(void) {
	return isElectron ? electronStateSize() : bbcStateSize(&bbc);
}

size_t bbccStateSize(void) {
	return machineSize() + EXTRA + (onTape ? 1 : disksStateSize());
}

bool bbccSave(void* out) {
	uint8_t* const p = (uint8_t*) out + machineSize();
	if (isElectron) {
		electronSave(&electron, out);
	} else {
		bbcSave(&bbc, out);
	}
	oskSave(p);
	p[OSK_STATE_SIZE] = breakHeld;
	p[OSK_STATE_SIZE + 1] = bootFrames;
	p[OSK_STATE_SIZE + 2] = typed;
	if (onTape) {
		p[EXTRA] = tapesSave();
		return true;
	}
	return disksSave(p + EXTRA);
}

bool bbccLoadState(const void* in, size_t size) {
	const uint8_t* const p = (const uint8_t*) in + machineSize();
	if (size < bbccStateSize() || !(onTape ? tapesLoad(p[EXTRA]) : disksLoad(p + EXTRA, disksStateSize())) ||
		!(isElectron ? electronLoadState(&electron, in, machineSize()) : bbcLoadState(&bbc, in, machineSize()))) {
		return false;
	}
	oskLoad(p, OSK_STATE_SIZE);
	breakHeld = p[OSK_STATE_SIZE] != 0;
	bootFrames = p[OSK_STATE_SIZE + 1] < ELECTRON_BOOT_FRAMES ? p[OSK_STATE_SIZE + 1] : ELECTRON_BOOT_FRAMES;
	typed = p[OSK_STATE_SIZE + 2] < TYPED_MOST ? p[OSK_STATE_SIZE + 2] : TYPED_MOST;
	return true;
}

uint8_t* bbccRam(void) {
	return isElectron ? electron.ram : bbc.ram;
}

uint8_t* bbccBattery(void) {
	return bbc.isMaster ? bbc.master.clock + 14 : NULL;
}
