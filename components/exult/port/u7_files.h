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
