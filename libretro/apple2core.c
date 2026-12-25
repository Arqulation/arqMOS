/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "apple2core.h"

#include "apple2/apple2.h"
#include "apple2/apple2gs.h"
#include "disks.h"
#include "files.h"
#include "keys.h"
#include "options.h"
#include "osk.h"

#include <file/archive_file.h>
#include <file/file_path.h>
#include <lists/string_list.h>

#include <zlib.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

static retro_environment_t environ_cb;
static struct Apple2 a2;
static struct Apple2Gs gs;
static bool isGs;
static bool loaded;
static uint16_t colors[16];
static uint16_t video[A2C_MOST_WIDTH * A2C_MOST_HEIGHT];
static unsigned shownWidth, shownHeight;

// --- Keys: those of A2Input by their codes, and the rest past them
enum { KEY_SHIFT = 128, KEY_CONTROL, KEY_CAPS, KEY_RESET, KEY_BUTTON0, KEY_BUTTON1, KEY_MOUSE, KEYS };

static const struct KeysName keyNames[] = {
	{ "Return", A2_KEY_RETURN }, { "Space", ' ' }, { "Esc", A2_KEY_ESC }, { "Tab", A2_KEY_TAB }, { "Delete", A2_KEY_DELETE },
	{ "Up", A2_KEY_UP }, { "Down", A2_KEY_DOWN }, { "Left", A2_KEY_LEFT }, { "Right", A2_KEY_RIGHT },
	{ "Shift", KEY_SHIFT }, { "Control", KEY_CONTROL }, { "Caps Lock", KEY_CAPS }, { "Reset", KEY_RESET },
	{ "Mouse Button", KEY_MOUSE }, { "A", 'a' }, { "B", 'b' }, { "C", 'c' }, { "D", 'd' }, { "E", 'e' }, { "F", 'f' }, { "G", 'g' }, { "H", 'h' }, { "I", 'i' },
	{ "J", 'j' }, { "K", 'k' }, { "L", 'l' }, { "M", 'm' }, { "N", 'n' }, { "O", 'o' }, { "P", 'p' }, { "Q", 'q' }, { "R", 'r' },
	{ "S", 's' }, { "T", 't' }, { "U", 'u' }, { "V", 'v' }, { "W", 'w' }, { "X", 'x' }, { "Y", 'y' }, { "Z", 'z' },
	{ "0", '0' }, { "1", '1' }, { "2", '2' }, { "3", '3' }, { "4", '4' }, { "5", '5' }, { "6", '6' }, { "7", '7' }, { "8", '8' }, { "9", '9' },
	{ "-", '-' }, { "=", '=' }, { "[", '[' }, { "]", ']' }, { "\\", '\\' }, { ";", ';' }, { "'", '\'' }, { "`", '`' },
	{ ",", ',' }, { ".", '.' }, { "/", '/' }, { NULL, 0 },
};

static const struct KeysHeld heldKeys[] = {
	{ RETROK_a, 'a', -1 }, { RETROK_b, 'b', -1 }, { RETROK_c, 'c', -1 }, { RETROK_d, 'd', -1 }, { RETROK_e, 'e', -1 },
	{ RETROK_f, 'f', -1 }, { RETROK_g, 'g', -1 }, { RETROK_h, 'h', -1 }, { RETROK_i, 'i', -1 }, { RETROK_j, 'j', -1 },
	{ RETROK_k, 'k', -1 }, { RETROK_l, 'l', -1 }, { RETROK_m, 'm', -1 }, { RETROK_n, 'n', -1 }, { RETROK_o, 'o', -1 },
	{ RETROK_p, 'p', -1 }, { RETROK_q, 'q', -1 }, { RETROK_r, 'r', -1 }, { RETROK_s, 's', -1 }, { RETROK_t, 't', -1 },
	{ RETROK_u, 'u', -1 }, { RETROK_v, 'v', -1 }, { RETROK_w, 'w', -1 }, { RETROK_x, 'x', -1 }, { RETROK_y, 'y', -1 },
	{ RETROK_z, 'z', -1 },
	{ RETROK_0, '0', -1 }, { RETROK_1, '1', -1 }, { RETROK_2, '2', -1 }, { RETROK_3, '3', -1 }, { RETROK_4, '4', -1 },
	{ RETROK_5, '5', -1 }, { RETROK_6, '6', -1 }, { RETROK_7, '7', -1 }, { RETROK_8, '8', -1 }, { RETROK_9, '9', -1 },
	{ RETROK_KP0, '0', -1 }, { RETROK_KP1, '1', -1 }, { RETROK_KP2, '2', -1 }, { RETROK_KP3, '3', -1 }, { RETROK_KP4, '4', -1 },
	{ RETROK_KP5, '5', -1 }, { RETROK_KP6, '6', -1 }, { RETROK_KP7, '7', -1 }, { RETROK_KP8, '8', -1 }, { RETROK_KP9, '9', -1 },
	{ RETROK_KP_PERIOD, '.', -1 }, { RETROK_KP_MINUS, '-', -1 }, { RETROK_KP_DIVIDE, '/', -1 },
	{ RETROK_KP_PLUS, '=', KEY_SHIFT }, { RETROK_KP_MULTIPLY, '8', KEY_SHIFT }, { RETROK_KP_ENTER, A2_KEY_RETURN, -1 },
	{ RETROK_MINUS, '-', -1 }, { RETROK_EQUALS, '=', -1 }, { RETROK_LEFTBRACKET, '[', -1 }, { RETROK_RIGHTBRACKET, ']', -1 },
	{ RETROK_BACKSLASH, '\\', -1 }, { RETROK_SEMICOLON, ';', -1 }, { RETROK_QUOTE, '\'', -1 }, { RETROK_BACKQUOTE, '`', -1 },
	{ RETROK_COMMA, ',', -1 }, { RETROK_PERIOD, '.', -1 }, { RETROK_SLASH, '/', -1 }, { RETROK_SPACE, ' ', -1 },
	{ RETROK_RETURN, A2_KEY_RETURN, -1 }, { RETROK_ESCAPE, A2_KEY_ESC, -1 }, { RETROK_TAB, A2_KEY_TAB, -1 },
	// (Backspace is the left arrow, which every Apple II rubs out with)
	{ RETROK_BACKSPACE, A2_KEY_LEFT, -1 }, { RETROK_DELETE, A2_KEY_DELETE, -1 }, { RETROK_LEFT, A2_KEY_LEFT, -1 },
	{ RETROK_RIGHT, A2_KEY_RIGHT, -1 }, { RETROK_UP, A2_KEY_UP, -1 }, { RETROK_DOWN, A2_KEY_DOWN, -1 },
	{ RETROK_LSHIFT, KEY_SHIFT, -1 }, { RETROK_RSHIFT, KEY_SHIFT, -1 }, { RETROK_LCTRL, KEY_CONTROL, -1 },
	{ RETROK_RCTRL, KEY_CONTROL, -1 }, { RETROK_CAPSLOCK, KEY_CAPS, -1 }, { RETROK_F10, KEY_RESET, -1 },
	{ RETROK_LALT, KEY_BUTTON0, -1 }, { RETROK_RALT, KEY_BUTTON1, -1 }, { RETROK_UNKNOWN, -1, -1 },
};

