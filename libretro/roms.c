/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "roms.h"

#include "files.h"

#include <file/archive_file.h>
#include <file/file_path.h>
#include <lists/string_list.h>

#include <zlib.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

static bool romIs(const uint8_t* data, size_t size, size_t wanted, uint32_t crc) {
	return data && size == wanted && (uint32_t) crc32(0, data, (uInt) size) == crc;
}

bool romsRead(retro_environment_t environ_cb, const char* const* sets, const char* name, uint32_t crc, uint8_t* out, size_t size) {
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
	static const char* const folders[] = { "", "mame/bios/" };
	for (size_t i = 0; sets[i / 2] && !good; i++) {
		char archive[4096], inner[4096 + 512];
		int const n = snprintf(archive, sizeof(archive), "%s/%s%s", system, folders[i & 1], sets[i / 2]);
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
