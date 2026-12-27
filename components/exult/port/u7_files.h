// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

/// Gives the engine the port's file streams. patches/files.patch calls it at
/// the start of main(), in the place of upstream's own two factories.
void u7_files_start();

#include <string>

/// Is there a file or a folder with this path (no <STATIC> in it)? Patched
/// into U7exists().
bool u7_file_exists(const std::string& path);

/// Remove a file of the running game. False if it is another file.
bool u7_file_remove(const std::string& path);

/// Is this path inside a folder gamedat? These folders and files are in memory.
bool u7_file_in_game(const std::string& path);

/// The running game goes to the card, as one file. Call it when the engine
/// has written all of it. False if the card did not take it.
bool u7_game_keep();

/// Did a file not get on the card since the last call?
bool u7_file_write_failed();

/// The game is about to end: the files that are kept whole in memory go.
void u7_files_give_back();

/// Repair what a power cut left in this folder.
void u7_files_recover(const char* folder);

/// Test only: the program ends in the middle of the so-manieth step on the
/// card from here. -1: the card takes no more files. 0: all is well again.
void u7_files_cut(int steps);

struct U7_file_stats {
	unsigned opens;         // files opened on the card, for reading
	unsigned failed;        // tries to open a file that is not there
	unsigned known;         // the same, answered without asking the card
	unsigned reads;         // reads from the card
	unsigned long bytes;    // bytes in these reads
	unsigned long hits;     // blocks found in the cache
	unsigned long wanted;   // bytes that the engine read
	unsigned writes;        // writes to the card
};

U7_file_stats u7_files_stats();