// The keyboard on the screen, laid out as the IIe's
#define K(label, row, x, width, key) { label, row, x, width, 0, key }
static const struct OskKey keyboardKeys[] = {
	K("ESC", 0, 0, 3, A2_KEY_ESC), K("1", 0, 3, 2, '1'), K("2", 0, 5, 2, '2'), K("3", 0, 7, 2, '3'), K("4", 0, 9, 2, '4'),
	K("5", 0, 11, 2, '5'), K("6", 0, 13, 2, '6'), K("7", 0, 15, 2, '7'), K("8", 0, 17, 2, '8'), K("9", 0, 19, 2, '9'),
	K("0", 0, 21, 2, '0'), K("-", 0, 23, 2, '-'), K("=", 0, 25, 2, '='), K("DEL", 0, 27, 4, A2_KEY_DELETE),
	K("TAB", 1, 0, 4, A2_KEY_TAB), K("Q", 1, 4, 2, 'q'), K("W", 1, 6, 2, 'w'), K("E", 1, 8, 2, 'e'), K("R", 1, 10, 2, 'r'),
	K("T", 1, 12, 2, 't'), K("Y", 1, 14, 2, 'y'), K("U", 1, 16, 2, 'u'), K("I", 1, 18, 2, 'i'), K("O", 1, 20, 2, 'o'),
	K("P", 1, 22, 2, 'p'), K("[", 1, 24, 2, '['), K("]", 1, 26, 2, ']'), K("\\", 1, 28, 3, '\\'),
	K("CTRL", 2, 0, 5, KEY_CONTROL), K("A", 2, 5, 2, 'a'), K("S", 2, 7, 2, 's'), K("D", 2, 9, 2, 'd'), K("F", 2, 11, 2, 'f'),
	K("G", 2, 13, 2, 'g'), K("H", 2, 15, 2, 'h'), K("J", 2, 17, 2, 'j'), K("K", 2, 19, 2, 'k'), K("L", 2, 21, 2, 'l'),
	K(";", 2, 23, 2, ';'), K("'", 2, 25, 2, '\''), K("RET", 2, 27, 4, A2_KEY_RETURN),
	K("SHIFT", 3, 0, 6, KEY_SHIFT), K("Z", 3, 6, 2, 'z'), K("X", 3, 8, 2, 'x'), K("C", 3, 10, 2, 'c'), K("V", 3, 12, 2, 'v'),
	K("B", 3, 14, 2, 'b'), K("N", 3, 16, 2, 'n'), K("M", 3, 18, 2, 'm'), K(",", 3, 20, 2, ','), K(".", 3, 22, 2, '.'),
	K("/", 3, 24, 2, '/'), K("RESET", 3, 26, 5, KEY_RESET),
	K("CAPS", 4, 0, 4, KEY_CAPS), K("GRV", 4, 4, 3, '`'), K("OPEN", 4, 7, 4, KEY_BUTTON0), K("SPACE", 4, 11, 7, ' '),
	K("SOLID", 4, 18, 5, KEY_BUTTON1), K("{", 4, 23, 2, A2_KEY_LEFT), K("}", 4, 25, 2, A2_KEY_RIGHT),
	K("~", 4, 27, 2, A2_KEY_DOWN), K("^", 4, 29, 2, A2_KEY_UP),
};
#undef K
static const struct OskPage keyboardPage = { "KEYBOARD", keyboardKeys, sizeof(keyboardKeys) / sizeof(*keyboardKeys) };

