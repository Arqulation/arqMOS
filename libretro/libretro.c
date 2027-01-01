/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "libretro.h"
#include "apple2core.h"
#include "bbccore.h"
#include "osk.h"
#include "oskline.h"
#include "linkmode.h"
#include "options.h"
#include "migrate.h"
#include "supervision/supervision.h"
#include "gamate/gamate.h"
#include "gameking/gameking.h"
#include "roms.h"
#include "creativision/creativision.h"

#include <file/archive_file.h>
#include <file/file_path.h>
#include <lists/string_list.h>

#include <zlib.h>

#include <math.h>
#include <time.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

// The libretro core: one of the 6502 family's consoles at a time, by the game loaded. The Watara
// Supervision and the Bit Corporation Gamate, which came from arqNES with their code unchanged, each
// with its four-shade LCD drawn in a palette and its sound at the console's own rate, played with one
// pad (two Gamates on a link cable with two); the VTech CreatiVision, with its two joysticks and
// its keyboard; TimeTop's GameKing and GameKing 3; the Apple II (apple2core.c); and the BBC Micro (bbccore.c).

static retro_environment_t environ_cb;
static retro_video_refresh_t video_cb;
static retro_audio_sample_batch_t audio_batch_cb;
static retro_input_poll_t input_poll_cb;
static retro_input_state_t input_state_cb;

// A Watara Supervision game (src/supervision)
static struct Supervision supervision;
static bool svLoaded;
// A Bit Corporation Gamate game (src/gamate). Link Mode Together: a second Gamate with the same game on
// controller 2, and how they're shown (0 side by side, 1 top and bottom, 2 or 3 player 1's or 2's).
// Separate: the other player's Gamate over netplay.
static struct Gamate gamate, gamateTwo;
static bool gmLoaded, gmLinked, gmSeparate;
// The screens as shown now (GM_SCREENS_*), which R2 and L2 change, and as Screen Layout last said
enum { GM_SCREENS_SIDE, GM_SCREENS_STACKED, GM_SCREENS_ONE };
static int gmScreen, gmScreenOption = -1;
// L2 Button's fast-forward, Screen Layout Control's player (-1 Auto), Show Player Numbers, the Switch
// Controller Combo, and the console controller 1 plays
enum { GM_SWITCH_START_L2_R2, GM_SWITCH_L_R_A_B, GM_SWITCH_L3_R3, GM_SWITCH_START_L3, GM_SWITCH_START_R3, GM_SWITCH_OFF };
static bool gmL2FastForward = true, gmPlayerNumbers = true;
static int gmR2Follows = -1, gmSwitchCombo, gmControllerFocus;
// A tag of this device's own in the states it saves: one from another device's session, loaded by
// netplay, means this device joined it (so with Auto its player is 2 even where RetroArch doesn't say)
static uint32_t gmSessionTag;
static bool gmJoined;
// A TimeTop GameKing or GameKing 3 game (src/gameking)
static struct GameKing gameKing;
static bool gkLoaded;

// The game loaded (its file name)
enum { CONTENT_NAME = 256 };
static char contentName[CONTENT_NAME];
static void svShowGame(void);
static void handheldCheatsApply(void);
static unsigned gamateWidth(void);
static unsigned gamateHeight(void);

// The handhelds' cheats: RAM bytes written before each frame
enum { HANDHELD_CHEATS = 64 };
static struct {
	uint16_t address;
	uint8_t value;
} handheldCheats[HANDHELD_CHEATS];
static int handheldCheatCount;

// The picture as the frontend gets it, RGB565: room for the widest, two Gamates side by side
// (Room for the widest picture: two Gamates side by side, or the CreatiVision's)
static uint16_t video[2 * GM_WIDTH * SV_HEIGHT > CRV_WIDTH * CRV_HEIGHT ? 2 * GM_WIDTH * SV_HEIGHT : CRV_WIDTH * CRV_HEIGHT];

// A VTech CreatiVision game (src/creativision), its colours, and whether it's the Japanese TMS9918A
// machine (60 Hz) rather than the TMS9929A's (50 Hz)
static struct Creativision creativision;
static bool crvLoaded, crvNtsc;
static uint16_t crvColors[16];

// Turbo: frames per press and release
enum { TURBO_FEWEST = 2, TURBO_MOST = 120 };

static struct OptionChoice onOffChoices[] = {
	{ "Off", 0 },
	{ "On", 1 },
};

// A channel's switch under Channel Selection
#define CHANNEL_VALUES { { "On", NULL }, { "Off", NULL }, { NULL, NULL } }

