// Fork: planning view (weekly / monthly calendar of scheduled tasks)
// SPDX-License-Identifier: Zlib

#pragma once

#include <adwaita.h>

#define ERRANDS_TYPE_PLANNING (errands_planning_get_type())
G_DECLARE_FINAL_TYPE(ErrandsPlanning, errands_planning, ERRANDS, PLANNING, AdwBreakpointBin)

struct _ErrandsPlanning {
  AdwBreakpointBin parent_instance;
  GtkWidget *sidebar_btn;
};

// Refresh and show the planning (called when the sidebar item is activated)
void errands_planning_show(ErrandsPlanning *self);