// The pad's buttons with a key of their own
static const struct {
	unsigned id;
	const char* option;
	int key;  // until the player picks another
} buttons[] = {
	{ RETRO_DEVICE_ID_JOYPAD_UP, "arq_mos_a2_key_up", -1 },
	{ RETRO_DEVICE_ID_JOYPAD_DOWN, "arq_mos_a2_key_down", -1 },
	{ RETRO_DEVICE_ID_JOYPAD_LEFT, "arq_mos_a2_key_left", -1 },
	{ RETRO_DEVICE_ID_JOYPAD_RIGHT, "arq_mos_a2_key_right", -1 },
	{ RETRO_DEVICE_ID_JOYPAD_START, "arq_mos_a2_key_start", A2_KEY_RETURN },
	{ RETRO_DEVICE_ID_JOYPAD_X, "arq_mos_a2_key_x", ' ' },
	{ RETRO_DEVICE_ID_JOYPAD_Y, "arq_mos_a2_key_y", A2_KEY_ESC },
	{ RETRO_DEVICE_ID_JOYPAD_L, "arq_mos_a2_key_l", '1' },
	{ RETRO_DEVICE_ID_JOYPAD_R, "arq_mos_a2_key_r", '2' },
	{ RETRO_DEVICE_ID_JOYPAD_L2, "arq_mos_a2_key_l2", -1 },
	{ RETRO_DEVICE_ID_JOYPAD_L3, "arq_mos_a2_key_l3", -1 },
	{ RETRO_DEVICE_ID_JOYPAD_R3, "arq_mos_a2_key_r3", KEY_MOUSE },
};
enum { BUTTONS = sizeof(buttons) / sizeof(*buttons) };
static int buttonKeys[BUTTONS];
static bool oskWanted;
static bool resetHeld;
// Since power on controller 1's two buttons haven't been let go: held then they'd start the IIe's self-test, and
// they may still be down from choosing the game
static bool buttonsWait;
// What the right stick has moved the mouse by, short of a whole step
static int stickMoves[2];

static bool pressed[KEYS];

static void press(int key) {
	if (key >= 0 && key < KEYS) {
		pressed[key] = true;
	}
}

static void pressOsk(const struct OskKey* key) {
	press((int) key->code);
}

void a2cPrepareOptions(struct retro_core_option_v2_definition* definitions) {
	keysOptions(definitions, "arq_mos_a2_key_", keyNames);
}

void a2cDescriptors(void) {
	static struct retro_input_descriptor d[2 * 6 + 4 + BUTTONS + 5];
	static char names[BUTTONS][40];
	static const struct { unsigned id; const char* name; } stick[6] = {
		{ RETRO_DEVICE_ID_JOYPAD_UP, "Joystick Up" }, { RETRO_DEVICE_ID_JOYPAD_DOWN, "Joystick Down" },
		{ RETRO_DEVICE_ID_JOYPAD_LEFT, "Joystick Left" }, { RETRO_DEVICE_ID_JOYPAD_RIGHT, "Joystick Right" },
		{ RETRO_DEVICE_ID_JOYPAD_B, "Button 0 / Open Apple" }, { RETRO_DEVICE_ID_JOYPAD_A, "Button 1 / Solid Apple" },
	};
	unsigned n = 0;
	for (int i = 0; i < BUTTONS; i++) {
		names[i][0] = 0;
		for (const struct KeysName* k = keyNames; k->name; k++) {
			if (k->key == buttonKeys[i]) {
				snprintf(names[i], sizeof(names[i]), i < 4 ? "%s / Key: %s" : "%.0sKey: %s", i < 4 ? stick[i].name : "", k->name);
			}
		}
		if (i >= 4 && names[i][0]) {
			d[n++] = (struct retro_input_descriptor) { 0, RETRO_DEVICE_JOYPAD, 0, buttons[i].id, names[i] };
		}
	}
	for (unsigned port = 0; port < 2; port++) {
		for (unsigned i = 0; i < (port ? 5u : 6u); i++) {
			const char* const name = port && i == 4 ? "Button 2" : !port && i < 4 && names[i][0] ? names[i] : stick[i].name;
			d[n++] = (struct retro_input_descriptor) { port, RETRO_DEVICE_JOYPAD, 0, stick[i].id, name };
		}
		d[n++] = (struct retro_input_descriptor) { port, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_LEFT, RETRO_DEVICE_ID_ANALOG_X,
			port ? "Joystick Left / Right (Paddle 2)" : "Joystick Left / Right (Paddle 0)" };
		d[n++] = (struct retro_input_descriptor) { port, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_LEFT, RETRO_DEVICE_ID_ANALOG_Y,
			port ? "Joystick Up / Down (Paddle 3)" : "Joystick Up / Down (Paddle 1)" };
	}
	d[n++] = (struct retro_input_descriptor) { 0, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_RIGHT, RETRO_DEVICE_ID_ANALOG_X, "Mouse Left / Right" };
	d[n++] = (struct retro_input_descriptor) { 0, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_RIGHT, RETRO_DEVICE_ID_ANALOG_Y, "Mouse Up / Down" };
	if (oskHas()) {
		d[n++] = (struct retro_input_descriptor) { 0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_SELECT, "On-Screen Keyboard" };
	}
	d[n++] = (struct retro_input_descriptor) { 0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_R2, "Fast-Forward" };
	d[n] = (struct retro_input_descriptor) { 0 };
	environ_cb(RETRO_ENVIRONMENT_SET_INPUT_DESCRIPTORS, d);
}