// Keys and values match saved configurations; labels are what the menu shows. Each key is arqNES's for
// the same option with arq_mos_ for arq_nes_, as the Supervision and Gamate had them there. showOptions
// hides the options that do nothing for the game loaded or with the others' values. The sections and
// their order are Arqulators' (docs/OPTIONS.md), the same in every arq emulator.
static struct retro_core_option_v2_definition optionDefinitions[] = {
	{ "arq_mos_a2_model", "Apple II Model", "Model",
		"Auto: an enhanced IIe, or a II Plus or II for a disk that says it's only for those. A few old games need the "
		"II Plus, and a few the II, for its Integer BASIC. A game in a folder named apple2gs gets the IIGS, whose oldest games "
		"need ROM 01. Applies on Restart, or when the game is next loaded for a change to or from the IIGS.",
		NULL, "system", { { "auto", "Auto" }, { "iie", "Apple IIe" }, { "iiplus", "Apple II Plus" }, { "ii", "Apple II" },
		{ "iigs", "Apple IIGS (ROM 03)" }, { "iigs1", "Apple IIGS (ROM 01)" }, { NULL, NULL } }, "auto" },
	{ "arq_mos_bbc_dfs", "BBC Micro Disk System", "BBC Disk System",
		"The ROM that reads the BBC Micro's disks. DFS 0.90 is the one most games were made with; DNFS 1.20 came later. "
		"Applies on Restart.",
		NULL, "system", { { "dfs090", "DFS 0.90" }, { "dnfs120", "DNFS 1.20" }, { NULL, NULL } }, "dfs090" },
	{ "arq_mos_crv_region", "CreatiVision Region", "Region",
		"The CreatiVision sold in Europe and Australia, with the TMS9929A at 50 Hz, or Japan's, with the "
		"TMS9918A at 60 Hz. Changing it restarts the console.",
		NULL, "system", { { "pal", "Europe and Australia (50 Hz)" }, { "ntsc", "Japan (60 Hz)" }, { NULL, NULL } }, "pal" },
	{ "arq_mos_gk_model", "GameKing Model", NULL,
		"Auto: the GameKing or the GameKing 3, as the cartridge says. The GameKing 3 plays the GameKing's too, larger and in "
		"its colors. Applies when the game is next loaded.",
		NULL, "system", { { "auto", "Auto" }, { "gameking3", "GameKing 3" }, { NULL, NULL } }, "auto" },
	{ "arq_mos_sv_palette", "LCD Palette", NULL,
		"The Supervision's, Gamate's or GameKing's four shades: greys, amber, the Gamate's green, or a Game Boy's screen.",
		NULL, "video", { { "Grey", NULL }, { "Game Boy", NULL }, { "Game Boy Pocket", NULL }, { "Game Boy Light", NULL },
		{ "Amber", NULL }, { "Gamate", NULL }, { NULL, NULL } }, "Grey" },
	{ "arq_mos_sv_ghosting", "LCD Ghosting", NULL,
		"Changes fade in over a few frames, as on the handhelds' slow LCDs. Flickering sprites "
		"need it.",
		NULL, "video", { { "disabled", "Off" }, { "25", "25%" }, { "half", "50%" }, { "75", "75%" }, { "enabled", "100%" },
		{ NULL, NULL } }, "disabled" },
	{ "arq_mos_a2_picture", "Apple II Screen", "Screen",
		"A color television's picture, or a monochrome monitor's, which 80-column text is clearer on.",
		NULL, "video", { { "color", "Color" }, { "white", "White" }, { "green", "Green" }, { "amber", "Amber" }, { NULL, NULL } }, "color" },
	{ "arq_mos_bbc_picture", "BBC Micro Screen", "BBC Screen",
		"A color monitor's picture, or a monochrome one's.",
		NULL, "video", { { "color", "Color" }, { "white", "White" }, { "green", "Green" }, { "amber", "Amber" }, { NULL, NULL } }, "color" },
	{ "arq_mos_a2_mockingboard", "Mockingboard", NULL,
		"A sound card many Apple II games play music on. Each half has its own side; Mono plays both on both sides. "
		"Off takes the card out, on Restart.",
		NULL, "audio", { { "enabled", "Stereo" }, { "mono", "Mono" }, { "disabled", "Off" }, { NULL, NULL } }, "enabled" },
	{ "arq_mos_crv_clicks", "CreatiVision Sound Chip Clicks", "Sound Chip Clicks",
		"On: the sound chip as MAME has it, so the keyboard scan clicks in quiet stretches (a few to dozens of "
		"times a second) and the sound is quieter. Which a real console does isn't known.",
		NULL, "audio", { { "disabled", "Off" }, { "enabled", "On" }, { NULL, NULL } }, "disabled" },
	{ "arq_mos_turbo_period", "Turbo Button Period", NULL,
		"Frames per press while a turbo button is held: X for A, Y for B.",
		NULL, "input", { { NULL, NULL } }, "4" },
	{ "arq_mos_opposing", "Allow Opposing Directions", NULL,
		"Left and right (or up and down) held together, which a real pad can't do. A few games glitch.",
		NULL, "input", { { "Off", NULL }, { "On", NULL }, { NULL, NULL } }, "Off" },
	{ "arq_mos_left_stick_dpad", "Left Stick as D-Pad", NULL, "The left stick presses the D-pad too. Off: the game ignores the left stick.",
		NULL, "input", { { "Off", NULL }, { "On", NULL }, { NULL, NULL } }, "On" },
	{ "arq_mos_a2_mouse", "Apple II Mouse", "Mouse",
		"An AppleMouse II, moved by a mouse or the right stick. Off takes its card out. Applies on Restart.",
		NULL, "input", { { "enabled", "On" }, { "disabled", "Off" }, { NULL, NULL } }, "enabled" },
	{ "arq_mos_a2_osk", "On-Screen Keyboard", NULL,
		"Select opens the Apple II's keyboard over the picture. Each stick moves over half of it and L2 and R2 type, or the "
		"D-pad and A. Y holds a key down, X deletes and Start enters. On a touch screen, touch the keys.",
		NULL, "input", { { "enabled", "On" }, { "disabled", "Off" }, { NULL, NULL } }, "enabled" },
	{ "arq_mos_bbc_osk", "BBC Micro On-Screen Keyboard", "BBC On-Screen Keyboard",
		"Select opens the BBC Micro's keyboard over the picture. Each stick moves over half of it and L2 and R2 type, or the "
		"D-pad and A. Y holds a key down, X deletes and Start enters. On a touch screen, touch the keys.",
		NULL, "input", { { "enabled", "On" }, { "disabled", "Off" }, { NULL, NULL } }, "enabled" },
	{ "arq_mos_crv_osk", "CreatiVision On-Screen Keyboard", NULL,
		"R3 opens the CreatiVision's keyboard over the picture. Each stick moves over half of it and L2 and R2 type, or the "
		"D-pad and A. Y holds a key down, X goes back a letter and Start enters. On a touch screen, touch the keys.",
		NULL, "input", { { "enabled", "On" }, { "disabled", "Off" }, { NULL, NULL } }, "enabled" },
	{ "arq_mos_osk_thumbs", "Two-Thumb Typing", NULL,
		"How two thumbs type on the on-screen keyboard. Buttons, for a controller without sticks: the D-pad moves over the "
		"left half and A, B, X and Y over the right, L and R type, and L2 deletes.",
		NULL, "input", { { "sticks", "Sticks" }, { "buttons", "Buttons" }, { NULL, NULL } }, "sticks" },
	{ "arq_mos_osk_type", "Keyboard Typing Buttons", NULL,
		"Which buttons press the on-screen keyboard's highlighted keys. Auto: L2 and R2 with sticks, L and R with Two-Thumb "
		"Typing on Buttons.",
		NULL, "input", { { "auto", "Auto" }, { "l_r", "L and R" }, { "l2_r2", "L2 and R2" }, { NULL, NULL } }, "auto" },
	{ "arq_mos_osk_opacity", "Keyboard Opacity", NULL, "How much of the picture the on-screen keyboard's keys hide.",
		NULL, "input", { OSK_OPACITY_VALUES, { NULL, NULL } }, "50" },
	{ "arq_mos_osk_place", "Keyboard Position", NULL,
		"Where the on-screen keyboard opens. Top is for games that show something at the bottom of the picture. The arrow at "
		"its corner moves it to the other end, as does R3 on the computers.",
		NULL, "input", { { "bottom", "Bottom" }, { "top", "Top" }, { NULL, NULL } }, "bottom" },
	{ "arq_mos_bbc_plus1", "Electron Joystick", NULL,
		"The Electron's Plus 1, which joysticks and cartridges plug into. Auto: with a cartridge. On: with a disk or tape "
		"too, for those with a joystick. Applies on Restart.",
		NULL, "input", { { "auto", "Auto" }, { "enabled", "On" }, { NULL, NULL } }, "auto" },
	{ "arq_mos_a2_key_up", "D-Pad Up Key", "D-Pad Up", "The key this also presses on the Apple II.", NULL, "input_keys", { { NULL, NULL } }, "None" },
	{ "arq_mos_a2_key_down", "D-Pad Down Key", "D-Pad Down", "The key this also presses on the Apple II.", NULL, "input_keys", { { NULL, NULL } }, "None" },
	{ "arq_mos_a2_key_left", "D-Pad Left Key", "D-Pad Left", "The key this also presses on the Apple II.", NULL, "input_keys", { { NULL, NULL } }, "None" },
	{ "arq_mos_a2_key_right", "D-Pad Right Key", "D-Pad Right", "The key this also presses on the Apple II.", NULL, "input_keys", { { NULL, NULL } }, "None" },
	{ "arq_mos_a2_key_start", "Start Button Key", "Start Button", "The key this also presses on the Apple II.", NULL, "input_keys", { { NULL, NULL } }, "Return" },
	{ "arq_mos_a2_key_x", "X Button Key", "X Button", "The key this also presses on the Apple II.", NULL, "input_keys", { { NULL, NULL } }, "Space" },
	{ "arq_mos_a2_key_y", "Y Button Key", "Y Button", "The key this also presses on the Apple II.", NULL, "input_keys", { { NULL, NULL } }, "Esc" },
	{ "arq_mos_a2_key_l", "L Button Key", "L Button", "The key this also presses on the Apple II.", NULL, "input_keys", { { NULL, NULL } }, "1" },
	{ "arq_mos_a2_key_r", "R Button Key", "R Button", "The key this also presses on the Apple II.", NULL, "input_keys", { { NULL, NULL } }, "2" },
	{ "arq_mos_a2_key_l2", "L2 Button Key", "L2 Button", "The key this also presses on the Apple II.", NULL, "input_keys", { { NULL, NULL } }, "None" },
	{ "arq_mos_a2_key_l3", "L3 Button Key", "L3 Button", "The key this also presses on the Apple II.", NULL, "input_keys", { { NULL, NULL } }, "None" },
	{ "arq_mos_a2_key_r3", "R3 Button Key", "R3 Button", "The key this also presses on the Apple II.", NULL, "input_keys", { { NULL, NULL } }, "Mouse Button" },
	{ "arq_mos_bbc_key_up", "BBC Micro D-Pad Up Key", "BBC D-Pad Up", "The key this presses on the BBC Micro.", NULL, "input_keys", { { NULL, NULL } }, ":" },
	{ "arq_mos_bbc_key_down", "BBC Micro D-Pad Down Key", "BBC D-Pad Down", "The key this presses on the BBC Micro.", NULL, "input_keys", { { NULL, NULL } }, "/" },
	{ "arq_mos_bbc_key_left", "BBC Micro D-Pad Left Key", "BBC D-Pad Left", "The key this presses on the BBC Micro.", NULL, "input_keys", { { NULL, NULL } }, "Z" },
	{ "arq_mos_bbc_key_right", "BBC Micro D-Pad Right Key", "BBC D-Pad Right", "The key this presses on the BBC Micro.", NULL, "input_keys", { { NULL, NULL } }, "X" },
	{ "arq_mos_bbc_key_b", "BBC Micro B Button Key", "BBC B Button", "The key this presses on the BBC Micro.", NULL, "input_keys", { { NULL, NULL } }, "Return" },
	{ "arq_mos_bbc_key_a", "BBC Micro A Button Key", "BBC A Button", "The key this presses on the BBC Micro.", NULL, "input_keys", { { NULL, NULL } }, "Space" },
	{ "arq_mos_bbc_key_x", "BBC Micro X Button Key", "BBC X Button", "The key this presses on the BBC Micro.", NULL, "input_keys", { { NULL, NULL } }, "Shift" },
	{ "arq_mos_bbc_key_y", "BBC Micro Y Button Key", "BBC Y Button", "The key this presses on the BBC Micro.", NULL, "input_keys", { { NULL, NULL } }, "Escape" },
	{ "arq_mos_bbc_key_start", "BBC Micro Start Button Key", "BBC Start Button", "The key this presses on the BBC Micro.", NULL, "input_keys", { { NULL, NULL } }, "Space" },
	{ "arq_mos_bbc_key_l", "BBC Micro L Button Key", "BBC L Button", "The key this presses on the BBC Micro.", NULL, "input_keys", { { NULL, NULL } }, "1" },
	{ "arq_mos_bbc_key_r", "BBC Micro R Button Key", "BBC R Button", "The key this presses on the BBC Micro.", NULL, "input_keys", { { NULL, NULL } }, "2" },
	{ "arq_mos_bbc_key_l2", "BBC Micro L2 Button Key", "BBC L2 Button", "The key this presses on the BBC Micro.", NULL, "input_keys", { { NULL, NULL } }, "None" },
	{ "arq_mos_bbc_key_l3", "BBC Micro L3 Button Key", "BBC L3 Button", "The key this presses on the BBC Micro.", NULL, "input_keys", { { NULL, NULL } }, "None" },
	{ "arq_mos_bbc_key_r3", "BBC Micro R3 Button Key", "BBC R3 Button", "The key this presses on the BBC Micro.", NULL, "input_keys", { { NULL, NULL } }, "None" },
	{ "arq_mos_gm_link", "Link Mode", "Mode",
		"The Gamate's link cable, for its two-player games. Together: both Gamates on every device, the second "
		"on controller 2 or the second player, restarted when this changes; Separate: one Gamate per device over "
		"netplay, set when the game starts, and most link games play badly this way over Wi-Fi; Off: one Gamate.",
		NULL, "link", { { "together", "Together" }, { "separate", "Separate" }, { "off", "Off" }, { NULL, NULL } }, "off" },
	{ "arq_mos_gm_link_timing", "Gamate Link Timing", "Gamate Timing",
		"Exact keeps the two in step, as on the cable, and a slow network slows the game down; Standard keeps full "
		"speed, but some two-player games may not start. Both players pick the same, and it applies when the game starts.",
		NULL, "link", { { "exact", "Exact" }, { "standard", "Standard" }, { NULL, NULL } }, "exact" },
	{ "arq_mos_gm_link_screen", "Screen Layout", NULL,
		"How the screens are arranged. R2 changes it while playing.",
		NULL, "link", { { "side by side", "Side by Side" }, { "top and bottom", "Top and Bottom" },
		{ "player 1", "Player 1 Only" }, { "player 2", "Player 2 Only" }, { NULL, NULL } }, "side by side" },
	{ "arq_mos_gm_link_l2", "L2 Button", NULL,
		"Outside netplay, L2 fast-forwards or goes back a layout. In netplay it always goes back.",
		NULL, "link", { { "fast forward", "Fast-Forward" }, { "previous screens", "Previous Layout" }, { NULL, NULL } },
		"fast forward" },
	{ "arq_mos_gm_r2_follows", "Screen Layout Control", NULL,
		"In netplay, whose L2 and R2 change this device's screens. Auto: this device's player.",
		NULL, "link", { { "auto", "Auto" }, { "1", "Player 1" }, { "2", "Player 2" }, { NULL, NULL } }, "auto" },
	{ "arq_mos_gm_switch_controller", "Switch Controller Combo", NULL,
		"Moves controller 1 to the next console (not in netplay).",
		NULL, "link",
		{ { "start l2 r2", "Start + L2 + R2" }, { "l r a b", "L + R + A + B" }, { "l3 r3", "L3 + R3" }, { "start l3", "Start + L3" },
		{ "start r3", "Start + R3" }, { "off", "Off" }, { NULL, NULL } }, "start l2 r2" },
	{ "arq_mos_gm_player_numbers", "Show Player Numbers", NULL,
		"Each player's number, faintly, at the top left of their screen.",
		NULL, "link", { { "disabled", "Off" }, { "enabled", "On" }, { NULL, NULL } }, "enabled" },
	{ "arq_mos_sv_game", "Multicart Game", NULL,
		"The game a Supervision multicart without a menu plays; Reset moves on to the next one. Changing it "
		"restarts the console.",
		NULL, "media", { { "1", "Game 1" }, { "2", "Game 2" }, { "3", "Game 3" }, { "4", "Game 4" }, { "5", "Game 5" },
		{ "6", "Game 6" }, { "7", "Game 7" }, { "8", "Game 8" }, { NULL, NULL } }, "1" },
	{ "arq_mos_bbc_boot", "BBC Micro Auto-Start", "BBC Auto-Start",
		"Starts the disk, as holding Shift does when the BBC Micro is turned on, or types what loads a tape's first program. "
		"Off: it waits for a command. Applies on Restart.",
		NULL, "media", { { "enabled", "On" }, { "disabled", "Off" }, { NULL, NULL } }, "enabled" },
	{ "arq_mos_bbc_machine", "BBC Micro or Electron", "Acorn Machine",
		"The Acorn machine that a disk, a tape or a cartridge runs on. Auto: the Electron or, for disks, the "
		"Master if a folder or the file has its name in it, or else the BBC Micro. ADFS disks (.adf, .adm, .adl, .fdi) are "
		"the Master's unless they're the Electron's. Applies on the next load.",
		NULL, "media", { { "auto", "Auto" }, { "bbc", "BBC Micro" }, { "master", "BBC Master" }, { "electron", "Electron" }, { NULL, NULL } }, "auto" },
	{ "arq_mos_bbc_tape", "BBC Micro Tape Speed", "BBC Tape Speed",
		"Fast loads a cassette about eight times as quickly as a real one, which took minutes. A few games' own loaders may "
		"need Original.",
		NULL, "media", { { "fast", "Fast" }, { "original", "Original" }, { NULL, NULL } }, "fast" },
	{ "arq_mos_bbc_protect", "BBC Micro Disk Write Protection", "BBC Disk Write Protection",
		"Auto: an original disk (.fsd) can't be written to, which a few games check. What's written goes to the save "
		"folder, never to the disk's own file.",
		NULL, "media", { { "auto", "Auto" }, { "enabled", "On" }, { "disabled", "Off" }, { NULL, NULL } }, "auto" },
	{ "arq_mos_channel_selection", "Channel Selection", NULL,
		"Shows a switch below for each channel, to hear one or a few on their own for ripping music or a "
		"closer listen; Off plays everything. Only the sound changes, so netplay, run-ahead and states aren't "
		"affected.",
		NULL, "advanced", { { "Off", NULL }, { "On", NULL }, { NULL, NULL } }, "Off" },
	{ "arq_mos_channel_sv_square1", "Square 1", NULL, "The Supervision's first square channel.", NULL, "advanced", CHANNEL_VALUES, "On" },
	{ "arq_mos_channel_sv_square2", "Square 2", NULL, "The Supervision's second square channel.", NULL, "advanced", CHANNEL_VALUES, "On" },
	{ "arq_mos_channel_sv_noise", "Noise", NULL, "The Supervision's noise channel.", NULL, "advanced", CHANNEL_VALUES, "On" },
	{ "arq_mos_channel_sv_samples", "Samples", NULL, "The Supervision's sample DMA.", NULL, "advanced", CHANNEL_VALUES, "On" },
	{ "arq_mos_channel_gm_a", "Channel A", NULL, "The Gamate's first square (with noise), on the left.", NULL, "advanced", CHANNEL_VALUES, "On" },
	{ "arq_mos_channel_gm_b", "Channel B", NULL, "The Gamate's second square (with noise), on the right.", NULL, "advanced", CHANNEL_VALUES, "On" },
	{ "arq_mos_channel_gm_c", "Channel C", NULL, "The Gamate's third square (with noise), in the middle.", NULL, "advanced", CHANNEL_VALUES, "On" },
	{ "arq_mos_channel_crv_tone1", "Tone 1", NULL, "The CreatiVision's first tone channel.", NULL, "advanced", CHANNEL_VALUES, "On" },
	{ "arq_mos_channel_crv_tone2", "Tone 2", NULL, "The CreatiVision's second tone channel.", NULL, "advanced", CHANNEL_VALUES, "On" },
	{ "arq_mos_channel_crv_tone3", "Tone 3", NULL, "The CreatiVision's third tone channel.", NULL, "advanced", CHANNEL_VALUES, "On" },
	{ "arq_mos_channel_crv_noise", "Noise", NULL, "The CreatiVision's noise channel.", NULL, "advanced", CHANNEL_VALUES, "On" },
	{ NULL, NULL, NULL, NULL, NULL, NULL, { { NULL, NULL } }, NULL },
};

static struct retro_core_option_v2_category categories[] = {
	{ "system", "System", "The Apple II's and GameKing's models, the BBC Micro's disk system and the CreatiVision's region." },
	{ "video", "Video", "The handhelds' LCD, and the computers' screens." },
	{ "audio", "Audio", "The CreatiVision's sound chip." },
	{ "input", "Input", "Turbo, the D-pad and the on-screen keyboards." },
	{ "input_keys", "Input: Keys", "The computers' keys that controller 1's buttons press." },
	{ "link", "Link", "Two Gamates on a link cable: Link Mode, its timing, and the two screens." },
	{ "media", "Media and Saves", "A Supervision multicart's game, and the BBC Micro's disks and tapes." },
	{ "advanced", "Advanced", "Switches to mute sound channels, for ripping music." },
	{ NULL, NULL, NULL },
};

static struct retro_core_options_v2 options = { categories, optionDefinitions };

static bool showOptions(void);

// Under Channel Selection, whether a channel (its key) is switched off
static bool muted(const char* key) {
	char option[48];
	snprintf(option, sizeof(option), "arq_mos_channel_%s", key);
	return optionIs(environ_cb, "arq_mos_channel_selection", "On") && optionIs(environ_cb, option, "Off");
}

void retro_set_environment(retro_environment_t cb) {
	environ_cb = cb;
	a2cPrepareOptions(optionDefinitions);
	bbccPrepareOptions(optionDefinitions);
	for (struct retro_core_option_v2_definition* d = optionDefinitions; d->key; d++) {
		if (!strcmp(d->key, "arq_mos_turbo_period")) {
			static char periods[TURBO_MOST - TURBO_FEWEST + 1][4];
			static char labels[TURBO_MOST - TURBO_FEWEST + 1][12];
			d->values[0] = (struct retro_core_option_value) { "off", "Off" };
			for (int i = 0; i <= TURBO_MOST - TURBO_FEWEST; i++) {
				snprintf(periods[i], sizeof(periods[i]), "%d", TURBO_FEWEST + i);
				snprintf(labels[i], sizeof(labels[i]), "%d frames", TURBO_FEWEST + i);
				d->values[i + 1] = (struct retro_core_option_value) { periods[i], labels[i] };
			}
		}
	}
	bool noGame = false;
	cb(RETRO_ENVIRONMENT_SET_SUPPORT_NO_GAME, &noGame);
	static const struct retro_controller_description pads[] = {
		{ "Controller", RETRO_DEVICE_JOYPAD },
	};
	static const struct retro_controller_info info[] = {
		{ pads, 1 }, { pads, 1 }, { NULL, 0 },
	};
	cb(RETRO_ENVIRONMENT_SET_CONTROLLER_INFO, (void*) info);
	optionsGive(cb, &options);
	static struct retro_core_options_update_display_callback update = { showOptions };
	cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_UPDATE_DISPLAY_CALLBACK, &update);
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
}

void retro_deinit(void) {
}

unsigned retro_api_version(void) {
	return RETRO_API_VERSION;
}

void retro_get_system_info(struct retro_system_info* info) {
	memset(info, 0, sizeof(*info));
	info->library_version = ARQ_MOS_VERSION;
	// RetroArch unpacks archives itself, so achievements identify the game inside; a frontend that
	// hands over a whole archive still has it opened here
	info->library_name = "arqMOS";
	info->valid_extensions = "sv|ws|bin|rom|gk|gk3|" A2C_DISKS "|" BBCC_DISKS "|" BBCC_TAPES "|m3u";
	info->need_fullpath = false;
	info->block_extract = false;
}

