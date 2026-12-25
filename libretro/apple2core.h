/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef ARQ_MOS_APPLE2CORE_H
#define ARQ_MOS_APPLE2CORE_H

// The Apple II in the libretro core: its disks, ROMs, options, keyboard and pads. libretro.c calls these where
// it calls the consoles' own.

#include "libretro.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define A2C_DISKS "dsk|do|po|nib|woz|2mg"
enum { A2C_WIDTH = 560, A2C_HEIGHT = 384, A2C_MOST_WIDTH = 640, A2C_MOST_HEIGHT = 400 };

// Fills in the values of the options that pick keys, before the options go to the frontend
void a2cPrepareOptions(struct retro_core_option_v2_definition* definitions);
// Whether a path is a disk, a playlist of them, or an archive with one in it
bool a2cIsDisk(const char* path);
bool a2cLoad(retro_environment_t environment, const struct retro_game_info* game);
void a2cUnload(void);
bool a2cLoaded(void);
void a2cReset(void);
void a2cReadOptions(void);
void a2cDescriptors(void);
// A frame, after the input has been polled. typed is asked for the keyboard: a key only while it's for typing
void a2cRun(retro_video_refresh_t video, retro_audio_sample_batch_t audio, retro_input_state_t input, retro_input_state_t typed);
double a2cFps(void);
double a2cSoundRate(void);
size_t a2cStateSize(void);
bool a2cSave(void* out);
bool a2cLoadState(const void* in, size_t size);
// Main memory's 64 KiB and then the IIe's auxiliary 64 KiB
uint8_t* a2cRam(void);
// The IIGS's battery-backed settings, NULL for the others
uint8_t* a2cBattery(void);
enum { A2C_BATTERY_SIZE = 256 };
void a2cSize(unsigned* width, unsigned* height);
enum { A2C_RAM_SIZE = 0x20000 };

#endif