void a2cReadOptions(void) {
	const char* const picture = optionValue(environ_cb, "arq_mos_a2_picture");
	uint32_t const light = !picture ? 0 : !strcmp(picture, "white") ? 0xFFFFFF : !strcmp(picture, "green") ? 0x40FF60 :
		!strcmp(picture, "amber") ? 0xFFB000 : 0;
	a2.monochrome = light != 0;
	a2.mono = optionIs(environ_cb, "arq_mos_a2_mockingboard", "mono");
	for (unsigned i = 0; i < 16; i++) {
		uint32_t const c = !light ? a2Color(i) : i ? light : 0;
		colors[i] = (uint16_t) ((c >> 8 & 0xF800) | (c >> 5 & 0x07E0) | (c >> 3 & 0x001F));
	}
	oskWanted = !optionIs(environ_cb, "arq_mos_a2_osk", "disabled");
	static const struct OskPage* const pages[] = { &keyboardPage };
	oskUse(pages, oskWanted ? 1 : 0);
	for (int i = 0; i < BUTTONS; i++) {
		buttonKeys[i] = keysOption(environ_cb, buttons[i].option, keyNames, buttons[i].key);
	}
	a2cDescriptors();
}

// --- ROMs: MAME's files, known by their contents, loose in the system folder or in MAME's sets there
static const char* const romSets[] = { "apple2ee.zip", "apple2e.zip", "apple2p.zip", "apple2.zip", "a2diskiing.zip", "diskii13.zip",
	"apple2gs.zip", "apple2gsr1.zip" };

static bool romIs(const uint8_t* data, size_t size, size_t wanted, uint32_t crc) {
	return data && size == wanted && (uint32_t) crc32(0, data, (uInt) size) == crc;
}

static bool readRom(const char* name, uint32_t crc, uint8_t* out, size_t size) {
	size_t length = 0;
	uint8_t* loose = arqSystemFile(environ_cb, name, &length);
	bool good = romIs(loose, length, size, crc);
	if (good) {
		memcpy(out, loose, size);
	}
	free(loose);
	const char* system = NULL;
	if (good || !environ_cb(RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY, &system) || !system) {
		return good;
	}
	for (size_t i = 0; i < sizeof(romSets) / sizeof(*romSets) && !good; i++) {
		char archive[4096], inner[4096 + 512];
		int const n = snprintf(archive, sizeof(archive), "%s/%s", system, romSets[i]);
		if (n <= 0 || (size_t) n >= sizeof(archive) || !path_is_valid(archive)) {
			continue;
		}
		struct string_list* const list = file_archive_get_file_list(archive, NULL);
		for (size_t f = 0; list && f < list->size && !good; f++) {
			if (strcasecmp(path_basename(list->elems[f].data), name)) {
				continue;
			}
			snprintf(inner, sizeof(inner), "%s#%s", archive, list->elems[f].data);
			void* data = NULL;
			int64_t got = 0;
			if (file_archive_compressed_read(inner, &data, NULL, &got) && got > 0 && romIs(data, (size_t) got, size, crc)) {
				memcpy(out, data, size);
				good = true;
			}
			free(data);
		}
		string_list_free(list);
	}
	return good;
}

static bool readModelRoms(enum A2Model model) {
	static const struct { const char* name; uint32_t crc; } plus[] = {
		{ "341-0011.d0", 0x6f05f949 }, { "341-0012.d8", 0x1f08087c }, { "341-0013.e0", 0x2b8d9a89 },
		{ "341-0014.e8", 0x5719871a }, { "341-0015.f0", 0x9a04eecf }, { "341-0020-00.f8", 0x079589c4 },
	};
	static const struct { const char* name; uint32_t crc; } first[] = {
		{ "341-0001-00.e0", 0xc0a4ad3b }, { "341-0002-00.e8", 0xa99c2cf6 }, { "341-0003-00.f0", 0x62230d38 }, { "341-0020-00.f8", 0x079589c4 },
	};
	memset(&a2.roms, 0, sizeof(a2.roms));
	memset(a2.roms.system, 0xFF, sizeof(a2.roms.system));
	bool good = true;
	if (model == A2_IIE) {
		good = readRom("342-0304-a.e10", 0x443aa7c4, a2.roms.system, 0x2000) &&
			readRom("342-0303-a.e8", 0x95e10034, a2.roms.system + 0x2000, 0x2000) &&
			readRom("342-0265-a.chr", 0x2651014d, a2.roms.chars, 0x1000);
	} else if (model == A2_II) {
		for (int i = 0; i < 4 && good; i++) {
			good = readRom(first[i].name, first[i].crc, a2.roms.system + 0x2000 + i * 0x800, 0x800);
		}
	} else {
		for (int i = 0; i < 6 && good; i++) {
			good = readRom(plus[i].name, plus[i].crc, a2.roms.system + 0x1000 + i * 0x800, 0x800);
		}
	}
	if (model != A2_IIE) {
		good = good && (readRom("341-0036.chr", 0x64f415c6, a2.roms.chars, 0x800) || readRom("a2.chr", 0x64f415c6, a2.roms.chars, 0x800));
	}
	good = good && readRom("341-0027-a.p5", 0xce7144f6, a2.roms.boot, A2_PROM_SIZE) &&
		readRom("341-0028-a.rom", 0xb72a2c70, a2.roms.logic, A2_PROM_SIZE);
	if (good && !readRom("341-0009.bin", 0xd34eb2ff, a2.roms.boot13, A2_PROM_SIZE) && a2.disks[0] && a2.disks[0]->sectors13) {
		struct retro_message message = { "arqMOS: this is a 13-sector disk, which needs diskii13.zip in the system folder", 480 };
		environ_cb(RETRO_ENVIRONMENT_SET_MESSAGE, &message);
	}
	a2.model = model;
	return good;
}