void retro_get_system_av_info(struct retro_system_av_info* info) {
	memset(info, 0, sizeof(*info));
	if (bbccLoaded()) {
		bbccAvInfo(info);
		return;
	}
	if (a2cLoaded()) {
		unsigned width, height;
		a2cSize(&width, &height);
		info->geometry = (struct retro_game_geometry) { width, height, A2C_MOST_WIDTH, A2C_MOST_HEIGHT, 4.0f / 3.0f };
		info->timing.fps = a2cFps();
		info->timing.sample_rate = a2cSoundRate();
		return;
	}
	if (crvLoaded) {
		info->geometry = (struct retro_game_geometry) { CRV_WIDTH, CRV_HEIGHT, CRV_WIDTH, CRV_HEIGHT, 4.0f / 3.0f };
		info->timing.fps = CRV_FPS(!crvNtsc);
		info->timing.sample_rate = CRV_SOUND_RATE;
		return;
	}
	if (gkLoaded) {
		// Both have a 3:2 screen
		unsigned const width = gameKing.three ? GK3_WIDTH : GK_WIDTH, height = gameKing.three ? GK3_HEIGHT : GK_HEIGHT;
		info->geometry = (struct retro_game_geometry) { width, height, width, height, 1.5f };
		info->timing.fps = GK_FPS;
		info->timing.sample_rate = (double) gameKing.clock / GK_SOUND_DIVIDER;
		return;
	}
	if (gmLoaded) {
		info->geometry = (struct retro_game_geometry) { gamateWidth(), gamateHeight(), 2 * GM_WIDTH, 2 * GM_HEIGHT,
			(float) gamateWidth() / gamateHeight() };
		info->timing.fps = GM_FPS;
		info->timing.sample_rate = GM_SOUND_RATE;
		return;
	}
	info->geometry = (struct retro_game_geometry) { SV_WIDTH, SV_HEIGHT, SV_WIDTH, SV_HEIGHT, 1.0f };
	info->timing.fps = SV_FPS;
	info->timing.sample_rate = SV_SOUND_RATE;
}

// Shows only the options that do something for the game loaded, with the other options' values.
// Without a game, all of them.
static bool showOptions(void) {
	bool const any = !svLoaded && !gmLoaded && !gkLoaded && !crvLoaded && !a2cLoaded() && !bbccLoaded();
	bool const channels = optionIs(environ_cb, "arq_mos_channel_selection", "On");
	for (const struct retro_core_option_v2_definition* d = optionDefinitions; d->key; d++) {
		bool const svChannel = !strncmp(d->key, "arq_mos_channel_sv_", 19), gmChannel = !strncmp(d->key, "arq_mos_channel_gm_", 19);
		bool const crvChannel = !strncmp(d->key, "arq_mos_channel_crv_", 20);
		bool show = true;
		if (svChannel || gmChannel || crvChannel) {
			show = channels && (any || (svChannel && svLoaded) || (gmChannel && gmLoaded) || (crvChannel && crvLoaded));
		} else if (!strcmp(d->key, "arq_mos_sv_palette") || !strcmp(d->key, "arq_mos_sv_ghosting")) {
			show = any || svLoaded || gmLoaded || (gkLoaded && !gameKing.three);
		} else if (!strcmp(d->key, "arq_mos_gk_model")) {
			show = any || gkLoaded;
		} else if (!strncmp(d->key, "arq_mos_a2_", 11)) {
			show = any || a2cLoaded();
		} else if (!strncmp(d->key, "arq_mos_bbc_", 12)) {
			show = any || bbccLoaded();
		} else if (!strncmp(d->key, "arq_mos_osk_", 12)) {
			show = any || crvLoaded || a2cLoaded() || bbccLoaded();
		} else if (!strcmp(d->key, "arq_mos_turbo_period") || !strcmp(d->key, "arq_mos_opposing") || !strcmp(d->key, "arq_mos_left_stick_dpad") ||
			!strcmp(d->key, "arq_mos_channel_selection")) {
			show = !a2cLoaded() && !bbccLoaded() && (!gkLoaded || strcmp(d->key, "arq_mos_channel_selection"));
		} else if (!strncmp(d->key, "arq_mos_crv_", 12)) {
			show = any || crvLoaded;
		} else if (!strcmp(d->key, "arq_mos_sv_game")) {
			show = any || (svLoaded && supervision.games > 1);
		} else if (!strcmp(d->key, "arq_mos_gm_link")) {
			show = any || gmLoaded;
		} else if (!strcmp(d->key, "arq_mos_gm_link_timing")) {
			show = any || (gmLoaded && gmSeparate);
		} else if (!strncmp(d->key, "arq_mos_gm_", 11)) {
			show = any || (gmLoaded && gmLinked);
		}
		struct retro_core_option_display display = { d->key, show };
		environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY, &display);
	}
	return true;
}

void retro_set_controller_port_device(unsigned port, unsigned device) {
	(void) port;
	(void) device;
}

void retro_reset(void) {
	if (bbccLoaded()) {
		bbccReset();
		return;
	}
	if (a2cLoaded()) {
		a2cReset();
		return;
	}
	if (crvLoaded) {
		crvReset(&creativision);
		return;
	}
	if (svLoaded) {
		svReset(&supervision);
		svShowGame();
		return;
	}
	if (gkLoaded) {
		gkReset(&gameKing);
		return;
	}
	if (gmLoaded) {
		gmReset(&gamate);
		gmReset(&gamateTwo);
	}
}

static int turboPeriod = 4;
static bool allowOpposing;
static bool leftStickDpad;
// The frame for the turbo buttons, from the machine's state: so the same on each device in netplay, and in
// run-ahead and rewind
static unsigned turboFrame;

// Names each button for the frontend's controls menu, the left stick as the D-pad while Left Stick as
// D-Pad is on.
static void giveDescriptors(void) {
	if (crvLoaded) {
		static const struct { unsigned id; const char* name; } crvButtons[] = {
			{ RETRO_DEVICE_ID_JOYPAD_LEFT, "Left" }, { RETRO_DEVICE_ID_JOYPAD_UP, "Up" },
			{ RETRO_DEVICE_ID_JOYPAD_DOWN, "Down" }, { RETRO_DEVICE_ID_JOYPAD_RIGHT, "Right" },
			{ RETRO_DEVICE_ID_JOYPAD_B, "Button 1" }, { RETRO_DEVICE_ID_JOYPAD_A, "Button 2" },
			{ RETRO_DEVICE_ID_JOYPAD_Y, "Turbo Button 1" }, { RETRO_DEVICE_ID_JOYPAD_X, "Turbo Button 2" },
			{ RETRO_DEVICE_ID_JOYPAD_START, "RET'N" }, { RETRO_DEVICE_ID_JOYPAD_SELECT, "Space" },
			{ RETRO_DEVICE_ID_JOYPAD_L, "Key 1" }, { RETRO_DEVICE_ID_JOYPAD_R, "Key 2" },
		};
		static struct retro_input_descriptor descriptors[2 * 14 + 4];
		unsigned count = 0;
		for (unsigned port = 0; port < 2; port++) {
			for (unsigned i = 0; i < sizeof(crvButtons) / sizeof(*crvButtons); i++) {
				descriptors[count++] = (struct retro_input_descriptor) { port, RETRO_DEVICE_JOYPAD, 0, crvButtons[i].id, crvButtons[i].name };
			}
			if (leftStickDpad) {
				descriptors[count++] = (struct retro_input_descriptor) { port, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_LEFT, RETRO_DEVICE_ID_ANALOG_X, "Left / Right" };
				descriptors[count++] = (struct retro_input_descriptor) { port, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_LEFT, RETRO_DEVICE_ID_ANALOG_Y, "Up / Down" };
			}
		}
		descriptors[count++] = (struct retro_input_descriptor) { 0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_L3, "Reset Key" };
		if (oskHas()) {
			descriptors[count++] = (struct retro_input_descriptor) { 0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_R3, "On-Screen Keyboard" };
		}
		descriptors[count++] = (struct retro_input_descriptor) { 0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_R2, "Fast-Forward" };
		descriptors[count] = (struct retro_input_descriptor) { 0, 0, 0, 0, NULL };
		environ_cb(RETRO_ENVIRONMENT_SET_INPUT_DESCRIPTORS, (void*) descriptors);
		return;
	}
	static const struct { unsigned id; const char* name; } buttons[] = {
		{ RETRO_DEVICE_ID_JOYPAD_LEFT, "Left" }, { RETRO_DEVICE_ID_JOYPAD_UP, "Up" },
		{ RETRO_DEVICE_ID_JOYPAD_DOWN, "Down" }, { RETRO_DEVICE_ID_JOYPAD_RIGHT, "Right" },
		{ RETRO_DEVICE_ID_JOYPAD_B, "B" }, { RETRO_DEVICE_ID_JOYPAD_A, "A" },
		{ RETRO_DEVICE_ID_JOYPAD_SELECT, "Select" }, { RETRO_DEVICE_ID_JOYPAD_START, "Start" },
		{ RETRO_DEVICE_ID_JOYPAD_X, "Turbo A" }, { RETRO_DEVICE_ID_JOYPAD_Y, "Turbo B" },
	};
	static struct retro_input_descriptor descriptors[2 * 14 + 1];
	unsigned count = 0;
	for (unsigned port = 0; port < 2; port++) {
		for (unsigned i = 0; i < 10; i++) {
			descriptors[count++] = (struct retro_input_descriptor) { port, RETRO_DEVICE_JOYPAD, 0, buttons[i].id, buttons[i].name };
		}
		if (leftStickDpad) {
			descriptors[count++] = (struct retro_input_descriptor) { port, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_LEFT, RETRO_DEVICE_ID_ANALOG_X, "D-Pad Left / D-Pad Right" };
			descriptors[count++] = (struct retro_input_descriptor) { port, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_LEFT, RETRO_DEVICE_ID_ANALOG_Y, "D-Pad Up / D-Pad Down" };
		}
		// The second player's two work with two Gamates together
		descriptors[count++] = (struct retro_input_descriptor) { port, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_R2,
			port ? "Two Gamates: Next Screen Layout" : "Fast-Forward; two Gamates: Next Screen Layout" };
		descriptors[count++] = (struct retro_input_descriptor) { port, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_L2,
			"Two Gamates: Fast-Forward or Previous Screen Layout" };
	}
	descriptors[count] = (struct retro_input_descriptor) { 0, 0, 0, 0, NULL };
	environ_cb(RETRO_ENVIRONMENT_SET_INPUT_DESCRIPTORS, (void*) descriptors);
}

static void readInputOptions(void) {
	const char* period = optionValue(environ_cb, "arq_mos_turbo_period");
	turboPeriod = period && !strcmp(period, "off") ? 0 : period ? atoi(period) : 4;
	if (turboPeriod && (turboPeriod < TURBO_FEWEST || turboPeriod > TURBO_MOST)) {
		turboPeriod = 4;
	}
	allowOpposing = optionChoice(environ_cb, "arq_mos_opposing", onOffChoices, 2, 0);
	bool stickDpad = optionChoice(environ_cb, "arq_mos_left_stick_dpad", onOffChoices, 2, 1);
	if (stickDpad != leftStickDpad) {
		leftStickDpad = stickDpad;
		giveDescriptors();
	}
}

static uint8_t readPad(unsigned port) {
	// Bits: A, B, Select, Start, Up, Down, Left, Right
	static const unsigned ids[8] = {
		RETRO_DEVICE_ID_JOYPAD_A, RETRO_DEVICE_ID_JOYPAD_B, RETRO_DEVICE_ID_JOYPAD_SELECT, RETRO_DEVICE_ID_JOYPAD_START,
		RETRO_DEVICE_ID_JOYPAD_UP, RETRO_DEVICE_ID_JOYPAD_DOWN, RETRO_DEVICE_ID_JOYPAD_LEFT, RETRO_DEVICE_ID_JOYPAD_RIGHT,
	};
	uint8_t pad = 0;
	for (int i = 0; i < 8; i++) {
		if (input_state_cb(port, RETRO_DEVICE_JOYPAD, 0, ids[i])) {
			pad |= 1 << i;
		}
	}
	// Turbo A and B: held for the first half of each period, up to 15 frames
	if (turboPeriod && turboFrame % (unsigned) turboPeriod < (unsigned) (turboPeriod / 2 < 15 ? turboPeriod / 2 : 15)) {
		if (input_state_cb(port, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_X)) {
			pad |= 0x01;
		}
		if (input_state_cb(port, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_Y)) {
			pad |= 0x02;
		}
	}
	if (leftStickDpad) {
		int x = input_state_cb(port, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_LEFT, RETRO_DEVICE_ID_ANALOG_X);
		int y = input_state_cb(port, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_LEFT, RETRO_DEVICE_ID_ANALOG_Y);
		pad |= (y < -0x4000 ? 0x10 : 0) | (y > 0x4000 ? 0x20 : 0) | (x < -0x4000 ? 0x40 : 0) | (x > 0x4000 ? 0x80 : 0);
	}
	// A pad can't press opposite directions at once
	if (!allowOpposing) {
		if ((pad & 0x30) == 0x30) {
			pad &= ~0x30;
		}
		if ((pad & 0xC0) == 0xC0) {
			pad &= ~0xC0;
		}
	}
	return pad;
}
// Netplay, once it has saved or loaded a state of this game: then R2 doesn't fast-forward, as the
// other players would have to wait
static bool netplaySeen;

static void checkNetplay(void) {
	int context = RETRO_SAVESTATE_CONTEXT_NORMAL;
	netplaySeen |= environ_cb(RETRO_ENVIRONMENT_GET_SAVESTATE_CONTEXT, &context) && context == RETRO_SAVESTATE_CONTEXT_ROLLBACK_NETPLAY;
}

// R2 held fast-forwards at the frontend's maximum run speed, outside netplay
static bool gamateSwitchStart(int port);

static void readFastForward(void) {
	static bool held;
	// (R2 types while the on-screen keyboard is open)
	bool now = !netplaySeen && !oskTakesPad() && input_state_cb(0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_R2) != 0;
	// Gamates together: R2 changes the screens, and L2 fast-forwards as the L2 Button option says
	if (gmLoaded && gmLinked) {
		now = false;
		for (int port = 0; port < 2; port++) {
			now |= !netplaySeen && gmL2FastForward && !gamateSwitchStart(port) &&
			       input_state_cb((unsigned) port, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_L2) != 0;
		}
	}
	if (now == held) {
		return;
	}
	held = now;
	struct retro_fastforwarding_override override = { .ratio = -1.0f, .fastforward = now, .notification = true, .inhibit_toggle = now };
	environ_cb(RETRO_ENVIRONMENT_SET_FASTFORWARDING_OVERRIDE, &override);
}

// The Supervision's picture in a palette's four shades, which LCD Ghosting fades between: levels 0-192
// (a shade every 64). As arqGBA has it, each pixel moves in linear light towards the new picture by a
// share each frame, set by the LCD's time constants to darken and to lighten (the first Game Boy's
// STN estimates, 50 and 110 ms; the Supervision's own aren't measured); 25%, 50% and 75% take that
// share of them. Its next level is read from a table, for each level now and shade wanted.
enum { SV_LEVELS = 3 * 64 + 1 };
static uint16_t svColors[SV_LEVELS];
// (Room for the widest picture: two Gamates side by side)
static uint8_t svLevel[2 * GM_WIDTH * SV_HEIGHT], svNext[SV_LEVELS][4];
static int svGhosting, svPaletteShown = -1, svGameChosen;
static bool svLevelsSet;

