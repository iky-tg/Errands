// Fork: planning view (weekly / monthly calendar of scheduled tasks)
// SPDX-License-Identifier: Zlib

#include "planning.h"
#include "config.h"

#include <adwaita.h>

// ---------- WIDGET TEMPLATE ---------- //

G_DEFINE_TYPE(ErrandsPlanning, errands_planning, ADW_TYPE_BREAKPOINT_BIN)

static void dispose(GObject *gobject) {
  gtk_widget_dispose_template(GTK_WIDGET(gobject), ERRANDS_TYPE_PLANNING);
  G_OBJECT_CLASS(errands_planning_parent_class)->dispose(gobject);
}

static void errands_planning_class_init(ErrandsPlanningClass *class) {
  G_OBJECT_CLASS(class)->dispose = dispose;
  gtk_widget_class_set_template_from_resource(GTK_WIDGET_CLASS(class), RESOURCE_PATH "/ui/planning.ui");
  gtk_widget_class_bind_template_child(GTK_WIDGET_CLASS(class), ErrandsPlanning, sidebar_btn);
}

static void errands_planning_init(ErrandsPlanning *self) {
  gtk_widget_init_template(GTK_WIDGET(self));
  g_message("Planning: Created");
}

// ---------- PUBLIC FUNCTIONS ---------- //

void errands_planning_show(ErrandsPlanning *self) {
  g_message("Planning: Show");
  // The calendar will be built here in the next steps
}
