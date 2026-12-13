// Copyright (c) 2026 Vlad Krupinskii <vladkrupinskii@gmail.com>
// SPDX-License-Identifier: Zlib

#pragma once

#include "config.h"
#include "state.h"

#include <adwaita.h>
#include <glib/gi18n.h>

// Fork: find the "Details" row of the about dialog (it opens the "details" page)
static inline GtkWidget *errands_about_find_details_row(GtkWidget *widget) {
  if (ADW_IS_ACTION_ROW(widget)) {
    const char *action = gtk_actionable_get_action_name(GTK_ACTIONABLE(widget));
    GVariant *target = gtk_actionable_get_action_target_value(GTK_ACTIONABLE(widget));
    if (g_strcmp0(action, "navigation.push") == 0 && target && g_variant_is_of_type(target, G_VARIANT_TYPE_STRING) &&
        g_strcmp0(g_variant_get_string(target, NULL), "details") == 0)
      return widget;
    // Or by its title ("_Details", translated by libadwaita)
    const char *title = adw_preferences_row_get_title(ADW_PREFERENCES_ROW(widget));
    if (title && (g_strcmp0(title, g_dgettext("libadwaita", "_Details")) == 0 || g_strcmp0(title, "_Details") == 0))
      return widget;
  }
  for (GtkWidget *child = gtk_widget_get_first_child(widget); child; child = gtk_widget_get_next_sibling(child)) {
    GtkWidget *found = errands_about_find_details_row(child);
    if (found) return found;
  }
  return NULL;
}

static inline gboolean errands_about_rename_details_row(AdwDialog *dialog) {
  GtkWidget *row = errands_about_find_details_row(GTK_WIDGET(dialog));
  if (!row) {
    g_message("About: 'Details' row not found yet");
    return FALSE;
  }
  adw_preferences_row_set_use_underline(ADW_PREFERENCES_ROW(row), FALSE);
  adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), g_object_get_data(G_OBJECT(dialog), "fork-line"));
  g_message("About: 'Details' row renamed");
  return TRUE;
}

static inline void errands_about_rename_details_row_idle_cb(gpointer dialog) {
  errands_about_rename_details_row(ADW_DIALOG(dialog));
  g_object_unref(dialog);
}

static inline void errands_about_dialog_show() {
  const char *developers[] = {"Vlad Krupinskii", "iky_tg (fork)", NULL};
  g_autofree char *fork_line = g_strdup_printf(_("Fork by iky_tg — version %s"), FORK_VERSION);
  g_autofree char *comments = g_strdup_printf("%s\n\n%s", fork_line, _("Based on Errands by Vlad Krupinskii"));

  AdwDialog *dialog = adw_about_dialog_new();
  g_object_set(dialog, "application-name", _("Errands"), "application-icon", APP_ID, "version", VERSION, "comments", comments,
               "copyright", "© 2025 Vlad Krupinskii", "website", "https://github.com/iky-tg/Errands", "issue-url",
               "https://github.com/iky-tg/Errands/issues/", "license-type", GTK_LICENSE_MIT_X11, "developers", developers,
               "translator-credits", _("translator-credits"), NULL);

  adw_dialog_present(dialog, GTK_WIDGET(state.main_window));
  // Fork: the "Details" row becomes "Fork by iky_tg — version X" (it opens the page with the fork details).
  // Done once the dialog is shown: before that, its main page is not built yet.
  g_object_set_data_full(G_OBJECT(dialog), "fork-line", g_strdup(fork_line), g_free);
  if (!errands_about_rename_details_row(dialog)) g_idle_add_once(errands_about_rename_details_row_idle_cb, g_object_ref(dialog));
}
