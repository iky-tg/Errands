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
  AdwWindowTitle *title;
  GtkWidget *list_dropdown;
  GtkWidget *week_btn;
  GtkWidget *month_btn;
  GtkWidget *weekdays_box;
  GtkWidget *weeks_box;
  AdwOverlaySplitView *overlay_split_view;
  ErrandsTaskProperties *properties;

  GDate anchor;         // A day inside the shown week / month
  gboolean month_view;  // TRUE: month, FALSE: week
  GPtrArray *list_uids; // Dropdown entries: NULL for "All Lists", then one uid per list
  gboolean updating_dropdown;
  GtkCssProvider *css_provider; // Colors of the task lists
  guint32 drag_day;             // Day of the bar where the dragged task was grabbed
  int drag_mode;                // What the drag does: move the task, or change its start or end
  guint32 drag_task_start;      // Days of the dragged task (julian), for the preview
  guint32 drag_task_end;
  guint32 preview_from;         // Days highlighted while dragging (where the task would go)
  guint32 preview_to;
};

// Refresh and show the planning (called when the sidebar item is activated)
void errands_planning_show(ErrandsPlanning *self);
// Rebuild the calendar (for example after a task changed)
void errands_planning_refresh(ErrandsPlanning *self);