static void buildSupervisionFade(int strength) {
	// Each level's light, from MAME's greys
	static const int greys[4] = { 0xE0, 0xB9, 0x54, 0x12 };
	float linear[SV_LEVELS];
	for (int level = 0; level < SV_LEVELS; level++) {
		int const shade = level >> 6 < 3 ? level >> 6 : 2, within = level - shade * 64;
		float const grey = (greys[shade] * (64 - within) + greys[shade + 1] * within) / 64.0f;
		linear[level] = powf(grey / 255.0f, 2.2f);
	}
	float const frame = 1000.0f / SV_FPS;
	float const darken = 1 - expf(-frame * 4 / strength / 50), lighten = 1 - expf(-frame * 4 / strength / 110);
	for (int now = 0; now < SV_LEVELS; now++) {
		for (int shade = 0; shade < 4; shade++) {
			int const wanted = shade * 64, way = wanted > now ? 1 : -1;
			float const moved = linear[now] + (linear[wanted] - linear[now]) * (wanted > now ? darken : lighten);
			// The level nearest that light, at least one step on
			int next = now;
			while (next != wanted && fabsf(linear[next + way] - moved) <= fabsf(linear[next] - moved)) {
				next += way;
			}
			svNext[now][shade] = (uint8_t) (next == now && now != wanted ? now + way : next);
		}
	}
}

static void readSupervisionOptions(void) {
	// Lightest to darkest, as 0xRRGGBB; the first is MAME's Supervision greys, the last its Gamate
	static const uint32_t palettes[][4] = {
		{ 0xE0E0E0, 0xB9B9B9, 0x545454, 0x121212 },
		{ 0x9BBC0F, 0x8BAC0F, 0x306230, 0x0F380F },
		{ 0xC4CFA1, 0x8B956D, 0x4D533C, 0x1F1F1F },
		{ 0x00B581, 0x009A71, 0x00694A, 0x004F3B },
		{ 0xF8B800, 0xC08000, 0x704800, 0x281800 },
		{ 0x6BA64A, 0x437A63, 0x255955, 0x12424C },
	};
	static const struct OptionChoice paletteNames[] = {
		{ "Grey", 0 }, { "Game Boy", 1 }, { "Game Boy Pocket", 2 }, { "Game Boy Light", 3 }, { "Amber", 4 }, { "Gamate", 5 },
	};
	static const struct OptionChoice ghosting[] = { { "25", 1 }, { "half", 2 }, { "75", 3 }, { "enabled", 4 } };
	int const which = optionChoice(environ_cb, "arq_mos_sv_palette", paletteNames, 6, 0);
	if (which != svPaletteShown) {
		svPaletteShown = which;
		for (int level = 0; level < SV_LEVELS; level++) {
			int const shade = level >> 6 < 3 ? level >> 6 : 2, within = level - shade * 64;
			uint32_t const from = palettes[which][shade], to = palettes[which][shade + 1];
			int rgb[3];
			for (int c = 0; c < 3; c++) {
				int const a = (int) (from >> (16 - 8 * c) & 0xFF), b = (int) (to >> (16 - 8 * c) & 0xFF);
				rgb[c] = (a * (64 - within) + b * within + 32) / 64;
			}
			svColors[level] = (uint16_t) ((rgb[0] >> 3) << 11 | (rgb[1] >> 2) << 5 | rgb[2] >> 3);
		}
	}
	supervision.muted = (uint8_t) ((muted("sv_square1") ? SV_SQUARE1 : 0) | (muted("sv_square2") ? SV_SQUARE2 : 0) |
		(muted("sv_noise") ? SV_NOISE : 0) | (muted("sv_samples") ? SV_SAMPLES : 0));
	gamate.muted = (uint8_t) ((muted("gm_a") ? GM_CHANNEL_A : 0) | (muted("gm_b") ? GM_CHANNEL_B : 0) | (muted("gm_c") ? GM_CHANNEL_C : 0));
	// A multicart's game chosen anew: the console restarts with it
	const char* game = optionValue(environ_cb, "arq_mos_sv_game");
	int const chosen = game && atoi(game) > 0 ? atoi(game) : 1;
	if (svLoaded && supervision.games > 1 && chosen != svGameChosen) {
		svGameChosen = chosen;
		if ((uint32_t) (chosen - 1) % supervision.games != supervision.m.game) {
			svPlay(&supervision, (uint32_t) (chosen - 1));
			svShowGame();
		}
	}
	int const strength = optionChoice(environ_cb, "arq_mos_sv_ghosting", ghosting, 4, 0);
	if (strength != svGhosting) {
		svGhosting = strength;
		svLevelsSet = false;
		if (strength) {
			buildSupervisionFade(strength);
		}
	}
}

// A multicart's game playing: shown, and kept as the Multicart Game option (which then changes nothing)
static void svShowGame(void) {
	if (supervision.games < 2) {
		return;
	}
	static char text[40], value[4];
	snprintf(text, sizeof(text), "Game %u of %u", supervision.m.game + 1u, supervision.games);
	struct retro_message message = { text, 120 };
	environ_cb(RETRO_ENVIRONMENT_SET_MESSAGE, &message);
	snprintf(value, sizeof(value), "%u", supervision.m.game + 1u);
	struct retro_variable variable = { "arq_mos_sv_game", value };
	if (environ_cb(RETRO_ENVIRONMENT_SET_VARIABLE, &variable)) {
		svGameChosen = (int) supervision.m.game + 1;
	}
}

// The Gamate's memory for achievements, as the CPU sees it (player 1's with two together): its 1 KiB of
// RAM at $0000, mirrored to $1FFF. rcheevos has no Gamate yet; this is ready for when it does.
static void setGamateMemoryMaps(void) {
	static struct retro_memory_descriptor descriptors[1];
	static struct retro_memory_map map = { descriptors, 1 };
	descriptors[0] = (struct retro_memory_descriptor) { RETRO_MEMDESC_SYSTEM_RAM, gamate.m.ram, 0, 0x0000, 0xE000, 0x1C00, sizeof(gamate.m.ram), NULL };
	environ_cb(RETRO_ENVIRONMENT_SET_MEMORY_MAPS, &map);
	bool achievements = true;
	environ_cb(RETRO_ENVIRONMENT_SET_SUPPORT_ACHIEVEMENTS, &achievements);
}

// The Supervision's memory for achievements, where rcheevos has it: RAM, registers and video RAM
static void setSupervisionMemoryMaps(void) {
	static struct retro_memory_descriptor descriptors[3];
	static struct retro_memory_map map = { descriptors, 3 };
	descriptors[0] = (struct retro_memory_descriptor) { RETRO_MEMDESC_SYSTEM_RAM, supervision.m.ram, 0, 0x0000, 0, 0, 0x2000, NULL };
	descriptors[1] = (struct retro_memory_descriptor) { 0, supervision.m.reg, 0, 0x2000, 0, 0, 0x2000, NULL };
	descriptors[2] = (struct retro_memory_descriptor) { RETRO_MEMDESC_VIDEO_RAM, supervision.m.vram, 0, 0x4000, 0, 0, 0x2000, NULL };
	environ_cb(RETRO_ENVIRONMENT_SET_MEMORY_MAPS, &map);
	bool achievements = true;
	environ_cb(RETRO_ENVIRONMENT_SET_SUPPORT_ACHIEVEMENTS, &achievements);
}

// The Multicart Game option's values: the cartridge's games
static void svListGames(void) {
	for (struct retro_core_option_v2_definition* d = optionDefinitions; d->key; d++) {
		if (!strcmp(d->key, "arq_mos_sv_game")) {
			static const char* const values[8] = { "1", "2", "3", "4", "5", "6", "7", "8" };
			static const char* const labels[8] = { "Game 1", "Game 2", "Game 3", "Game 4", "Game 5", "Game 6", "Game 7", "Game 8" };
			uint32_t const count = supervision.games > 1 && supervision.games < 8 ? supervision.games : 8;
			for (uint32_t i = 0; i < 8; i++) {
				d->values[i] = i < count ? (struct retro_core_option_value) { values[i], labels[i] } : (struct retro_core_option_value) { NULL, NULL };
			}
			optionsGive(environ_cb, &options);
			return;
		}
	}
}

// A handheld's four-shade picture in the LCD Palette, faded by LCD Ghosting. A frame the frontend
// won't show (run-ahead, fast-forward) isn't drawn, nor does it fade the LCD.
static void showLcd(const uint8_t* picture, int width, int height, void (*decorate)(void)) {
	int av = RETRO_AV_ENABLE_VIDEO;
	bool dupe = false;
	if (environ_cb(RETRO_ENVIRONMENT_GET_AUDIO_VIDEO_ENABLE, &av) && !(av & RETRO_AV_ENABLE_VIDEO) &&
		environ_cb(RETRO_ENVIRONMENT_GET_CAN_DUPE, &dupe) && dupe) {
		video_cb(NULL, (unsigned) width, (unsigned) height, (size_t) width * sizeof(uint16_t));
		return;
	}
	int const count = width * height;
	if (!svGhosting || !svLevelsSet) {
		for (int i = 0; i < count; i++) {
			svLevel[i] = (uint8_t) (picture[i] * 64);
			video[i] = svColors[svLevel[i]];
		}
		svLevelsSet = svGhosting != 0;
	} else {
		for (int i = 0; i < count; i++) {
			svLevel[i] = svNext[svLevel[i]][picture[i]];
			video[i] = svColors[svLevel[i]];
		}
	}
	if (decorate) {
		decorate();
	}
	video_cb(video, (unsigned) width, (unsigned) height, (size_t) width * sizeof(uint16_t));
}

// A Supervision frame: the pad's buttons (with turbo and the left stick) as the Supervision's.
static void runSupervision(void) {
	input_poll_cb();
	struct SvSquare* const count = supervision.m.square;
	turboFrame = (count[0].frames | (unsigned) count[1].frames << 8) + 1;
	count[0].frames = (uint8_t) turboFrame;
	count[1].frames = (uint8_t) (turboFrame >> 8);
	readFastForward();
	bool updated = false;
	if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE, &updated) && updated) {
		readInputOptions();
		readSupervisionOptions();
	}
	uint8_t pad = readPad(0), buttons = 0;
	static const uint8_t to[8] = { SV_A, SV_B, SV_SELECT, SV_START, SV_UP, SV_DOWN, SV_LEFT, SV_RIGHT };
	for (int i = 0; i < 8; i++) {
		buttons |= pad >> i & 1 ? to[i] : 0;
	}
	handheldCheatsApply();
	svRunFrame(&supervision, buttons);
	if (supervision.soundFrames) {
		audio_batch_cb(supervision.sound, supervision.soundFrames);
	}
	showLcd(supervision.picture, SV_WIDTH, SV_HEIGHT, NULL);
}

// A GameKing frame: the pad's buttons as its, Start and Select the other way round on the GameKing 3
static void runGameKing(void) {
	input_poll_cb();
	turboFrame = (unsigned) (gameKing.m.now / (gameKing.clock / 60)) + 1;
	readFastForward();
	bool updated = false;
	if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE, &updated) && updated) {
		readInputOptions();
		readSupervisionOptions();
	}
	uint8_t const pad = readPad(0);
	uint8_t buttons = 0;
	static const uint8_t to[8] = { GK_A, GK_B, GK_SELECT, GK_START, GK_UP, GK_DOWN, GK_LEFT, GK_RIGHT };
	for (int i = 0; i < 8; i++) {
		buttons |= pad >> i & 1 ? to[i] : 0;
	}
	if (gameKing.three) {
		buttons = (uint8_t) ((buttons & ~3) | (buttons & 1) << 1 | (buttons >> 1 & 1));
	}
	handheldCheatsApply();
	gkRunFrame(&gameKing, buttons);
	static int16_t stereo[2 * sizeof(gameKing.sound) / sizeof(*gameKing.sound)];
	for (int i = 0; i < gameKing.soundFrames; i++) {
		stereo[2 * i] = stereo[2 * i + 1] = gameKing.sound[i];
	}
	audio_batch_cb(stereo, (size_t) gameKing.soundFrames);
	if (!gameKing.three) {
		showLcd(gameKing.picture, GK_WIDTH, GK_HEIGHT, NULL);
		return;
	}
	int av = RETRO_AV_ENABLE_VIDEO;
	bool dupe = false;
	if (environ_cb(RETRO_ENVIRONMENT_GET_AUDIO_VIDEO_ENABLE, &av) && !(av & RETRO_AV_ENABLE_VIDEO) &&
		environ_cb(RETRO_ENVIRONMENT_GET_CAN_DUPE, &dupe) && dupe) {
		video_cb(NULL, GK3_WIDTH, GK3_HEIGHT, GK3_WIDTH * sizeof(uint16_t));
		return;
	}
	gkColors(&gameKing, video);
	video_cb(video, GK3_WIDTH, GK3_HEIGHT, GK3_WIDTH * sizeof(uint16_t));
}

// A Gamate's buttons: the pad's as the Gamate's, as for the Supervision, from the controller that
// plays it (controller 1 plays the console the Switch Controller Combo moved it to)
static uint8_t gamateButtons(unsigned console) {
	unsigned const port = gmLinked && !netplaySeen ? (console + 2 - (unsigned) gmControllerFocus) % 2 : console;
	uint8_t pad = readPad(port), buttons = 0;
	static const uint8_t to[8] = { GM_A, GM_B, GM_SELECT, GM_START, GM_UP, GM_DOWN, GM_LEFT, GM_RIGHT };
	for (int i = 0; i < 8; i++) {
		buttons |= pad >> i & 1 ? to[i] : 0;
	}
	return buttons;
}

// The Gamate's frame picture's size: one screen, or two side by side or top and bottom
static unsigned gamateWidth(void) {
	return gmLinked && gmScreen == GM_SCREENS_SIDE ? 2 * GM_WIDTH : GM_WIDTH;
}

static unsigned gamateHeight(void) {
	return gmLinked && gmScreen == GM_SCREENS_STACKED ? 2 * GM_HEIGHT : GM_HEIGHT;
}

