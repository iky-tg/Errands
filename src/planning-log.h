// Fork: small log of the drags in the planning (issue #10)
// SPDX-License-Identifier: Zlib

#pragma once

#include <glib.h>

// Add a line, with the date and time, to planning-log.txt in the app's data directory.
// Never write task titles here: the user may share this file.
void errands_planning_log(const char *format, ...) G_GNUC_PRINTF(1, 2);
