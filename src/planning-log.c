// Fork: small log of the drags in the planning (issue #10)
// SPDX-License-Identifier: Zlib

#include "planning-log.h"

#include <glib/gstdio.h>
#include <stdarg.h>
#include <stdio.h>

// Past this size the log becomes planning-log.old.txt and a new one starts
#define MAX_LOG_SIZE (512 * 1024)

void errands_planning_log(const char *format, ...) {
  g_autofree char *dir = g_build_filename(g_get_user_data_dir(), "errands", NULL);
  g_autofree char *path = g_build_filename(dir, "planning-log.txt", NULL);
  if (g_mkdir_with_parents(dir, 0700) != 0) return;
  GStatBuf st;
  if (g_stat(path, &st) == 0 && st.st_size > MAX_LOG_SIZE) {
    g_autofree char *old = g_build_filename(dir, "planning-log.old.txt", NULL);
    g_rename(path, old);
  }

  va_list args;
  va_start(args, format);
  g_autofree char *msg = g_strdup_vprintf(format, args);
  va_end(args);
  g_autoptr(GDateTime) now = g_date_time_new_now_local();
  g_autofree char *date = g_date_time_format(now, "%Y-%m-%d %H:%M:%S");

  FILE *file = g_fopen(path, "a");
  if (!file) return;
  fprintf(file, "%s.%03d  %s\n", date, g_date_time_get_microsecond(now) / 1000, msg);
  fclose(file);
}