// Link Mode and Screen Layout: Together in or out restarts both Gamates; the picture's shape follows.
// Separate is set when the game starts.
static void readGamateLink(bool loading) {
	bool const linked = optionIs(environ_cb, "arq_mos_gm_link", "together");
	static const struct OptionChoice screens[] = {
		{ "side by side", GM_SCREENS_SIDE }, { "top and bottom", GM_SCREENS_STACKED }, { "player 1", GM_SCREENS_ONE },
		{ "player 2", GM_SCREENS_ONE + 1 },
	};
	// R2 and L2 change the screens too; the option wins only when it changes
	int const chosen = optionChoice(environ_cb, "arq_mos_gm_link_screen", screens, 4, GM_SCREENS_SIDE);
	int const screen = chosen != gmScreenOption ? chosen : gmScreen;
	gmScreenOption = chosen;
	gmL2FastForward = !optionIs(environ_cb, "arq_mos_gm_link_l2", "previous screens");
	const char* follows = optionValue(environ_cb, "arq_mos_gm_r2_follows");
	gmR2Follows = follows && (*follows == '1' || *follows == '2') ? *follows - '1' : -1;
	gmPlayerNumbers = !optionIs(environ_cb, "arq_mos_gm_player_numbers", "disabled");
	static const struct OptionChoice combos[] = {
		{ "start l2 r2", GM_SWITCH_START_L2_R2 }, { "l r a b", GM_SWITCH_L_R_A_B }, { "l3 r3", GM_SWITCH_L3_R3 },
		{ "start l3", GM_SWITCH_START_L3 }, { "start r3", GM_SWITCH_START_R3 }, { "off", GM_SWITCH_OFF },
	};
	gmSwitchCombo = optionChoice(environ_cb, "arq_mos_gm_switch_controller", combos, 6, GM_SWITCH_START_L2_R2);
	unsigned const width = gamateWidth(), height = gamateHeight();
	if (linked != gmLinked && !loading) {
		gmReset(&gamate);
		gmReset(&gamateTwo);
		struct retro_message message = { linked ? "Link Mode Together: both Gamates restart" : "Link Mode Off: the Gamate restarts", 180 };
		environ_cb(RETRO_ENVIRONMENT_SET_MESSAGE, &message);
	}
	bool const shown = linked != gmLinked;
	gmLinked = linked;
	gmScreen = screen;
	bool const reshaped = gamateWidth() != width || gamateHeight() != height;
	svLevelsSet = svLevelsSet && !reshaped;
	if (!loading && reshaped) {
		struct retro_game_geometry g = { gamateWidth(), gamateHeight(), 2 * GM_WIDTH, 2 * GM_HEIGHT,
			(float) gamateWidth() / gamateHeight() };
		environ_cb(RETRO_ENVIRONMENT_SET_GEOMETRY, &g);
	}
	if (shown && !loading) {
		showOptions();
	}
}

// Link Mode Separate: this Gamate's cable to the other player's over netplay's packets (Arqulators'
// docs/LINK.md), else its usual netplay. The number in the name goes up when what's sent changes, and
// the timing is added to it, so RetroArch pairs only players whose two match.
static void gamateNetplay(bool separate, bool exact) {
	gmSeparate = separate;
	// Either Gamate sends whenever it likes: bytes over a frame apart don't wait for one that was late
	arqCableSeparateLongestGap(GM_FRAME_CYCLES);
	// Exact swaps bytes every half frame: games give up on answers that take much longer
	arqCableSeparateInterval(GM_CABLE_INTERVAL);
	gamate.cable = arqCableSeparate(environ_cb, separate, exact, GM_CABLE_LOOKAHEAD, "arqMOS Gamate link 6", "Gamate link cable");
}

// RetroArch after 1.22.2 says which netplay client this device is: 0 the host, then the devices that
// joined, each playing the player of its number. Not asked again in a game once it hasn't known.
#ifndef RETRO_ENVIRONMENT_GET_NETPLAY_CLIENT_INDEX
#define RETRO_ENVIRONMENT_GET_NETPLAY_CLIENT_INDEX (82 | RETRO_ENVIRONMENT_EXPERIMENTAL)
#endif
static bool gmClientUnknown;

// This device's session tag, made once netplay is seen: the time, the processor time used and where this
// core sits in memory, which differ from one device to the next
static void gamateTagSession(void) {
	while (netplaySeen && !gmSessionTag) {
		gmSessionTag = (uint32_t) time(NULL) * 2654435761u ^ (uint32_t) clock() ^ (uint32_t) (uintptr_t) &gmSessionTag;
	}
}

// A frame RetroArch runs again and doesn't show (run-ahead): buttons aren't taken as new presses
static bool gamateRerunning(void) {
	int av = RETRO_AV_ENABLE_VIDEO;
	return environ_cb(RETRO_ENVIRONMENT_GET_AUDIO_VIDEO_ENABLE, &av) && !(av & RETRO_AV_ENABLE_VIDEO);
}

// The Switch Controller Combo's buttons, and whether controller 1 holds them (outside netplay)
static const struct {
	int count;
	unsigned buttons[3];
} gmCombos[] = {
	[GM_SWITCH_START_L2_R2] = { 3, { RETRO_DEVICE_ID_JOYPAD_START, RETRO_DEVICE_ID_JOYPAD_L2, RETRO_DEVICE_ID_JOYPAD_R2 } },
	[GM_SWITCH_L_R_A_B] = { 3, { RETRO_DEVICE_ID_JOYPAD_L, RETRO_DEVICE_ID_JOYPAD_R, RETRO_DEVICE_ID_JOYPAD_A } },
	[GM_SWITCH_L3_R3] = { 2, { RETRO_DEVICE_ID_JOYPAD_L3, RETRO_DEVICE_ID_JOYPAD_R3 } },
	[GM_SWITCH_START_L3] = { 2, { RETRO_DEVICE_ID_JOYPAD_START, RETRO_DEVICE_ID_JOYPAD_L3 } },
	[GM_SWITCH_START_R3] = { 2, { RETRO_DEVICE_ID_JOYPAD_START, RETRO_DEVICE_ID_JOYPAD_R3 } },
};

static bool gamateSwitchHeld(void) {
	if (gmSwitchCombo == GM_SWITCH_OFF || netplaySeen) {
		return false;
	}
	for (int k = 0; k < gmCombos[gmSwitchCombo].count; k++) {
		if (!input_state_cb(0, RETRO_DEVICE_JOYPAD, 0, gmCombos[gmSwitchCombo].buttons[k])) {
			return false;
		}
	}
	// L + R + A + B: B too
	return gmSwitchCombo != GM_SWITCH_L_R_A_B || input_state_cb(0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_B);
}

// Controller 1 holding Start with the combo on Start + L2 + R2: its L2 and R2 only switch
static bool gamateSwitchStart(int port) {
	return gmSwitchCombo == GM_SWITCH_START_L2_R2 && port == 0 && !netplaySeen &&
	       input_state_cb(0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_START);
}

static void gamateNotify(const char* text) {
	struct retro_message message = { text, 120 };
	environ_cb(RETRO_ENVIRONMENT_SET_MESSAGE, &message);
}

// The Switch Controller Combo on controller 1 moves it to the next console
static void readGamateControllerSwitch(void) {
	static bool held;
	if (gamateRerunning()) {
		return;
	}
	if (netplaySeen) {
		gmControllerFocus = 0;
	}
	bool const now = gamateSwitchHeld();
	bool const pressed = now && !held;
	held = now;
	if (pressed) {
		gmControllerFocus = (gmControllerFocus + 1) % 2;
		static char name[48];
		snprintf(name, sizeof(name), "Controller 1: Player %d's Console", gmControllerFocus + 1);
		gamateNotify(name);
	}
}

// R2 moves to the next way of showing the screens, and L2 back unless it fast-forwards. In netplay
// each device shows the screens its own way, changed by one player's L2 and R2: Screen Layout
// Control's player, or with Auto this device's own, which RetroArch after 1.22.2 says; with one that
// doesn't, the host's player 1, or player 2 on a device that joined.
static void readGamateScreenKeys(void) {
	static bool held[2][2];
	if (gamateRerunning()) {
		return;
	}
	bool const netplay = netplaySeen;
	int here = gmJoined ? 1 : 0;
	unsigned client = 0;
	if (gmR2Follows >= 0) {
		here = gmR2Follows;
	} else if (netplay && !gmClientUnknown) {
		if (environ_cb(RETRO_ENVIRONMENT_GET_NETPLAY_CLIENT_INDEX, &client)) {
			here = client < 2 && !(client == 0 && gmJoined) ? (int) client : here;
		} else {
			gmClientUnknown = true;
		}
	}
	int step = 0;
	for (int port = 0; port < 2; port++) {
		if (netplay && port != here) {
			continue;
		}
		for (int k = netplay || !gmL2FastForward ? 0 : 1; k < 2; k++) {
			bool const now = !gamateSwitchStart(port) &&
			                 input_state_cb((unsigned) port, RETRO_DEVICE_JOYPAD, 0, k ? RETRO_DEVICE_ID_JOYPAD_R2 : RETRO_DEVICE_ID_JOYPAD_L2);
			if (now && !held[port][k]) {
				step += k ? 1 : -1;
			}
			held[port][k] = now;
		}
	}
	if (!step) {
		return;
	}
	gmScreen = ((gmScreen + step) % 4 + 4) % 4;
	svLevelsSet = false;
	struct retro_game_geometry g = { gamateWidth(), gamateHeight(), 2 * GM_WIDTH, 2 * GM_HEIGHT, (float) gamateWidth() / gamateHeight() };
	environ_cb(RETRO_ENVIRONMENT_SET_GEOMETRY, &g);
	static const char* const names[4] = { "Side by Side", "Top and Bottom", "Player 1 Only", "Player 2 Only" };
	gamateNotify(names[gmScreen]);
}

// Show Player Numbers: each player's number in a small badge, faintly, at the top left of their screen,
// as arqGBA draws it
static uint16_t blend565(uint16_t was, uint32_t color, int alpha) {
	int const r = (was >> 11) << 3, g = (was >> 5 & 63) << 2, b = (was & 31) << 3;
	int const cr = (int) (color >> 16 & 0xFF), cg = (int) (color >> 8 & 0xFF), cb = (int) (color & 0xFF);
	int const nr = (r * (256 - alpha) + cr * alpha) >> 8, ng = (g * (256 - alpha) + cg * alpha) >> 8, nb = (b * (256 - alpha) + cb * alpha) >> 8;
	return (uint16_t) ((nr >> 3) << 11 | (ng >> 2) << 5 | nb >> 3);
}

static void numberScreen(uint16_t* corner, int pitch, int player) {
	static const uint8_t glyphs[3][7] = {
		{ 0x1E, 0x11, 0x11, 0x1E, 0x10, 0x10, 0x10 }, { 0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E },
		{ 0x0E, 0x11, 0x01, 0x02, 0x04, 0x08, 0x1F },
	};
	static const uint32_t colors[2] = { 0x2F6FE0, 0xD83C3C };
	uint32_t const fill = colors[player], edge = (fill >> 1) & 0x7F7F7F;
	int const width = 15, height = 11;
	for (int y = 0; y < height; y++) {
		for (int x = 0; x < width; x++) {
			if ((x == 0 || x == width - 1) && (y == 0 || y == height - 1)) {
				continue;
			}
			bool const border = x == 0 || y == 0 || x == width - 1 || y == height - 1;
			int const gx = x - 2, gy = y - 2, glyph = gx < 5 ? 0 : 1, column = glyph ? gx - 6 : gx;
			bool const dot = !border && gy >= 0 && gy < 7 && column >= 0 && column < 5 && (gx < 5 || gx > 5) &&
			                 glyphs[glyph ? player + 1 : 0][gy] >> (4 - column) & 1;
			uint16_t* at = corner + (y + 2) * pitch + (x + 2);
			*at = dot ? blend565(*at, 0xFFFFFF, 170) : blend565(*at, border ? edge : fill, border ? 110 : 90);
		}
	}
}

static void numberGamates(void) {
	if (!gmPlayerNumbers) {
		return;
	}
	switch (gmScreen) {
	case GM_SCREENS_SIDE:
		numberScreen(video, 2 * GM_WIDTH, 0);
		numberScreen(video + GM_WIDTH, 2 * GM_WIDTH, 1);
		break;
	case GM_SCREENS_STACKED:
		numberScreen(video, GM_WIDTH, 0);
		numberScreen(video + GM_WIDTH * GM_HEIGHT, GM_WIDTH, 1);
		break;
	default:
		numberScreen(video, GM_WIDTH, gmScreen - GM_SCREENS_ONE);
		break;
	}
}

// A Gamate frame: the pad's buttons as the Gamate's, as for the Supervision; with the link cable,
// both Gamates, controller 2 the second's
static void runGamate(void) {
	input_poll_cb();
	turboFrame = ++gamate.m.turboFrames;
	readFastForward();
	bool updated = false;
	if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE, &updated) && updated) {
		readInputOptions();
		readSupervisionOptions();
		readGamateLink(false);
	}
	if (gmLinked) {
		readGamateControllerSwitch();
		readGamateScreenKeys();
	}
	handheldCheatsApply();
	if (!gmLinked) {
		arqCableFrameBegin();
		gmRunFrame(&gamate, gamateButtons(0));
		arqCableFrameEnd();
		if (gamate.soundFrames) {
			audio_batch_cb(gamate.sound, gamate.soundFrames);
		}
		showLcd(gamate.picture, GM_WIDTH, GM_HEIGHT, NULL);
		return;
	}
	gmRunLinked(&gamate, &gamateTwo, gamateButtons(0), gamateButtons(1));
	if (gmScreen >= GM_SCREENS_ONE) {
		const struct Gamate* shown = gmScreen == GM_SCREENS_ONE ? &gamate : &gamateTwo;
		if (shown->soundFrames) {
			audio_batch_cb(shown->sound, (size_t) shown->soundFrames);
		}
		showLcd(shown->picture, GM_WIDTH, GM_HEIGHT, numberGamates);
		return;
	}
	// Both: the sound mixed, the screens side by side or top and bottom
	static int16_t mixed[sizeof(gamate.sound) / sizeof(*gamate.sound)];
	int const frames = gamate.soundFrames < gamateTwo.soundFrames ? gamate.soundFrames : gamateTwo.soundFrames;
	for (int i = 0; i < 2 * frames; i++) {
		mixed[i] = (int16_t) ((gamate.sound[i] + gamateTwo.sound[i]) / 2);
	}
	if (frames) {
		audio_batch_cb(mixed, (size_t) frames);
	}
	static uint8_t both[2 * GM_WIDTH * GM_HEIGHT];
	if (gmScreen == GM_SCREENS_STACKED) {
		memcpy(both, gamate.picture, sizeof(gamate.picture));
		memcpy(both + GM_WIDTH * GM_HEIGHT, gamateTwo.picture, sizeof(gamateTwo.picture));
		showLcd(both, GM_WIDTH, 2 * GM_HEIGHT, numberGamates);
		return;
	}
	for (int y = 0; y < GM_HEIGHT; y++) {
		memcpy(both + y * 2 * GM_WIDTH, gamate.picture + y * GM_WIDTH, GM_WIDTH);
		memcpy(both + y * 2 * GM_WIDTH + GM_WIDTH, gamateTwo.picture + y * GM_WIDTH, GM_WIDTH);
	}
	showLcd(both, 2 * GM_WIDTH, GM_HEIGHT, numberGamates);
}

