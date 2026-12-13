// Copyright (c) 2026 Vlad Krupinskii <vladkrupinskii@gmail.com>
// SPDX-License-Identifier: Zlib

#include "gio/gio.h"
#include "gtk/gtk.h"
#if !(defined(__GNUC__) || defined(__clang__))
#error                                                                                                                           \
    "This code requires GCC or Clang compiler because it uses features not supported by other compilers e.g. GLib's g_autoptr, g_auto and g_autofree"
#endif

#include "config.h"
#include "data.h"
#include "settings.h"
#include "sidebar.h"
#include "state.h"
#include "sync.h"
#include "tray.h"
#include "ui-state.h"
#include "utils.h"
#include "window.h"

#include <glib-object.h>
#include <glib.h>
#include <glib/gi18n.h>
#include <libportal-gtk4/portal-gtk4.h>

extern GResource *errands_get_resource(void);

State state = {0};

static gint handle_local_options(GApplication *app, GVariantDict *options) {
  if (g_variant_dict_contains(options, "sync")) state.sync_and_quit = TRUE;
  if (g_variant_dict_contains(options, "hidden")) state.start_hidden = TRUE; // Fork
  return -1;
}

static void startup(GApplication *app) {
  // Initialize systems
  state.settings = errands_settings_new();
  errands_sync_init();
  errands_data_init();

  errands_sync();

  // Request background
  // g_autoptr(XdpPortal) portal = xdp_portal_new();
  // g_autoptr(XdpParent) parent = xdp_parent_new_gtk(GTK_WINDOW(state.main_window));
  // if (errands_settings_get_startup(state.settings)) {
  //   g_autoptr(GPtrArray) cmdline = g_ptr_array_sized_new(2);
  //   g_ptr_array_add(cmdline, "errands");
  //   g_ptr_array_add(cmdline, "--gapplication-service");
  //   xdp_portal_request_background(portal, parent, "Errands needs to run in the background for sending notifications", cmdline,
  //                                 XDP_BACKGROUND_FLAG_AUTOSTART, NULL, NULL, NULL);
  // } else xdp_portal_request_background(portal, NULL, NULL, NULL, XDP_BACKGROUND_FLAG_NONE, NULL, NULL, NULL);

  if (!state.main_window) {
    state.main_window = errands_window_new(GTK_APPLICATION(app));
    gtk_application_add_window(GTK_APPLICATION(app), GTK_WINDOW(state.main_window));
  }

  if (state.sync_and_quit) {
    g_application_quit(app);
    return;
  }

  // Fork: icon in the system tray (left click: show window, right click: Open / Quit menu)
  errands_tray_init();
}

static void activate(GtkApplication *app) {
  // Fork: started with "--hidden" (autostart): keep the window hidden this first time, the tray icon shows it
  if (state.start_hidden) state.start_hidden = FALSE;
  else errands_window_show(); // Fork: restores the maximized state
  errands_sidebar_select_last_opened_page();
}

int main(int argc, char **argv) {
  RANDOM_SEED();
  g_message("Starting version %s (%s) %sFlatpak", VERSION, VERSION_COMMIT, xdp_portal_running_under_flatpak() ? "" : "not ");

  // Setup locales
  bindtextdomain("errands", LOCALE_DIR);
  bind_textdomain_codeset("errands", "UTF-8");
  textdomain("errands");

  // Create application
  state.app = adw_application_new(APP_ID, G_APPLICATION_DEFAULT_FLAGS);
  // Register CLI flags
  g_application_add_main_option(G_APPLICATION(state.app), "sync", 's', G_OPTION_FLAG_NONE, G_OPTION_ARG_NONE,
                                "Perform sync on startup and quit", NULL);
  // Fork: start hidden, with only the tray icon
  g_application_add_main_option(G_APPLICATION(state.app), "hidden", 0, G_OPTION_FLAG_NONE, G_OPTION_ARG_NONE,
                                "Start hidden in the system tray", NULL);
  // g_action_map_add_action(G_ACTION_MAP(state.app), G_ACTION(g_simple_action_new("quit", NULL)));
  // Connect signals
  g_signal_connect(state.app, "startup", G_CALLBACK(startup), NULL);
  g_signal_connect(state.app, "activate", G_CALLBACK(activate), NULL);
  g_signal_connect(state.app, "handle-local-options", G_CALLBACK(handle_local_options), NULL);
  g_resources_register(errands_get_resource());
  g_application_set_resource_base_path(G_APPLICATION(state.app), RESOURCE_PATH);
  const int status = g_application_run(G_APPLICATION(state.app), argc, argv);

  // Cleanup
  errands_ui_state_flush(); // Fork: save expanded state and filters
  if (state.settings) errands_settings_save_now(state.settings); // Fork: pending settings
  errands_sync_cleanup();
  errands_data_cleanup();
  errands_state_cleanup();

  return status;
}
