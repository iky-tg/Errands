// Fork: planning view (weekly / monthly calendar of scheduled tasks)
// SPDX-License-Identifier: Zlib

#pragma once

#include <adwaita.h>
#include <stdbool.h>

#include "task-properties.h"

#define ERRANDS_TYPE_PLANNING (errands_planning_get_type())
G_DECLARE_FINAL_TYPE(ErrandsPlanning, errands_planning, ERRANDS, PLANNING, AdwBreakpointBin)

struct _ErrandsPlanning {
  AdwBreakpointBin parent_instance;
  GtkWidget *sidebar_btn;
  GtkWidget *period_label; // Month or week shown, next to the "Today" buttons
  GtkWidget *tasks_btn; // Issue #8: show / hide the task list below the planning
  GtkWidget *list_dropdown;
  GtkWidget *week_btn;
  GtkWidget *month_btn;
  GtkWidget *weekdays_box;
  GtkWidget *weeks_box;
  GtkWidget *weeks_overlay;
  GtkWidget *prev_arrow; // Issue #6: shown while a task is dragged, to change the month (or week)
  GtkWidget *next_arrow;
  AdwOverlaySplitView *overlay_split_view;
  ErrandsTaskProperties *properties;

  GDate anchor;         // A day inside the shown week / month
  gboolean month_view;  // TRUE: month, FALSE: week
  GPtrArray *list_uids; // Dropdown entries: NULL for "All Lists", then one uid per list
  gboolean updating_dropdown;
  char *split_list_uid; // Issue #12: list chosen in the split view, NULL for all lists. The planning page has its own choice.
  guint32 drag_day;             // Day of the bar where the dragged task was grabbed
  int drag_mode;                // What the drag does: move the task, or change its start or end
  guint32 drag_task_start;      // Days of the dragged task (julian), for the preview
  guint32 drag_task_end;
  gboolean pressed;             // Issue #10: a mouse button is down on the calendar
  guint32 preview_from;         // Days highlighted while dragging (where the task would go)
  guint32 preview_to;
  GtkWidget *header_bar;                   // Hidden when the planning is shown above the task list
  ErrandsTaskProperties *external_properties; // Fork: properties panel used instead of ours (split view)
  guint arrow_timeout_id;                  // Issue #6: the pointer waits on an arrow
  int arrow_direction;                     // -1: previous, 1: next
  guint refresh_id;                        // Pending refresh after tasks changed
  gboolean split_from_page;                // Issue #8: split view opened from the planning page: both parts show the same list
  gboolean updating_tasks_btn;
  gboolean dirty;                          // Tasks changed while hidden: refresh when shown again
};

// Refresh and show the planning (called when the sidebar item is activated)
void errands_planning_show(ErrandsPlanning *self);
// Issue #12: show the planning on the list `uid` (NULL: all lists), without changing the list of the planning page
void errands_planning_show_list(ErrandsPlanning *self, const char *uid);
// Rebuild the calendar (for example after a task changed)
void errands_planning_refresh(ErrandsPlanning *self);
// Fork: planning shown above the task list: no header bar, tasks open in `properties`
void errands_planning_set_embedded(ErrandsPlanning *self, ErrandsTaskProperties *properties);
// Issue #8: close the split view opened from the planning page (does nothing if it isn't open).
// The planning page keeps the week / month that was shown.
void errands_planning_close_split(void);
// Fork: tasks were changed or saved somewhere: redraw the visible plannings (a bit later)
void errands_planning_tasks_changed(void);