// The CreatiVision's options: its channels, and its region (which restarts it when changed in a game)
// The keyboard on the screen: the two controllers' keypads side by side, as they lie in the console. Their
// buttons are keys there: the first's Shift and Cnt'l, the second's - and right arrow.
#define K(label, row, x, width, input) { label, row, x, width, 0, input }
static const struct OskKey crvOskKeys[] = {
	K("1\n!", 0, 0, 4, CRV_KEY_1), K("2\n\"", 0, 4, 2, CRV_KEY_2), K("3\n#", 0, 6, 2, CRV_KEY_3), K("4\n$", 0, 8, 2, CRV_KEY_4),
	K("5\n%", 0, 10, 2, CRV_KEY_5), K("6\n&", 0, 12, 2, CRV_KEY_6), K("7\n'", 0, 14, 2, CRV_KEY_7), K("8\n(", 0, 16, 2, CRV_KEY_8),
	K("9\n)", 0, 18, 2, CRV_KEY_9), K("0\n@", 0, 20, 2, CRV_KEY_0), K(":\n*", 0, 22, 2, CRV_KEY_COLON), K("-\n=", 0, 24, 6, CRV_P2_BUTTON1),
	K("CTRL", 1, 0, 4, CRV_P1_BUTTON2), K("Q", 1, 4, 2, CRV_KEY_Q), K("W", 1, 6, 2, CRV_KEY_W), K("E", 1, 8, 2, CRV_KEY_E),
	K("R", 1, 10, 2, CRV_KEY_R), K("T", 1, 12, 2, CRV_KEY_T), K("Y", 1, 14, 2, CRV_KEY_Y), K("U", 1, 16, 2, CRV_KEY_U),
	K("I", 1, 18, 2, CRV_KEY_I), K("O", 1, 20, 2, CRV_KEY_O), K("P", 1, 22, 2, CRV_KEY_P), K("RET'N", 1, 24, 6, CRV_KEY_RETURN),
	K("{", 2, 0, 4, CRV_KEY_LEFT), K("A", 2, 4, 2, CRV_KEY_A), K("S", 2, 6, 2, CRV_KEY_S), K("D", 2, 8, 2, CRV_KEY_D),
	K("F", 2, 10, 2, CRV_KEY_F), K("G", 2, 12, 2, CRV_KEY_G), K("H", 2, 14, 2, CRV_KEY_H), K("J", 2, 16, 2, CRV_KEY_J),
	K("K", 2, 18, 2, CRV_KEY_K), K("L", 2, 20, 2, CRV_KEY_L), K(";\n+", 2, 22, 2, CRV_KEY_SEMICOLON), K("}", 2, 24, 3, CRV_P2_BUTTON2),
	K("RST", 2, 27, 3, CRV_RESET),
	K("SHIFT\n\1", 3, 0, 4, CRV_P1_BUTTON1), K("Z", 3, 4, 2, CRV_KEY_Z), K("X", 3, 6, 2, CRV_KEY_X), K("C", 3, 8, 2, CRV_KEY_C),
	K("V", 3, 10, 2, CRV_KEY_V), K("B", 3, 12, 2, CRV_KEY_B), K("N", 3, 14, 2, CRV_KEY_N), K("M", 3, 16, 2, CRV_KEY_M),
	K(",\n<", 3, 18, 2, CRV_KEY_COMMA), K(".\n>", 3, 20, 2, CRV_KEY_PERIOD), K("/\n?", 3, 22, 2, CRV_KEY_SLASH), K("SPACE", 3, 24, 6, CRV_KEY_SPACE),
};
#undef K
static const struct OskPage crvOskPage = { "KEYBOARD", crvOskKeys, sizeof(crvOskKeys) / sizeof(*crvOskKeys), "{", "RET'N" };

static void crvDraw(unsigned width, unsigned height) {
	for (unsigned i = 0; i < width * height; i++) {
		video[i] = crvColors[creativision.picture[i]];
	}
}
static bool crvHeld[CRV_INPUTS];

static void crvPressOsk(const struct OskKey* key) {
	crvHeld[key->code] = true;
}

static void readCreativisionOptions(bool loading) {
	bool const had = oskHas();
	static const struct OskPage* const pages[] = { &crvOskPage };
	oskUse(pages, optionIs(environ_cb, "arq_mos_crv_osk", "disabled") ? 0 : 1);
	oskSquarePixels(true);
	oskReadOptions(environ_cb);
	if (!loading && oskHas() != had) {
		giveDescriptors();
	}
	static const char* const channels[4] = { "crv_tone1", "crv_tone2", "crv_tone3", "crv_noise" };
	uint8_t mask = 0;
	for (int i = 0; i < 4; i++) {
		mask |= muted(channels[i]) ? (uint8_t) (1u << i) : 0;
	}
	creativision.muted = mask;
	creativision.mameSound = optionIs(environ_cb, "arq_mos_crv_clicks", "enabled");
	bool const ntsc = optionIs(environ_cb, "arq_mos_crv_region", "ntsc");
	if (loading) {
		crvNtsc = ntsc;
	} else if (ntsc != crvNtsc) {
		crvNtsc = ntsc;
		creativision.pal = !ntsc;
		crvReset(&creativision);
		struct retro_system_av_info av;
		retro_get_system_av_info(&av);
		environ_cb(RETRO_ENVIRONMENT_SET_SYSTEM_AV_INFO, &av);
	}
}

// The CreatiVision's keyboard from the frontend's (MAME's keys for its colon and semicolon: [ and ])
static const struct { unsigned key; int input; } crvKeyboard[] = {
	{ RETROK_1, CRV_KEY_1 }, { RETROK_2, CRV_KEY_2 }, { RETROK_3, CRV_KEY_3 }, { RETROK_4, CRV_KEY_4 },
	{ RETROK_5, CRV_KEY_5 }, { RETROK_6, CRV_KEY_6 }, { RETROK_7, CRV_KEY_7 }, { RETROK_8, CRV_KEY_8 },
	{ RETROK_9, CRV_KEY_9 }, { RETROK_0, CRV_KEY_0 },
	{ RETROK_a, CRV_KEY_A }, { RETROK_b, CRV_KEY_B }, { RETROK_c, CRV_KEY_C }, { RETROK_d, CRV_KEY_D },
	{ RETROK_e, CRV_KEY_E }, { RETROK_f, CRV_KEY_F }, { RETROK_g, CRV_KEY_G }, { RETROK_h, CRV_KEY_H },
	{ RETROK_i, CRV_KEY_I }, { RETROK_j, CRV_KEY_J }, { RETROK_k, CRV_KEY_K }, { RETROK_l, CRV_KEY_L },
	{ RETROK_m, CRV_KEY_M }, { RETROK_n, CRV_KEY_N }, { RETROK_o, CRV_KEY_O }, { RETROK_p, CRV_KEY_P },
	{ RETROK_q, CRV_KEY_Q }, { RETROK_r, CRV_KEY_R }, { RETROK_s, CRV_KEY_S }, { RETROK_t, CRV_KEY_T },
	{ RETROK_u, CRV_KEY_U }, { RETROK_v, CRV_KEY_V }, { RETROK_w, CRV_KEY_W }, { RETROK_x, CRV_KEY_X },
	{ RETROK_y, CRV_KEY_Y }, { RETROK_z, CRV_KEY_Z },
	{ RETROK_BACKSPACE, CRV_KEY_LEFT }, { RETROK_LEFT, CRV_KEY_LEFT }, { RETROK_SPACE, CRV_KEY_SPACE },
	{ RETROK_RETURN, CRV_KEY_RETURN }, { RETROK_LEFTBRACKET, CRV_KEY_COLON }, { RETROK_RIGHTBRACKET, CRV_KEY_SEMICOLON },
	{ RETROK_SEMICOLON, CRV_KEY_SEMICOLON }, { RETROK_COMMA, CRV_KEY_COMMA }, { RETROK_PERIOD, CRV_KEY_PERIOD },
	{ RETROK_SLASH, CRV_KEY_SLASH },
	{ RETROK_LSHIFT, CRV_P1_BUTTON1 }, { RETROK_RSHIFT, CRV_P1_BUTTON1 }, { RETROK_LCTRL, CRV_P1_BUTTON2 },
	{ RETROK_RCTRL, CRV_P1_BUTTON2 }, { RETROK_TAB, CRV_P2_BUTTON2 }, { RETROK_MINUS, CRV_P2_BUTTON1 },
};

// The keyboard's keys as its callback last gave them. A key plays only while the callback has it down
// and it's held, so where a frontend has the keyboard play the buttons instead (the app's Buttons, not
// its Typing), its keys don't also press the console's. In netplay the callback only has this device's
// keys, so there each player's count as input_state has them, the same on every device.
static bool crvKeyDown[RETROK_LAST];
static bool crvKeyCallback;

static void crvKeyEvent(bool down, unsigned keycode, uint32_t character, uint16_t modifiers) {
	(void) character;
	(void) modifiers;
	if (keycode < RETROK_LAST) {
		crvKeyDown[keycode] = down;
	}
}

// The keyboard's keys that are for typing, asked for as input_state_cb is
static int16_t typedState(unsigned port, unsigned device, unsigned index, unsigned id) {
	if (!input_state_cb(port, device, index, id)) {
		crvKeyDown[id < RETROK_LAST ? id : 0] = false;
		return 0;
	}
	return !crvKeyCallback || netplaySeen || (id < RETROK_LAST && crvKeyDown[id]);
}

static void askForKeyboard(void) {
	memset(crvKeyDown, 0, sizeof(crvKeyDown));
	struct retro_keyboard_callback keyboard = { crvKeyEvent };
	crvKeyCallback = environ_cb(RETRO_ENVIRONMENT_SET_KEYBOARD_CALLBACK, &keyboard);
}

static void runComputer(void) {
	input_poll_cb();
	readFastForward();
	bool updated = false;
	if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE, &updated) && updated) {
		if (bbccLoaded()) {
			bbccReadOptions();
		} else {
			a2cReadOptions();
		}
	}
	handheldCheatsApply();
	(bbccLoaded() ? bbccRun : a2cRun)(video_cb, audio_batch_cb, input_state_cb, typedState);
}

// A CreatiVision frame: each pad its joystick and buttons (B button 1, A button 2), Start, Select, L and
// R the keys most games ask for, L3 the console's Reset key; the keyboard's
// keys; and the keyboard on the screen, which R3 opens.
static void runCreativision(void) {
	input_poll_cb();
	turboFrame = ++creativision.m.turboFrames;
	readFastForward();
	bool updated = false;
	if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE, &updated) && updated) {
		readInputOptions();
		readCreativisionOptions(false);
	}
	bool* const held = crvHeld;
	memset(crvHeld, 0, sizeof(crvHeld));
	if (oskHas()) {
		oskUpdate(oskButtons(input_state_cb, 0, input_state_cb(0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_R3) != 0));
		oskForEachDown(crvPressOsk);
	}
	bool const taken = oskTakesPad();
	for (unsigned port = taken ? 1 : 0; port < 2; port++) {
		uint8_t const pad = readPad(port);
		int const base = port ? CRV_P2_UP : CRV_P1_UP;
		held[base] |= (pad & 0x10) != 0;
		held[base + 1] |= (pad & 0x20) != 0;
		held[base + 2] |= (pad & 0x40) != 0;
		held[base + 3] |= (pad & 0x80) != 0;
		held[base + 4] |= (pad & 0x02) != 0;
		held[base + 5] |= (pad & 0x01) != 0;
		held[CRV_KEY_SPACE] |= (pad & 0x04) != 0;
		held[CRV_KEY_RETURN] |= (pad & 0x08) != 0;
		held[CRV_KEY_1] |= input_state_cb(port, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_L) != 0;
		held[CRV_KEY_2] |= input_state_cb(port, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_R) != 0;
	}
	for (size_t i = 0; i < sizeof(crvKeyboard) / sizeof(*crvKeyboard); i++) {
		unsigned const key = crvKeyboard[i].key;
		if (!input_state_cb(0, RETRO_DEVICE_KEYBOARD, 0, key)) {
			crvKeyDown[key] = false;
		} else if (crvKeyDown[key] || !crvKeyCallback || netplaySeen) {
			held[crvKeyboard[i].input] = true;
		}
	}
	held[CRV_RESET] |= (!taken && input_state_cb(0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_L3) != 0) ||
		input_state_cb(0, RETRO_DEVICE_KEYBOARD, 0, RETROK_F10) != 0;
	handheldCheatsApply();
	crvRunFrame(&creativision, held);
	if (creativision.soundFrames) {
		audio_batch_cb(creativision.sound, (size_t) creativision.soundFrames);
	}
	int av = RETRO_AV_ENABLE_VIDEO;
	bool dupe = false;
	if (environ_cb(RETRO_ENVIRONMENT_GET_AUDIO_VIDEO_ENABLE, &av) && !(av & RETRO_AV_ENABLE_VIDEO) &&
		environ_cb(RETRO_ENVIRONMENT_GET_CAN_DUPE, &dupe) && dupe) {
		video_cb(NULL, CRV_WIDTH, CRV_HEIGHT, CRV_WIDTH * sizeof(uint16_t));
		return;
	}
	crvDraw(CRV_WIDTH, CRV_HEIGHT);
	oskDrawBeside(video, CRV_WIDTH, CRV_HEIGHT, crvTypedLine(&creativision), crvDraw);
	video_cb(video, CRV_WIDTH, CRV_HEIGHT, CRV_WIDTH * sizeof(uint16_t));
}

void retro_run(void) {
	if (a2cLoaded() || bbccLoaded()) {
		runComputer();
		return;
	}
	if (crvLoaded) {
		runCreativision();
		return;
	}
	if (svLoaded) {
		runSupervision();
	} else if (gkLoaded) {
		runGameKing();
	} else if (gmLoaded) {
		runGamate();
	}
}

// A game in a .zip or .7z that a frontend hands over whole: the first file in it with a game's
// extension, at its top level if one is there (a MAME set's own, not a clone's). Read with RetroArch's
// own archive code, as arqGBA does.
static uint8_t* unpacked;
// The archive the game came from and its name there ("" for a game in no archive): a CreatiVision
// cartridge dumped as several chips is put together from the archive's other files
static char archivePath[4096], archiveInner[1024];

static uint8_t* readFile(const char* path, size_t* size) {
	FILE* f = path ? fopen(path, "rb") : NULL;
	if (!f) {
		return NULL;
	}
	fseek(f, 0, SEEK_END);
	long length = ftell(f);
	fseek(f, 0, SEEK_SET);
	uint8_t* data = length > 0 ? malloc((size_t) length) : NULL;
	if (data && fread(data, 1, (size_t) length, f) != (size_t) length) {
		free(data);
		data = NULL;
	}
	fclose(f);
	*size = (size_t) length;
	return data;
}

// One file from an archive
static void* archiveRead(const char* archive, const char* name, size_t* size) {
	char inner[4096];
	int const written = snprintf(inner, sizeof(inner), "%s#%.*s", archive, (int) (sizeof(inner) / 2), name);
	if (written < 0 || (size_t) written >= sizeof(inner)) {
		return NULL;
	}
	void* data = NULL;
	int64_t length = 0;
	if (!file_archive_compressed_read(inner, &data, NULL, &length) || length <= 0) {
		free(data);
		return NULL;
	}
	*size = (size_t) length;
	return data;
}

// The game's file name inside the archive becomes the content's name, which says what it is
static bool unpackArchive(const char* path, const uint8_t** data, size_t* size) {
	struct string_list* games = file_archive_get_file_list(path, "sv|ws|bin|rom|gk|gk3");
	if (games && games->size) {
		size_t chosen = 0;
		for (size_t i = games->size; i-- > 0;) {
			if (!strchr(games->elems[i].data, '/')) {
				chosen = i;
			}
		}
		const char* name = games->elems[chosen].data;
		unpacked = archiveRead(path, name, size);
		const char* slash = strrchr(name, '/');
		snprintf(contentName, sizeof(contentName), "%.*s", (int) sizeof(contentName) - 1, slash ? slash + 1 : name);
		snprintf(archivePath, sizeof(archivePath), "%s", path);
		snprintf(archiveInner, sizeof(archiveInner), "%s", name);
	}
	string_list_free(games);
	*data = unpacked;
	return unpacked != NULL;
}

