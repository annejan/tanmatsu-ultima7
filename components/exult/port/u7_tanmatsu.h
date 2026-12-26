// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Exult on the Tanmatsu: what main/ and the port files share.

#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define U7_SD_MOUNT "/sd"
/// The game's folder as the player sees it on the card.
#define U7_FOLDER   "/ultima7"
#define U7_GAME_DIR U7_SD_MOUNT U7_FOLDER

/// Shows a message, waits for a key and goes back to the launcher.
typedef void (*u7_fatal_fn)(const char* message);

/// Start the game on a task of its own. Returns at once.
void u7_tanmatsu_start(u7_fatal_fn fatal);

#ifdef __cplusplus
}
#endif
