// Fork addition: local UI state (expanded / collapsed tasks, completed / cancelled filters, "active only" filter,
// sub-task color preference).
// Stored on this computer only, in "ui-state.ini" next to the calendars. Never synced.
// SPDX-License-Identifier: Zlib

#pragma once

#include <glib.h>

typedef enum {
  ERRANDS_STATUS_FILTER_SHOW = 0,      // Show all tasks
  ERRANDS_STATUS_FILTER_HIDE_ALL = 1,  // Hide every task with this status (and its sub-tasks)
  ERRANDS_STATUS_FILTER_HIDE_MAIN = 2, // Hide only main tasks with this status (and their sub-tasks)
} ErrandsStatusFilter;

// Is the task with this UID collapsed (its sub-tasks hidden)?
gboolean errands_ui_state_is_collapsed(const char *uid);
void errands_ui_state_set_collapsed(const char *uid, gboolean collapsed);

// Return `fallback` when no value was saved yet
ErrandsStatusFilter errands_ui_state_get_completed_filter(ErrandsStatusFilter fallback);
ErrandsStatusFilter errands_ui_state_get_cancelled_filter(ErrandsStatusFilter fallback);
void errands_ui_state_set_completed_filter(ErrandsStatusFilter value);
void errands_ui_state_set_cancelled_filter(ErrandsStatusFilter value);

// New sub-tasks get the color of their parent task
gboolean errands_ui_state_get_inherit_color(void);
void errands_ui_state_set_inherit_color(gboolean value);

// Show only active tasks (and their parents / sub-tasks)
gboolean errands_ui_state_get_active_only(void);
void errands_ui_state_set_active_only(gboolean value);

// Show only paused tasks (and their parents / sub-tasks)
gboolean errands_ui_state_get_paused_only(void);
void errands_ui_state_set_paused_only(gboolean value);

// Paused tasks go to the bottom of the list (FALSE: right after the active tasks)
gboolean errands_ui_state_get_paused_at_bottom(void);
void errands_ui_state_set_paused_at_bottom(gboolean value);

// Write pending changes to disk now (called when the app quits)
void errands_ui_state_flush(void);