// Powers on the model the option says: Auto is a IIe, but for a disk that says it's only for those before it: a II
// for one that needs its Integer BASIC, else a II Plus.
// Without that one's ROMs, the other. A 3.5-inch disk always has a IIe.
static bool gsPowerOn(void) {
	bool const old = optionIs(environ_cb, "arq_mos_a2_model", "iigs1");
	static uint8_t last[0x20000];
	bool good;
	if (old) {
		memset(gs.rom, 0xFF, 0x20000);
		good = readRom("342-0077-b", 0x42f124b0, gs.rom + 0x20000, 0x20000);
	} else {
		good = readRom("341-0728", 0x8d410067, gs.rom, 0x20000) && readRom("341-0748", 0x18190283, last, 0x20000);
		// This one's halves are the other way round
		memcpy(gs.rom + 0x30000, last, 0x10000);
		memcpy(gs.rom + 0x20000, last + 0x10000, 0x10000);
	}
	good = good && (readRom("342-0265-a.chr", 0x2651014d, gs.chars, GS_CHARS_SIZE) || readRom("apple2gs.chr", 0x91e53cd8, gs.chars, GS_CHARS_SIZE));
	if (!good) {
		struct retro_message message = { old ? "arqMOS: the Apple IIGS (ROM 01) needs apple2gsr1.zip and apple2ee.zip in the system folder" :
			"arqMOS: the Apple IIGS needs apple2gs.zip and apple2ee.zip in the system folder", 600 };
		environ_cb(RETRO_ENVIRONMENT_SET_MESSAGE, &message);
		return false;
	}
	gs.rom01 = old;
	gsPower(&gs);
	stickMoves[0] = stickMoves[1] = 0;
	buttonsWait = true;
	return true;
}

static bool powerOn(void) {
	if (isGs) {
		return gsPowerOn();
	}
	const char* const wanted = optionValue(environ_cb, "arq_mos_a2_model");
	uint16_t const machines = a2.disks[0] ? a2.disks[0]->machines : 0;
	bool const older = (machines & (A2_FOR_II | A2_FOR_II_PLUS)) && !(machines & (A2_FOR_IIE | A2_FOR_IIE_ENHANCED));
	bool const blocks = a2.disks[0] && a2.disks[0]->blocks;
	enum A2Model const model = blocks ? A2_IIE : wanted && !strcmp(wanted, "iiplus") ? A2_II_PLUS : wanted && !strcmp(wanted, "iie") ? A2_IIE :
		wanted && !strcmp(wanted, "ii") ? A2_II : !older ? A2_IIE : machines & A2_FOR_II_PLUS ? A2_II_PLUS : A2_II;
	if (!readModelRoms(model) && (blocks || !readModelRoms(model == A2_IIE ? A2_II_PLUS : A2_IIE))) {
		struct retro_message message = { "arqMOS: the Apple II needs its ROMs in the system folder: apple2ee.zip for the IIe, "
			"or apple2p.zip, apple2.zip and a2diskiing.zip for the II Plus and II", 600 };
		environ_cb(RETRO_ENVIRONMENT_SET_MESSAGE, &message);
		return false;
	}
	a2.voicesCard = !optionIs(environ_cb, "arq_mos_a2_mockingboard", "disabled");
	a2.mouseCard = !optionIs(environ_cb, "arq_mos_a2_mouse", "disabled");
	a2Power(&a2);
	stickMoves[0] = stickMoves[1] = 0;
	buttonsWait = true;
	return true;
}

// --- Disks

static struct ArqDisk* openDisk(const uint8_t* data, size_t size, const char* name) {
	struct A2Disk* const disk = calloc(1, sizeof(*disk));
	if (disk && !a2DiskOpen(disk, data, size, name)) {
		free(disk);
		return NULL;
	}
	return (struct ArqDisk*) disk;
}

static void closeDisk(struct ArqDisk* disk) {
	if (disk) {
		a2DiskClose((struct A2Disk*) disk);
		free(disk);
	}
}

static bool diskChanged(const struct ArqDisk* disk) {
	return a2DiskChanged((const struct A2Disk*) disk);
}

static size_t changesSize(const struct ArqDisk* disk) {
	return a2DiskChangesSize((const struct A2Disk*) disk);
}

static size_t changesMost(const struct ArqDisk* disk, unsigned cylinders, unsigned heads) {
	(void) cylinders, (void) heads;
	return a2DiskChangesMost((const struct A2Disk*) disk);
}

static bool changesSave(const struct ArqDisk* disk, uint8_t* out, size_t size) {
	return a2DiskChangesSave((const struct A2Disk*) disk, out, size);
}

static bool changesLoad(struct ArqDisk* disk, const uint8_t* in, size_t size) {
	return a2DiskChangesLoad((struct A2Disk*) disk, in, size);
}

static struct ArqDisk* openGs(const uint8_t* data, size_t size, const char* name) {
	struct GsDisk* const disk = calloc(1, sizeof(*disk));
	if (disk && !gsDiskOpen(disk, data, size, name)) {
		free(disk);
		return NULL;
	}
	return (struct ArqDisk*) disk;
}

static void closeGs(struct ArqDisk* disk) {
	if (!disk) {
		return;
	}
	for (unsigned i = 0; i < 2; i++) {
		if (gs.disks[i] == (struct GsDisk*) disk) {
			gsInsert(&gs, i, NULL);
		}
	}
	gsDiskClose((struct GsDisk*) disk);
	free(disk);
}

