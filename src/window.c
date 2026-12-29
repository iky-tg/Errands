// Copyright (c) 2026 Vlad Krupinskii <vladkrupinskii@gmail.com>
// SPDX-License-Identifier: Zlib

#include "window.h"
#include "config.h"
#include "planning-log.h"
#include "settings.h"
#include "state.h"
#include "task-list.h"

#include <adwaita.h>
#include <glib.h>

// ---------- WIDGET TEMPLATE ---------- //

G_DEFINE_TYPE(ErrandsWindow, errands_window, ADW_TYPE_APPLICATION_WINDOW)

static void finalize(GObject *gobject) {
  g_clear_object(&state.settings_dialog);
  g_clear_object(&state.rename_list_dialog);
  g_clear_object(&state.delete_list_dialog);
  gtk_widget_dispose_template(GTK_WIDGET(gobject), ERRANDS_TYPE_WINDOW);
  G_OBJECT_CLASS(errands_window_parent_class)->finalize(gobject);
}

static void errands_window_class_init(ErrandsWindowClass *class) {
  G_OBJECT_CLASS(class)->finalize = finalize;
  g_type_ensure(ERRANDS_TYPE_SIDEBAR);
  g_type_ensure(ERRANDS_TYPE_TASK_LIST);
  g_type_ensure(ERRANDS_TYPE_PLANNING); // Fork
  gtk_widget_class_set_template_from_resource(GTK_WIDGET_CLASS(class), RESOURCE_PATH "/ui/window.ui");
  gtk_widget_class_bind_template_child(GTK_WIDGET_CLASS(class), ErrandsWindow, toast_overlay);
  gtk_widget_class_bind_template_child(GTK_WIDGET_CLASS(class), ErrandsWindow, split_view);
  gtk_widget_class_bind_template_child(GTK_WIDGET_CLASS(class), ErrandsWindow, sidebar);
  gtk_widget_class_bind_template_child(GTK_WIDGET_CLASS(class), ErrandsWindow, task_list);
  gtk_widget_class_bind_template_child(GTK_WIDGET_CLASS(class), ErrandsWindow, content_stack); // Fork
  gtk_widget_class_bind_template_child(GTK_WIDGET_CLASS(class), ErrandsWindow, planning);      // Fork
}

static void errands_window_init(ErrandsWindow *self) {
  gtk_widget_init_template(GTK_WIDGET(self));

  // Set theme
  AdwStyleManager *style_manager = adw_style_manager_get_default();
  g_object_set(style_manager, "color-scheme", errands_settings_get_theme(state.settings), NULL);
  g_object_bind_property(state.settings, "theme", style_manager, "color-scheme", G_BINDING_DEFAULT);
  g_object_bind_property(self->split_view, "collapsed", self->task_list->sidebar_btn, "active",
                         G_BINDING_SYNC_CREATE | G_BINDING_BIDIRECTIONAL | G_BINDING_INVERT_BOOLEAN);
  // Fork: same sidebar button on the planning page
  g_object_bind_property(self->split_view, "collapsed", self->planning->sidebar_btn, "active",
                         G_BINDING_SYNC_CREATE | G_BINDING_BIDIRECTIONAL | G_BINDING_INVERT_BOOLEAN);

  g_message("Window: Created");
}

// Fork: remember the maximized state while the window is still shown
static gboolean on_close_request_cb(ErrandsWindow *self) {
  errands_window_save_state();
  errands_planning_log("window closed or hidden"); // Issue #10
  return FALSE; // Let the window close (or hide)
}

// ---------- PUBLIC FUNCTIONS ---------- //

// Fork: show the window, maximized again if it was when it was closed
// (a hidden window forgets its maximized state when shown again)
void errands_window_show(void) {
  if (!state.main_window) return;
  if (errands_settings_get_maximized(state.settings)) gtk_window_maximize(GTK_WINDOW(state.main_window));
  gtk_window_present(GTK_WINDOW(state.main_window));
  errands_planning_log("window shown"); // Issue #10
}

// Fork: save the window state (maximized or not) and write the settings to disk.
// Only reads the state of a visible window: a hidden one always reports "not maximized".
void errands_window_save_state(void) {
  if (state.main_window && gtk_widget_get_visible(GTK_WIDGET(state.main_window)))
    errands_settings_set_maximized(state.settings, gtk_window_is_maximized(GTK_WINDOW(state.main_window)));
  errands_settings_save_now(state.settings);
}

ErrandsWindow *errands_window_new(GtkApplication *app) {
  ErrandsWindow *self = g_object_new(
      ERRANDS_TYPE_WINDOW, "application", app, "default-width", errands_settings_get_window_width(state.settings),
      "default-height", errands_settings_get_window_height(state.settings), "maximized",
      errands_settings_get_maximized(state.settings), "hide-on-close", errands_settings_get_background(state.settings), NULL);

  // Fork: "maximized" is no longer bound both ways: hiding the window reports it as not maximized,
  // which was saved and lost the maximized state. It is saved on close / quit instead.
  g_signal_connect(self, "close-request", G_CALLBACK(on_close_request_cb), NULL);
  g_object_bind_property(state.settings, "window-width", self, "default-width", G_BINDING_DEFAULT | G_BINDING_BIDIRECTIONAL);
  g_object_bind_property(state.settings, "window-height", self, "default-height", G_BINDING_DEFAULT | G_BINDING_BIDIRECTIONAL);
  g_object_bind_property(state.settings, "background", self, "hide-on-close", G_BINDING_DEFAULT);
  return self;
}

void errands_window_add_toast(const char *msg, int timeout) {
  g_message("Window: Add Toast '%s'", msg);
  AdwToast *toast = adw_toast_new(msg);
  adw_toast_set_timeout(toast, timeout);
  adw_toast_overlay_add_toast(state.main_window->toast_overlay, toast);
}