static bool unpack(const struct retro_game_info* game, const uint8_t** data, size_t* size) {
	archivePath[0] = archiveInner[0] = '\0';
	if (game->path && path_is_compressed_file(game->path)) {
		return unpackArchive(game->path, data, size);
	}
	// RetroArch names a file it unpacked from an archive "archive#name"
	const char* hash = game->path ? strchr(game->path, '#') : NULL;
	if (hash && (size_t) (hash - game->path) < sizeof(archivePath)) {
		snprintf(archivePath, sizeof(archivePath), "%.*s", (int) (hash - game->path), game->path);
		if (path_is_compressed_file(archivePath)) {
			snprintf(archiveInner, sizeof(archiveInner), "%s", hash + 1);
		} else {
			archivePath[0] = '\0';
		}
	}
	*data = game->data;
	*size = game->size;
	if (!game->data) {
		unpacked = readFile(game->path, size);
		*data = unpacked;
	}
	return *data != NULL;
}

// The Gamate's BIOS (4 KiB) from the system folder: either of its two versions, by MAME's names (loose
// or in its gamate.zip) or No-Intro's (loose or each in its own zip); NULL without it
static uint8_t* gamateBios(void) {
	const char* system = NULL;
	if (!environ_cb(RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY, &system) || !system) {
		return NULL;
	}
	// Each file, and the archive it may be in
	static const char* const places[][2] = {
		{ "gamate_bios_umc.bin", "gamate.zip" },
		{ "gamate_bios_bit.bin", "gamate.zip" },
		{ "[BIOS] Gamate (World).bin", "[BIOS] Gamate (World).zip" },
		{ "[BIOS] Gamate (World) (Rev 1).bin", "[BIOS] Gamate (World) (Rev 1).zip" },
		{ "gamate_bios_swk.bin", "gamate.zip" },
	};
	char path[4096];
	for (size_t i = 0; i < sizeof(places) / sizeof(*places); i++) {
		size_t size = 0;
		snprintf(path, sizeof(path), "%s/%s", system, places[i][0]);
		uint8_t* data = path_is_valid(path) ? readFile(path, &size) : NULL;
		if (!data || size != GM_BIOS_SIZE) {
			free(data);
			snprintf(path, sizeof(path), "%s/%s", system, places[i][1]);
			data = path_is_valid(path) ? archiveRead(path, places[i][0], &size) : NULL;
		}
		if (data && size == GM_BIOS_SIZE) {
			return data;
		}
		free(data);
	}
	return NULL;
}

// The CreatiVision's BIOS (2 KiB) from the system folder, by MAME's names: its own (loose or in
// crvision.zip), or the FunVision's (loose, in fnvision.zip or in a merged crvision.zip); or by
// No-Intro's (loose or each in its own zip). NULL without it.
static uint8_t* crvBios(void) {
	const char* system = NULL;
	if (!environ_cb(RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY, &system) || !system) {
		return NULL;
	}
	// Each file loose, and the archive it may be in with its name there
	static const char* const places[][3] = {
		{ "crvision.u20", "crvision.zip", "crvision.u20" },
		{ "[BIOS] CreatiVision - Dick Smith Wizzard (Europe, Asia).rom", "[BIOS] CreatiVision - Dick Smith Wizzard (Europe, Asia).zip",
			"[BIOS] CreatiVision - Dick Smith Wizzard (Europe, Asia).rom" },
		{ "funboot.rom", "fnvision.zip", "funboot.rom" },
		{ NULL, "crvision.zip", "fnvision/funboot.rom" },
		{ "[BIOS] Rameses - Funvision - VZ 2000 (Europe, Asia).rom", "[BIOS] Rameses - Funvision - VZ 2000 (Europe, Asia).zip",
			"[BIOS] Rameses - Funvision - VZ 2000 (Europe, Asia).rom" },
	};
	char path[4096];
	for (size_t i = 0; i < sizeof(places) / sizeof(*places); i++) {
		size_t size = 0;
		uint8_t* data = NULL;
		if (places[i][0]) {
			snprintf(path, sizeof(path), "%s/%s", system, places[i][0]);
			data = path_is_valid(path) ? readFile(path, &size) : NULL;
		}
		if (!data || size != CRV_BIOS_SIZE) {
			free(data);
			snprintf(path, sizeof(path), "%s/%s", system, places[i][1]);
			data = path_is_valid(path) ? archiveRead(path, places[i][2], &size) : NULL;
		}
		if (data && size == CRV_BIOS_SIZE) {
			return data;
		}
		free(data);
	}
	return NULL;
}

// A Gamate cartridge has its header's "COPYRIGHT BIT CORPORATION" at byte 5; a CreatiVision one doesn't
static bool gamateHeader(const uint8_t* data, size_t size) {
	return size >= 30 && !memcmp(data + 5, "COPYRIGHT BIT CORPORATION", 25);
}

// Whether a file is a chip of a CreatiVision cartridge dumped as several
static bool crvChipKnown(uint32_t crc) {
	for (size_t i = 0; i < crvChipCount; i++) {
		if (crvChipList[i].crc == crc) {
			return true;
		}
	}
	return false;
}

// The CreatiVision cartridge a file holds: the file itself when it's a whole one; or, when it's a chip
// of a cartridge dumped as several, that cartridge put together from the archive it came from, with the
// chips in its own folder there preferred (a MAME set's clone has its own, its parent's at the top).
// NULL if it can't be.
static uint8_t* crvCartridge(const uint8_t* data, size_t size, size_t* cartSize) {
	uint32_t const crc = (uint32_t) crc32(0, data, (uInt) size);
	if (!crvChipKnown(crc)) {
		if (!crvIsCartSize(size)) {
			return NULL;
		}
		uint8_t* cart = malloc(size);
		if (cart) {
			memcpy(cart, data, size);
			*cartSize = size;
		}
		return cart;
	}
	if (!archivePath[0]) {
		return NULL;
	}
	// Every file in the archive with its CRC, and whether it's in the game's folder
	enum { MOST = 64 };
	struct { uint32_t crc; bool here; uint8_t* data; size_t size; } files[MOST];
	int count = 0;
	const char* slash = strrchr(archiveInner, '/');
	size_t const folder = slash ? (size_t) (slash - archiveInner + 1) : 0;
	struct string_list* list = file_archive_get_file_list(archivePath, NULL);
	for (size_t i = 0; list && i < list->size && count < MOST; i++) {
		const char* name = list->elems[i].data;
		size_t fileSize = 0;
		uint8_t* file = archiveRead(archivePath, name, &fileSize);
		if (!file || fileSize > CRV_ROM_MAX) {
			free(file);
			continue;
		}
		const char* nameSlash = strrchr(name, '/');
		size_t const nameFolder = nameSlash ? (size_t) (nameSlash - name + 1) : 0;
		files[count].crc = (uint32_t) crc32(0, file, (uInt) fileSize);
		files[count].here = nameFolder == folder && !strncmp(name, archiveInner, folder);
		files[count].data = file;
		files[count].size = fileSize;
		count++;
	}
	string_list_free(list);
	// The cartridge with this chip whose chips are all there, the most of them from the game's folder
	size_t best = crvChipCount;
	int bestHere = -1;
	for (size_t first = 0; first < crvChipCount; first += crvChipList[first].count) {
		size_t const chips = crvChipList[first].count;
		bool has = false, all = true;
		int here = 0;
		for (size_t c = first; c < first + chips; c++) {
			has |= crvChipList[c].crc == crc;
			int found = -1;
			for (int f = 0; f < count; f++) {
				if (files[f].crc == crvChipList[c].crc && files[f].size == crvChipList[c].size && (found < 0 || files[f].here)) {
					found = f;
				}
			}
			all &= found >= 0;
			here += found >= 0 && files[found].here;
		}
		if (has && all && here > bestHere) {
			best = first;
			bestHere = here;
		}
	}
	uint8_t* cart = NULL;
	if (best < crvChipCount && (cart = malloc(crvChipList[best].cartSize))) {
		memset(cart, 0xFF, crvChipList[best].cartSize);
		for (size_t c = best; c < best + crvChipList[best].count; c++) {
			for (int f = 0; f < count; f++) {
				if (files[f].crc == crvChipList[c].crc && files[f].size == crvChipList[c].size) {
					memcpy(cart + crvChipList[c].offset, files[f].data, crvChipList[c].size);
					break;
				}
			}
		}
		*cartSize = crvChipList[best].cartSize;
	}
	for (int f = 0; f < count; f++) {
		free(files[f].data);
	}
	return cart;
}

// The CreatiVision's RAM for achievements and cheats, at $0000 and its mirrors to $0FFF
static void setCreativisionMemoryMaps(void) {
	static struct retro_memory_descriptor descriptors[1];
	static struct retro_memory_map map = { descriptors, 1 };
	descriptors[0] = (struct retro_memory_descriptor) { RETRO_MEMDESC_SYSTEM_RAM, creativision.m.ram, 0, 0x0000, 0xF000, 0x0C00, sizeof(creativision.m.ram), NULL };
	environ_cb(RETRO_ENVIRONMENT_SET_MEMORY_MAPS, &map);
}

static int byName(const void* a, const void* b) {
	return strcmp(((const struct string_list_elem*) a)->data, ((const struct string_list_elem*) b)->data);
}

// An Acorn cartridge: this ROM, with an archive's others
static bool loadAcornRoms(const char* path, const uint8_t* data, size_t size) {
	const uint8_t* roms[BBCC_ROMS_MOST + 1] = { data };
	uint8_t* read[BBCC_ROMS_MOST + 1] = { NULL };
	size_t sizes[BBCC_ROMS_MOST + 1] = { size };
	unsigned count = 1;
	struct string_list* const list = archivePath[0] ? file_archive_get_file_list(archivePath, "rom") : NULL;
	if (list && list->size > 1) {
		qsort(list->elems, list->size, sizeof(*list->elems), byName);
		count = 0;
		for (size_t i = 0; i < list->size && count <= BBCC_ROMS_MOST; i++) {
			read[count] = archiveRead(archivePath, list->elems[i].data, &sizes[count]);
			roms[count] = read[count];
			count += read[count] && bbccIsRom(read[count], sizes[count]);
		}
	}
	string_list_free(list);
	bool const good = count && bbccLoadRoms(environ_cb, path, roms, sizes, count);
	for (unsigned i = 0; i <= BBCC_ROMS_MOST; i++) {
		free(read[i]);
	}
	if (good) {
		askForKeyboard();
		showOptions();
	}
	return good;
}

static bool loadCreativision(const uint8_t* data, size_t size) {
	uint8_t* bios = crvBios();
	if (!bios) {
		struct retro_message message = { "arqMOS: the CreatiVision needs its BIOS in the system folder: crvision.u20, crvision.zip "
			"or [BIOS] CreatiVision - Dick Smith Wizzard (Europe, Asia).rom", 480 };
		environ_cb(RETRO_ENVIRONMENT_SET_MESSAGE, &message);
		return false;
	}
	size_t cartSize = 0;
	uint8_t* cart = crvCartridge(data, size, &cartSize);
	if (!cart) {
		free(bios);
		struct retro_message message = { "arqMOS: this CreatiVision cartridge is incomplete: load the .zip with all of its chips", 480 };
		environ_cb(RETRO_ENVIRONMENT_SET_MESSAGE, &message);
		return false;
	}
	crvNtsc = optionIs(environ_cb, "arq_mos_crv_region", "ntsc");
	bool const ok = crvLoad(&creativision, bios, cart, cartSize, !crvNtsc);
	free(bios);
	free(cart);
	if (!ok) {
		struct retro_message message = { "arqMOS: this CreatiVision game couldn't be loaded", 360 };
		environ_cb(RETRO_ENVIRONMENT_SET_MESSAGE, &message);
		return false;
	}
	readCreativisionOptions(true);
	for (unsigned i = 0; i < 16; i++) {
		uint32_t const color = crvColor(i);
		crvColors[i] = (uint16_t) ((color >> 8 & 0xF800) | (color >> 5 & 0x07E0) | (color >> 3 & 0x001F));
	}
	crvLoaded = true;
	// The keyboard is the console's: the app starts in its Typing with it, as for any computer's keyboard
	askForKeyboard();
	setCreativisionMemoryMaps();
	readInputOptions();
	giveDescriptors();
	showOptions();
	return true;
}

static bool loadSupervision(const uint8_t* data, size_t size) {
	if (!svLoad(&supervision, data, size)) {
		struct retro_message message = { "arqMOS: this Supervision game couldn't be loaded", 360 };
		environ_cb(RETRO_ENVIRONMENT_SET_MESSAGE, &message);
		return false;
	}
	svLoaded = true;
	svLevelsSet = false;
	svGameChosen = 0;
	if (supervision.games > 1) {
		svListGames();
	}
	setSupervisionMemoryMaps();
	readInputOptions();
	readSupervisionOptions();
	showOptions();
	return true;
}

static bool loadGamate(const uint8_t* data, size_t size) {
	uint8_t* bios = gamateBios();
	if (!bios) {
		struct retro_message message = { "arqMOS: the Gamate needs its BIOS in the system folder: gamate_bios_umc.bin, "
			"gamate_bios_bit.bin, gamate_bios_swk.bin, gamate.zip or [BIOS] Gamate (World).bin", 480 };
		environ_cb(RETRO_ENVIRONMENT_SET_MESSAGE, &message);
		return false;
	}
	// The second Gamate switched on 65536 cycles (1.8 frames) after the first: half the BIOS's
	// 8-tick wait, which a game's link handshake can have to fall within either way
	gamateTwo.switchedOnLater = 65536;
	bool const ok = gmLoad(&gamate, bios, data, size) && gmLoad(&gamateTwo, bios, data, size);
	free(bios);
	if (!ok) {
		struct retro_message message = { "arqMOS: this Gamate game couldn't be loaded", 360 };
		environ_cb(RETRO_ENVIRONMENT_SET_MESSAGE, &message);
		return false;
	}
	gmLoaded = true;
	setGamateMemoryMaps();
	svLevelsSet = false;
	gmLinked = false;
	gmClientUnknown = false;
	gmScreenOption = -1;
	gmControllerFocus = 0;
	gmSessionTag = 0;
	gmJoined = false;
	readGamateLink(true);
	gamateNetplay(optionIs(environ_cb, "arq_mos_gm_link", "separate"), !optionIs(environ_cb, "arq_mos_gm_link_timing", "standard"));
	readInputOptions();
	readSupervisionOptions();
	showOptions();
	return true;
}

// The GameKings' BIOSes, by MAME's names
enum { GK_BIOS_CRC = 0x5a1ade3d, GK3_BIOS_CRC = 0x1dc43bd5 };

