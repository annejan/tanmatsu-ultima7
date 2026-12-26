// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: MIT
//
// Only the types that Exult's audio/OggAudioSample.h names. There is no Ogg
// Vorbis in this port: port/u7_no_ogg.cc.

#pragma once

#include <stddef.h>

typedef long long ogg_int64_t;

typedef struct {
	int none;
} OggVorbis_File;

typedef struct {
	size_t (*read_func)(void*, size_t, size_t, void*);
	int (*seek_func)(void*, ogg_int64_t, int);
	int (*close_func)(void*);
	long (*tell_func)(void*);
} ov_callbacks;