static bool changedGs(const struct ArqDisk* disk) {
	return gsDiskChanged((const struct GsDisk*) disk);
}

static size_t changesSizeGs(const struct ArqDisk* disk) {
	return gsDiskChangesSize((const struct GsDisk*) disk);
}

static size_t changesMostGs(const struct ArqDisk* disk, unsigned cylinders, unsigned heads) {
	(void) cylinders, (void) heads;
	return gsDiskChangesMost((const struct GsDisk*) disk);
}

static bool changesSaveGs(const struct ArqDisk* disk, uint8_t* out, size_t size) {
	return gsDiskChangesSave((const struct GsDisk*) disk, out, size);
}

static bool changesLoadGs(struct ArqDisk* disk, const uint8_t* in, size_t size) {
	return gsDiskChangesLoad((struct GsDisk*) disk, in, size);
}

static const struct DisksKind gsKind = { openGs, closeGs, changedGs, changesSizeGs, changesMostGs, changesSaveGs, changesLoadGs };

// Drive 1 is the one the frontend changes. One that's in drive 2 comes out of it, and what was in drive 1 goes there.
static void insertGs(struct ArqDisk* disk, unsigned side) {
	(void) side;
	struct GsDisk* const was = gs.disks[0];
	if (disk && gs.disks[1] == (struct GsDisk*) disk) {
		gsInsert(&gs, 1, was);
	}
	if (was != (struct GsDisk*) disk) {
		gsInsert(&gs, 0, (struct GsDisk*) disk);
	}
}

// Whether to be a IIGS: when the option says so, or for a game in a folder of that name, or a .woz only for it
static bool wantsGs(const struct retro_game_info* game) {
	const char* const wanted = optionValue(environ_cb, "arq_mos_a2_model");
	if (wanted && strcmp(wanted, "auto")) {
		return !strncmp(wanted, "iigs", 4);
	}
	const uint8_t* const data = game->data;
	if (data && game->size > 62 && !memcmp(data, "WOZ2", 4) && !memcmp(data + 12, "INFO", 4) && data[21] == 2) {
		uint8_t const machines = data[60];
		if (machines) {
			return (machines & 0x20) && !(machines & (A2_FOR_IIE | A2_FOR_IIE_ENHANCED | A2_FOR_IIC));
		}
	}
	bool starts = true;
	for (const char* p = game->path; p && *p; p++) {
		if (starts && !strncasecmp(p, "apple2gs", 8) && (p[8] == '/' || p[8] == '\\')) {
			return true;
		}
		starts = *p == '/' || *p == '\\';
	}
	return false;
}

static const struct DisksKind diskKind = { openDisk, closeDisk, diskChanged, changesSize, changesMost, changesSave, changesLoad };

static void insertDisk(struct ArqDisk* disk, unsigned side) {
	(void) side;
	a2Insert(&a2, 0, (struct A2Disk*) disk);
}

bool a2cIsDisk(const char* path) {
	if (disksIs(path, A2C_DISKS)) {
		return true;
	}
	if (!path || strchr(path, '#') || !path_is_compressed_file(path)) {
		return false;
	}
	struct string_list* const list = file_archive_get_file_list(path, A2C_DISKS);
	bool const any = list && list->size;
	string_list_free(list);
	return any;
}

bool a2cLoad(retro_environment_t environment, const struct retro_game_info* game) {
	environ_cb = environment;
	a2cUnload();
	struct DisksGame const how = { .extensions = A2C_DISKS, .cylinders = A2_TRACKS, .heads = 1, .insert = insertDisk, .kind = &diskKind };
	struct DisksGame const howGs = { .extensions = A2C_DISKS, .cylinders = 80, .heads = 2, .insert = insertGs, .kind = &gsKind };
	memset(&gs.m, 0, sizeof(gs.m));
	gs.disks[0] = gs.disks[1] = NULL;
	// A IIGS here has only 3.5-inch drives, so a 5.25-inch disk is for the others
	isGs = wantsGs(game) && disksOpen(environ_cb, NULL, game, &howGs);
	if (isGs) {
		gsInsert(&gs, 1, (struct GsDisk*) disksGet(1));
		time_t const now = time(NULL);
		struct tm* const local = localtime(&now);
		if (local) {
			// Seconds since 1904 began, by the clock on the wall
			int64_t const year = local->tm_year + 1900;
			int64_t const days = 365 * (year - 1904) + (year - 1901) / 4 + local->tm_yday;
			gs.m.seconds = (uint32_t) (((days * 24 + local->tm_hour) * 60 + local->tm_min) * 60 + local->tm_sec);
		}
	}
	if (!isGs && !disksOpen(environ_cb, NULL, game, &how)) {
		struct retro_message message = { "arqMOS: this isn't an Apple II disk image it knows", 480 };
		environ_cb(RETRO_ENVIRONMENT_SET_MESSAGE, &message);
		return false;
	}
	if (!powerOn()) {
		disksClose();
		return false;
	}
	loaded = true;
	resetHeld = false;
	a2cReadOptions();
	static struct retro_memory_descriptor descriptors[2];
	static struct retro_memory_map map = { descriptors, 2 };
	descriptors[0] = (struct retro_memory_descriptor) { RETRO_MEMDESC_SYSTEM_RAM, a2cRam(), 0, 0x00000, 0, 0, 0x10000, NULL };
	descriptors[1] = (struct retro_memory_descriptor) { RETRO_MEMDESC_SYSTEM_RAM, a2cRam() + 0x10000, 0, 0x10000, 0, 0, 0x10000, NULL };
	environ_cb(RETRO_ENVIRONMENT_SET_MEMORY_MAPS, &map);
	return true;
}

