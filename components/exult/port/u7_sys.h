// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-2.0-or-later
//
// What the port's engine-side files (u7_imagewin.cc, u7_files.cc,
// u7_script.cc) ask of the machine they run on. Plain C types only, so that
// the engine-side files need no ESP-IDF header. On the badge
// port/u7_picture.c and port/u7_tanmatsu.cpp have these functions; on the PC
// tools/host/pc_sys.cc has them.

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/// The size of the game's picture. The panel scales it by whole steps.
/// Returns false when it cannot be shown.
bool u7_picture_size(int w, int h);

/// Show the changed rectangle of an 8-bit picture. `rgb` is 256 times red,
/// green, blue; when `new_palette` is true the whole picture is stale.
void u7_picture_show(const uint8_t* bits, int pitch, const uint8_t* rgb, bool new_palette, int x, int y, int w, int h);

/// Write a line in the log.
void u7_log(const char* format, ...) __attribute__((format(printf, 1, 2)));

/// What the work so far has cost: milliseconds on the badge, millions of
/// instructions of the calling thread on the PC. Two runs of one script give
/// the rate between them.
double u7_cost(void);

/// How much of that one turn of the main loop may give to reading the map
/// ahead of the player (patches/4-map.patch).
#ifdef ESP_PLATFORM
#	define U7_AHEAD_COST 8.0    // ms
#else
#	define U7_AHEAD_COST 1.0    // million instructions
#endif

/// Heap in use by the engine, and the highest so far, in bytes; 0 if unknown.
/// `peak_reset` starts a new highest.
void u7_heap(size_t* used, size_t* peak, bool peak_reset);

/// 16 KB that the card's driver can read into directly.
void* u7_card_buffer(size_t size);

/// A block of memory that the game can do without; NULL if too little would
/// be left for the game.
void* u7_spare_memory(size_t size);

/// Is there so little memory that the block above should be given back?
bool u7_memory_low(void);

/// Run this once beside the game, on the other core. False if it cannot.
bool u7_run_beside(void (*work)(void*), void* arg);

/// What the error screen will say when the engine ends with an error.
void u7_error_text(const char* text);

/// Leave the program (the scripted run is over).
void u7_leave(void);

/// The sound since the last call: codec frames made, what they cost (as
/// u7_cost()), the dearest block of 512 frames, and the loudest sample.
typedef struct {
	unsigned frames;
	double   cost, longest;
	int      peak;
} u7_sound_stats_t;
u7_sound_stats_t u7_sound_take_stats(void);

/// Before the way to the launcher: no more sound (port/sdl2_audio.c).
void u7_sound_stop(void);

#ifdef __cplusplus
}
#endif
