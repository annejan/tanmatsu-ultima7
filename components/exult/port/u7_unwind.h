// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: MIT

#pragma once

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/// Make the index of the unwind data. `eh_frame` is the start of .eh_frame.
/// Returns the number of functions in it, 0 if it could not be made: then
/// exceptions work as before, and slowly.
unsigned u7_unwind_start(const void* eh_frame);

#ifdef __cplusplus
}
#endif