void a2cUnload(void) {
	disksClose();
	if (loaded) {
		oskUse(NULL, 0);
	}
	loaded = false;
	isGs = false;
}

bool a2cLoaded(void) {
	return loaded;
}

void a2cReset(void) {
	powerOn();
}

double a2cFps(void) {
	return isGs ? GS_FPS : A2_FPS;
}

double a2cSoundRate(void) {
	return isGs ? GS_SOUND_RATE : A2_SOUND_RATE;
}

// --- A frame

// A paddle's value: the D-pad at its ends, or the stick, whose corners reach them too
static uint8_t paddle(bool low, bool high, int stick) {
	if (low != high) {
		return low ? 0 : 255;
	}
	int const past = stick > 4000 ? stick - 4000 : stick < -4000 ? stick + 4000 : 0;
	int const value = 128 + past * 128 / 20000;
	return (uint8_t) (value < 0 ? 0 : value > 255 ? 255 : value);
}

static void readInput(struct A2Input* input, retro_input_state_t state, retro_input_state_t typed) {
	memset(pressed, 0, sizeof(pressed));
	keysRead(typed, heldKeys, press);
	bool pads[2][16];
	for (unsigned port = 0; port < 2; port++) {
		for (unsigned id = 0; id < 16; id++) {
			pads[port][id] = state(port, RETRO_DEVICE_JOYPAD, 0, id) != 0;
		}
	}
	if (oskHas()) {
		const bool* const p = pads[0];
		unsigned held = p[RETRO_DEVICE_ID_JOYPAD_SELECT] ? OSK_TOGGLE | OSK_HOLDING : 0u;
		if (oskTakesPad()) {
			held |= (p[RETRO_DEVICE_ID_JOYPAD_UP] ? OSK_UP : 0u) | (p[RETRO_DEVICE_ID_JOYPAD_DOWN] ? OSK_DOWN : 0u) |
				(p[RETRO_DEVICE_ID_JOYPAD_LEFT] ? OSK_LEFT : 0u) | (p[RETRO_DEVICE_ID_JOYPAD_RIGHT] ? OSK_RIGHT : 0u) |
				(p[RETRO_DEVICE_ID_JOYPAD_A] || p[RETRO_DEVICE_ID_JOYPAD_B] ? OSK_PRESS : 0u) |
				(p[RETRO_DEVICE_ID_JOYPAD_Y] ? OSK_LATCH : 0u);
		}
		oskUpdate(held);
		oskForEachDown(pressOsk);
	}
	bool const taken = oskTakesPad();
	if (taken) {
		memset(pads[0], 0, sizeof(pads[0]));
	}
	buttonsWait = buttonsWait && (pads[0][RETRO_DEVICE_ID_JOYPAD_A] || pads[0][RETRO_DEVICE_ID_JOYPAD_B]);
	for (int i = 0; i < BUTTONS; i++) {
		if (pads[0][buttons[i].id]) {
			press(buttonKeys[i]);
		}
	}
	for (unsigned port = 0; port < 2; port++) {
		const bool* const p = pads[port];
		int const x = !port && taken ? 0 : state(port, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_LEFT, RETRO_DEVICE_ID_ANALOG_X);
		int const y = !port && taken ? 0 : state(port, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_LEFT, RETRO_DEVICE_ID_ANALOG_Y);
		input->paddle[2 * port] = paddle(p[RETRO_DEVICE_ID_JOYPAD_LEFT], p[RETRO_DEVICE_ID_JOYPAD_RIGHT], x);
		input->paddle[2 * port + 1] = paddle(p[RETRO_DEVICE_ID_JOYPAD_UP], p[RETRO_DEVICE_ID_JOYPAD_DOWN], y);
	}
	input->button[0] = (pads[0][RETRO_DEVICE_ID_JOYPAD_B] && !buttonsWait) || pressed[KEY_BUTTON0];
	input->button[1] = (pads[0][RETRO_DEVICE_ID_JOYPAD_A] && !buttonsWait) || pressed[KEY_BUTTON1];
	input->button[2] = pads[1][RETRO_DEVICE_ID_JOYPAD_B];
	memset(input->keys, 0, sizeof(input->keys));
	for (int key = 0; key < 128; key++) {
		input->keys[key >> 3] |= (uint8_t) (pressed[key] << (key & 7));
	}
	int moves[2];
	for (unsigned axis = 0; axis < 2; axis++) {
		int const stick = taken ? 0 : state(0, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_RIGHT, axis ? RETRO_DEVICE_ID_ANALOG_Y : RETRO_DEVICE_ID_ANALOG_X);
		// At the stick's end, 6 steps a frame; slower near its middle
		int const past = stick > 4000 ? stick - 4000 : stick < -4000 ? stick + 4000 : 0;
		stickMoves[axis] += past / 16 * (past < 0 ? -past : past) / 32768;
		int const steps = stickMoves[axis] / 256;
		stickMoves[axis] -= steps * 256;
		moves[axis] = steps + state(0, RETRO_DEVICE_MOUSE, 0, axis ? RETRO_DEVICE_ID_MOUSE_Y : RETRO_DEVICE_ID_MOUSE_X);
	}
	input->mouseX = moves[0];
	input->mouseY = moves[1];
	input->mouseButton = pressed[KEY_MOUSE] || state(0, RETRO_DEVICE_MOUSE, 0, RETRO_DEVICE_ID_MOUSE_LEFT);
	input->shift = pressed[KEY_SHIFT];
	input->control = pressed[KEY_CONTROL];
	input->caps = pressed[KEY_CAPS];
}