// A GameKing cartridge, or a BIOS by itself for the games built into it (console 1 or 3)
static bool loadGameKing(const uint8_t* data, size_t size, int console, bool alone) {
	bool const three = console == 3 || (!alone && optionIs(environ_cb, "arq_mos_gk_model", "gameking3"));
	static const char* const sets[2][2] = { { "gameking.zip", NULL }, { "gamekin3.zip", NULL } };
	uint8_t* bios = malloc(GK_BIOS_SIZE);
	if (!bios) {
		return false;
	}
	if (alone) {
		memcpy(bios, data, GK_BIOS_SIZE);
	} else if (!romsRead(environ_cb, sets[three], three ? "gm220.bin" : "gm218.bin", three ? GK3_BIOS_CRC : GK_BIOS_CRC, bios, GK_BIOS_SIZE)) {
		free(bios);
		struct retro_message message = { three ? "arqMOS: the GameKing 3 needs its BIOS in the system folder: gamekin3.zip or gm220.bin"
			: "arqMOS: the GameKing needs its BIOS in the system folder: gameking.zip or gm218.bin", 480 };
		environ_cb(RETRO_ENVIRONMENT_SET_MESSAGE, &message);
		return false;
	}
	bool const ok = gkLoad(&gameKing, three, bios, data, alone ? 0 : size);
	free(bios);
	if (!ok) {
		struct retro_message message = { "arqMOS: this GameKing game couldn't be loaded", 360 };
		environ_cb(RETRO_ENVIRONMENT_SET_MESSAGE, &message);
		return false;
	}
	gkLoaded = true;
	svLevelsSet = false;
	readInputOptions();
	readSupervisionOptions();
	showOptions();
	return true;
}

bool retro_load_game(const struct retro_game_info* game) {
	netplaySeen = false;
	svLoaded = false;
	gmLoaded = false;
	gkLoaded = false;
	crvLoaded = false;
	oskUse(NULL, 0);
	handheldCheatCount = 0;
	if (!game || (!game->data && !game->path)) {
		return false;
	}
	const char* contentPath = game->path ? game->path : "";
	snprintf(contentName, sizeof(contentName), "%s", strrchr(contentPath, '/') ? strrchr(contentPath, '/') + 1 : contentPath);
	enum retro_pixel_format format = RETRO_PIXEL_FORMAT_RGB565;
	if (!environ_cb(RETRO_ENVIRONMENT_SET_PIXEL_FORMAT, &format)) {
		return false;
	}
	bool const bbcGame = bbccIsOurs(contentPath);
	if (bbcGame || a2cIsDisk(contentPath)) {
		if (!(bbcGame ? bbccLoad : a2cLoad)(environ_cb, game)) {
			return false;
		}
		askForKeyboard();
		showOptions();
		return true;
	}
	const uint8_t* data;
	size_t size;
	free(unpacked);
	unpacked = NULL;
	if (!unpack(game, &data, &size)) {
		struct retro_message message = { "arqMOS: no game in this .zip", 360 };
		environ_cb(RETRO_ENVIRONMENT_SET_MESSAGE, &message);
		return false;
	}
	giveDescriptors();
	// The console by the game's extension: .sv (or .ws, as MAME also takes) the Supervision; .bin the
	// Gamate's, as No-Intro and MAME's lists have them, when it has the Gamate's header, and otherwise a
	// CreatiVision's (a whole cartridge or one of its chips), as a .rom is that isn't Acorn's
	const char* dot = strrchr(contentName, '.');
	// A GameKing's cartridge says so in its header, whatever its extension; its BIOS plays the games built into it
	uint32_t const crc = size == GK_BIOS_SIZE ? (uint32_t) crc32(0, data, (uInt) size) : 0;
	bool const gkBios = crc == GK_BIOS_CRC || crc == GK3_BIOS_CRC;
	int const gk = gkBios ? (crc == GK3_BIOS_CRC ? 3 : 1) : gkCartridge(data, size);
	if (gk || (dot && (!strcasecmp(dot, ".gk") || !strcasecmp(dot, ".gk3")))) {
		return loadGameKing(data, size, gk ? gk : strcasecmp(dot, ".gk3") ? 1 : 3, gkBios);
	}
	if (dot && (!strcasecmp(dot, ".sv") || !strcasecmp(dot, ".ws"))) {
		return loadSupervision(data, size);
	}
	if (dot && !strcasecmp(dot, ".rom") && bbccIsRom(data, size)) {
		return loadAcornRoms(contentPath, data, size);
	}
	if (dot && !strcasecmp(dot, ".rom")) {
		return loadCreativision(data, size);
	}
	if (dot && !strcasecmp(dot, ".bin")) {
		if (!gamateHeader(data, size) && (crvIsCartSize(size) || crvChipKnown((uint32_t) crc32(0, data, (uInt) size)))) {
			return loadCreativision(data, size);
		}
		return loadGamate(data, size);
	}
	struct retro_message message = { "arqMOS: a Supervision game is a .sv or .ws, a Gamate, GameKing or CreatiVision game a .bin, an Apple II disk a .dsk, .nib or .woz, a BBC Micro disk, tape or ROM a .ssd, .dsd, .fsd, .uef or .rom", 360 };
	environ_cb(RETRO_ENVIRONMENT_SET_MESSAGE, &message);
	return false;
}

bool retro_load_game_special(unsigned type, const struct retro_game_info* info, size_t num) {
	(void) type;
	(void) info;
	(void) num;
	return false;
}

void retro_unload_game(void) {
	a2cUnload();
	bbccUnload();
	crvLoaded = false;
	oskUse(NULL, 0);
	if (gmLoaded) {
		gamateNetplay(false, false);
		gmUnload(&gamate);
		gmUnload(&gamateTwo);
		gmLoaded = false;
	}
	if (gkLoaded) {
		gkUnload(&gameKing);
		gkLoaded = false;
	}
	if (svLoaded) {
		svUnload(&supervision);
		svLoaded = false;
	}
	free(unpacked);
	unpacked = NULL;
	showOptions();
}

unsigned retro_get_region(void) {
	return crvLoaded && !crvNtsc ? RETRO_REGION_PAL : RETRO_REGION_NTSC;
}

// A Gamate's state is both Gamates', then this device's session tag
size_t retro_serialize_size(void) {
	if (bbccLoaded()) {
		return bbccStateSize();
	}
	if (a2cLoaded()) {
		return a2cStateSize();
	}
	if (crvLoaded) {
		return crvStateSize() + OSK_STATE_SIZE;
	}
	if (svLoaded) {
		return svStateSize();
	}
	if (gkLoaded) {
		return gkStateSize();
	}
	if (gmLoaded) {
		return 2 * gmStateSize() + sizeof(gmSessionTag);
	}
	return 0;
}

bool retro_serialize(void* data, size_t size) {
	checkNetplay();
	if (bbccLoaded()) {
		return size >= bbccStateSize() && bbccSave(data);
	}
	if (a2cLoaded()) {
		return size >= a2cStateSize() && a2cSave(data);
	}
	if (crvLoaded) {
		if (size < crvStateSize() + OSK_STATE_SIZE) {
			return false;
		}
		crvSave(&creativision, data);
		oskSave((uint8_t*) data + crvStateSize());
		return true;
	}
	if (svLoaded) {
		if (size < svStateSize()) {
			return false;
		}
		svSave(&supervision, data);
		return true;
	}
	if (gkLoaded) {
		if (size < gkStateSize()) {
			return false;
		}
		gkSave(&gameKing, data);
		return true;
	}
	if (gmLoaded) {
		if (size < 2 * gmStateSize() + sizeof(gmSessionTag)) {
			return false;
		}
		gamateTagSession();
		gmSave(&gamate, data);
		gmSave(&gamateTwo, (uint8_t*) data + gmStateSize());
		memcpy((uint8_t*) data + 2 * gmStateSize(), &gmSessionTag, sizeof(gmSessionTag));
		return true;
	}
	return false;
}

bool retro_unserialize(const void* data, size_t size) {
	checkNetplay();
	if (bbccLoaded()) {
		return bbccLoadState(data, size);
	}
	if (a2cLoaded()) {
		return a2cLoadState(data, size);
	}
	if (crvLoaded) {
		if (!crvLoadState(&creativision, data, size)) {
			return false;
		}
		// (A state of 1.2.1's or older has no on-screen keyboard: it's closed)
		oskLoad((const uint8_t*) data + crvStateSize(), size - crvStateSize());
		return true;
	}
	if (svLoaded) {
		return svLoadState(&supervision, data, size);
	}
	if (gkLoaded) {
		return gkLoadState(&gameKing, data, size);
	}
	if (gmLoaded) {
		if (size < 2 * gmStateSize() + sizeof(gmSessionTag) || !gmLoadState(&gamate, data, gmStateSize()) ||
			!gmLoadState(&gamateTwo, (const uint8_t*) data + gmStateSize(), gmStateSize())) {
			return false;
		}
		// A state of another device's session, loaded by netplay: this device joined it. One loaded by
		// hand in netplay keeps this device's own tag.
		uint32_t tag;
		memcpy(&tag, (const uint8_t*) data + 2 * gmStateSize(), sizeof(tag));
		int context = RETRO_SAVESTATE_CONTEXT_NORMAL;
		bool const byNetplay = environ_cb(RETRO_ENVIRONMENT_GET_SAVESTATE_CONTEXT, &context) && context == RETRO_SAVESTATE_CONTEXT_ROLLBACK_NETPLAY;
		if (!netplaySeen || byNetplay) {
			gamateTagSession();
			gmJoined |= netplaySeen && tag != gmSessionTag;
			gmSessionTag = tag;
		}
		return true;
	}
	return false;
}

// A code's writes, each "AAAA:VV" (or with a space or =, or "AAAAVV" alone), several joined by +; false
// if one isn't understood or there's no room
static bool handheldCheatAdd(const char* code) {
	while (*code) {
		char* end;
		unsigned long address = strtoul(code, &end, 16), value;
		if (end - code == 6 && address <= 0xffffff) {
			value = address & 0xff;
			address >>= 8;
		} else if (end - code >= 1 && end - code <= 4 && (*end == ':' || *end == ' ' || *end == '=')) {
			const char* digits = end + 1;
			value = strtoul(digits, &end, 16);
			if (end == digits || end - digits > 2) {
				return false;
			}
		} else {
			return false;
		}
		if (address > 0xffff || handheldCheatCount == HANDHELD_CHEATS) {
			return false;
		}
		handheldCheats[handheldCheatCount].address = (uint16_t) address;
		handheldCheats[handheldCheatCount++].value = (uint8_t) value;
		while (*end == ' ' || *end == '+') {
			end++;
		}
		code = end;
	}
	return true;
}

// Before a frame: the cheats into RAM, the only memory they can change
static void handheldCheatsApply(void) {
	for (int i = 0; i < handheldCheatCount; i++) {
		uint16_t const a = handheldCheats[i].address;
		if (bbccLoaded()) {
			if (a < BBCC_RAM_SIZE) {
				bbccRam()[a] = handheldCheats[i].value;
			}
		} else if (a2cLoaded()) {
			if (a < 0xC000) {
				a2cRam()[a] = handheldCheats[i].value;
			}
		} else if (crvLoaded) {
			if (a < 0x1000) {
				creativision.m.ram[a & 0x3ff] = handheldCheats[i].value;
			}
		} else if (gkLoaded) {
			// (Its RAM is from $80, after the registers)
			if (a >= 0x80 && a - 0x80u < sizeof(gameKing.m.ram)) {
				gameKing.m.ram[a - 0x80] = handheldCheats[i].value;
			}
		} else if (a < 0x2000) {
			if (svLoaded) {
				supervision.m.ram[a] = handheldCheats[i].value;
			} else {
				gamate.m.ram[a & 0x3ff] = gamateTwo.m.ram[a & 0x3ff] = handheldCheats[i].value;
			}
		}
	}
}

void retro_cheat_reset(void) {
	handheldCheatCount = 0;
}

void retro_cheat_set(unsigned index, bool enabled, const char* code) {
	(void) index;
	if (enabled && code && !handheldCheatAdd(code)) {
		struct retro_message message = { "arqMOS: a cheat code wasn't understood (AAAA:VV writes VV to RAM at AAAA)", 240 };
		environ_cb(RETRO_ENVIRONMENT_SET_MESSAGE, &message);
	}
}

void* retro_get_memory_data(unsigned id) {
	if (bbccLoaded()) {
		return id == RETRO_MEMORY_SYSTEM_RAM ? bbccRam() : id == RETRO_MEMORY_SAVE_RAM ? bbccBattery() : NULL;
	}
	if (a2cLoaded()) {
		return id == RETRO_MEMORY_SYSTEM_RAM ? a2cRam() : id == RETRO_MEMORY_SAVE_RAM ? a2cBattery() : NULL;
	}
	if (crvLoaded) {
		return id == RETRO_MEMORY_SYSTEM_RAM ? creativision.m.ram : id == RETRO_MEMORY_VIDEO_RAM ? creativision.m.vdp.vram : NULL;
	}
	if (svLoaded) {
		return id == RETRO_MEMORY_SYSTEM_RAM ? supervision.m.ram : id == RETRO_MEMORY_VIDEO_RAM ? supervision.m.vram : NULL;
	}
	if (gkLoaded) {
		return id == RETRO_MEMORY_SYSTEM_RAM ? gameKing.m.ram : NULL;
	}
	if (gmLoaded) {
		return id == RETRO_MEMORY_SYSTEM_RAM ? gamate.m.ram : id == RETRO_MEMORY_VIDEO_RAM ? gamate.m.vram : NULL;
	}
	return NULL;
}

size_t retro_get_memory_size(unsigned id) {
	if (bbccLoaded()) {
		return id == RETRO_MEMORY_SYSTEM_RAM ? BBCC_RAM_SIZE : id == RETRO_MEMORY_SAVE_RAM && bbccBattery() ? BBCC_BATTERY_SIZE : 0;
	}
	if (a2cLoaded()) {
		return id == RETRO_MEMORY_SYSTEM_RAM ? A2C_RAM_SIZE : id == RETRO_MEMORY_SAVE_RAM && a2cBattery() ? A2C_BATTERY_SIZE : 0;
	}
	if (crvLoaded) {
		return id == RETRO_MEMORY_SYSTEM_RAM ? sizeof(creativision.m.ram) : id == RETRO_MEMORY_VIDEO_RAM ? sizeof(creativision.m.vdp.vram) : 0;
	}
	if (svLoaded) {
		return id == RETRO_MEMORY_SYSTEM_RAM ? sizeof(supervision.m.ram) : id == RETRO_MEMORY_VIDEO_RAM ? sizeof(supervision.m.vram) : 0;
	}
	if (gkLoaded) {
		return id == RETRO_MEMORY_SYSTEM_RAM ? sizeof(gameKing.m.ram) : 0;
	}
	if (gmLoaded) {
		return id == RETRO_MEMORY_SYSTEM_RAM ? sizeof(gamate.m.ram) : id == RETRO_MEMORY_VIDEO_RAM ? sizeof(gamate.m.vram) : 0;
	}
	return 0;
}
