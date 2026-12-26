// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-2.0-or-later
//
// A scripted run of the game, for tests on the PC and on the badge. Only in
// debug builds: a release build has none of this.
//
// The engine's SDL_PollEvent() and SDL_GetMouseState() are these two
// (a define in the build), and patches/measure.patch puts the U7_MEASURE()
// marks in the game's main loop (exult.cc, Handle_events()).

#pragma once

#ifdef U7_SCRIPT
#	include <SDL_events.h>

enum U7_mark { U7_LOOP, U7_TICK, U7_PAINT, U7_SHOW, U7_AHEAD };

/// Read the script. Without one the game runs as always.
bool u7_script_open(const char* path, const char* output_folder);

extern "C" int    u7_poll_event(SDL_Event* event);
extern "C" Uint32 u7_mouse_state(int* x, int* y);

/// The part of the main loop that ended here took this long.
void u7_measure(U7_mark mark, bool did_something);

#	define U7_MEASURE(mark, did) u7_measure(mark, did)
#else
#	define U7_MEASURE(mark, did) static_cast<void>(0)
#endif