void a2cSize(unsigned* width, unsigned* height) {
	*width = isGs ? (unsigned) gs.width : A2C_WIDTH;
	*height = isGs ? 2 * (unsigned) gs.height : A2C_HEIGHT;
}

// Each of the machine's lines is two of the picture's
static void draw(unsigned width, unsigned height) {
	for (unsigned y = 0; y < height / 2; y++) {
		uint16_t* const to = video + 2 * y * width;
		if (isGs) {
			const uint32_t* const from = gs.picture[y];
			for (unsigned x = 0; x < width; x++) {
				to[x] = (uint16_t) ((from[x] >> 8 & 0xF800) | (from[x] >> 5 & 0x07E0) | (from[x] >> 3 & 0x001F));
			}
		} else {
			const uint8_t* const from = a2.picture + y * A2_WIDTH;
			for (unsigned x = 0; x < width; x++) {
				to[x] = colors[from[x]];
			}
		}
		memcpy(to + width, to, width * sizeof(*to));
	}
}

void a2cRun(retro_video_refresh_t show, retro_audio_sample_batch_t audio, retro_input_state_t state, retro_input_state_t typed) {
	struct A2Input input;
	readInput(&input, state, typed);
	// Reset works as the key is let go, as the computer's does
	if (resetHeld && !pressed[KEY_RESET]) {
		if (isGs) {
			gsResetKey(&gs);
		} else {
			a2ResetKey(&a2);
		}
	}
	resetHeld = pressed[KEY_RESET];
	if (isGs) {
		gsRunFrame(&gs, &input);
		disksFrame(gs.m.diskActive);
		audio(gs.sound, (size_t) gs.soundFrames);
	} else {
		a2RunFrame(&a2, &input);
		disksFrame(a2.m.motor || a2.m.blockBusy);
		if (a2.soundFrames) {
			audio(a2.sound, (size_t) a2.soundFrames);
		}
	}
	unsigned width, height;
	a2cSize(&width, &height);
	if (width != shownWidth || height != shownHeight) {
		struct retro_game_geometry geometry = { width, height, A2C_MOST_WIDTH, A2C_MOST_HEIGHT, 4.0f / 3.0f };
		environ_cb(RETRO_ENVIRONMENT_SET_GEOMETRY, &geometry);
		shownWidth = width;
		shownHeight = height;
	}
	int av = RETRO_AV_ENABLE_VIDEO;
	bool dupe = false;
	if (environ_cb(RETRO_ENVIRONMENT_GET_AUDIO_VIDEO_ENABLE, &av) && !(av & RETRO_AV_ENABLE_VIDEO) &&
		environ_cb(RETRO_ENVIRONMENT_GET_CAN_DUPE, &dupe) && dupe) {
		show(NULL, width, height, width * sizeof(uint16_t));
		return;
	}
	draw(width, height);
	oskDraw(video, width, width, height);
	show(video, width, height, width * sizeof(uint16_t));
}

// --- States: the machine, the on-screen keyboard, whether Reset is held and the buttons wait, which disk is in the
// IIGS's drive 2 (counted from 1), and the disks

enum { EXTRA = OSK_STATE_SIZE + 3 };

static size_t machineSize(void) {
	return isGs ? gsStateSize() : a2StateSize();
}

size_t a2cStateSize(void) {
	return machineSize() + EXTRA + disksStateSize();
}

bool a2cSave(void* out) {
	uint8_t* const p = (uint8_t*) out + machineSize();
	if (isGs) {
		gsSave(&gs, out);
	} else {
		a2Save(&a2, out);
	}
	oskSave(p);
	p[OSK_STATE_SIZE] = resetHeld;
	p[OSK_STATE_SIZE + 1] = buttonsWait;
	p[OSK_STATE_SIZE + 2] = 0;
	for (unsigned i = 0; isGs && gs.disks[1] && i < DISKS_MOST; i++) {
		if (disksGet(i) == (struct ArqDisk*) gs.disks[1]) {
			p[OSK_STATE_SIZE + 2] = (uint8_t) (i + 1);
		}
	}
	return disksSave(p + EXTRA);
}

bool a2cLoadState(const void* in, size_t size) {
	const uint8_t* const p = (const uint8_t*) in + machineSize();
	if (size < a2cStateSize() || !disksLoad(p + EXTRA, disksStateSize())) {
		return false;
	}
	if (isGs) {
		uint8_t const second = p[OSK_STATE_SIZE + 2];
		gs.disks[1] = second ? (struct GsDisk*) disksGet(second - 1u) : NULL;
	}
	if (isGs ? !gsLoadState(&gs, in, gsStateSize()) : !a2LoadState(&a2, in, a2StateSize())) {
		return false;
	}
	oskLoad(p, OSK_STATE_SIZE);
	resetHeld = p[OSK_STATE_SIZE] != 0;
	buttonsWait = p[OSK_STATE_SIZE + 1] != 0;
	return true;
}

uint8_t* a2cRam(void) {
	return isGs ? gs.m.ram[0] : a2.m.ram[0];
}

uint8_t* a2cBattery(void) {
	return isGs ? gs.m.battery : NULL;
}
