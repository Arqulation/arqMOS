/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef ARQ_MOS_BBCCORE_H
#define ARQ_MOS_BBCCORE_H

// The BBC Micro in the libretro core: its disks, tapes, ROMs, options, keyboard and pads. libretro.c calls these where it
// calls the consoles' own, as it does the Apple II's (apple2core.h).

#include "libretro.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define BBCC_DISKS "ssd|dsd|fsd|adf|adm|adl|fdi"
#define BBCC_TAPES "uef"
enum { BBCC_RAM_SIZE = 0x8000 };

void bbccPrepareOptions(struct retro_core_option_v2_definition* definitions);
// Whether a path is a disk or a tape, or an archive with one in it. (A playlist's first says whose it is)
bool bbccIsOurs(const char* path);
bool bbccLoad(retro_environment_t environment, const struct retro_game_info* game);
// Whether a ROM is one for these machines' paged banks, by the header their OS looks for
bool bbccIsRom(const uint8_t* data, size_t size);
// A cartridge: its ROMs, first the one for the higher bank. path tells the machines apart
enum { BBCC_ROMS_MOST = 2 };
bool bbccLoadRoms(retro_environment_t environment, const char* path, const uint8_t* const* roms, const size_t* sizes, unsigned count);
void bbccUnload(void);
bool bbccLoaded(void);
void bbccReset(void);
void bbccReadOptions(void);
void bbccAvInfo(struct retro_system_av_info* info);
// A frame, after the input has been polled. typed is asked for the keyboard: a key only while it's for typing
void bbccRun(retro_video_refresh_t video, retro_audio_sample_batch_t audio, retro_input_state_t input, retro_input_state_t typed);
size_t bbccStateSize(void);
bool bbccSave(void* out);
bool bbccLoadState(const void* in, size_t size);
uint8_t* bbccRam(void);
// A Master's settings, or NULL
enum { BBCC_BATTERY_SIZE = 50 };
uint8_t* bbccBattery(void);

#endif
