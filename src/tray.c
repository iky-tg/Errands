// Fork addition: icon in the system tray (panel), using the StatusNotifierItem D-Bus protocol.
//
// How it works:
// - We publish two D-Bus objects on the app's own bus connection:
//   /StatusNotifierItem (org.kde.StatusNotifierItem): the icon itself (name, tooltip, clicks)
//   /MenuBar            (com.canonical.dbusmenu):     the right-click menu
// - We tell the panel about the icon by calling RegisterStatusNotifierItem on org.kde.StatusNotifierWatcher.
//   Cinnamon (Linux Mint) provides this watcher through xapp-sn-watcher; KDE and others have their own.
// - If the watcher restarts (e.g. Cinnamon restarted), we register again.
// The Flatpak needs "--talk-name=org.kde.StatusNotifierWatcher" to reach the watcher.
// SPDX-License-Identifier: Zlib

#include "tray.h"
#include "config.h"
#include "state.h"
#include "window.h"
#include "settings.h"

#include <gio/gio.h>
#include <glib/gi18n.h>
#include <glib/gstdio.h>
#include <gtk/gtk.h>

#define ITEM_PATH "/StatusNotifierItem"
#define MENU_PATH "/MenuBar"

// Menu item IDs (0 is the invisible root of the menu)
enum {
  MENU_ROOT = 0,
  MENU_OPEN = 1,
  MENU_SEPARATOR = 2,
  MENU_QUIT = 3,
};

static GDBusConnection *connection = NULL;

// ---------- D-BUS INTERFACES ---------- //

static const char item_xml[] =
    "<node>"
    "  <interface name='org.kde.StatusNotifierItem'>"
    "    <property name='Category' type='s' access='read'/>"
    "    <property name='Id' type='s' access='read'/>"
    "    <property name='Title' type='s' access='read'/>"
    "    <property name='Status' type='s' access='read'/>"
    "    <property name='WindowId' type='i' access='read'/>"
    "    <property name='IconName' type='s' access='read'/>"
    "    <property name='IconThemePath' type='s' access='read'/>"
    "    <property name='ItemIsMenu' type='b' access='read'/>"
    "    <property name='Menu' type='o' access='read'/>"
    "    <property name='ToolTip' type='(sa(iiay)ss)' access='read'/>"
    "    <method name='Activate'><arg name='x' type='i' direction='in'/><arg name='y' type='i' direction='in'/></method>"
    "    <method name='SecondaryActivate'><arg name='x' type='i' direction='in'/><arg name='y' type='i' direction='in'/></method>"
    "    <method name='ContextMenu'><arg name='x' type='i' direction='in'/><arg name='y' type='i' direction='in'/></method>"
    "    <method name='Scroll'><arg name='delta' type='i' direction='in'/><arg name='orientation' type='s' direction='in'/></method>"
    "    <signal name='NewIcon'/>"
    "    <signal name='NewTitle'/>"
    "    <signal name='NewToolTip'/>"
    "    <signal name='NewStatus'><arg name='status' type='s'/></signal>"
    "  </interface>"
    "</node>";

static const char menu_xml[] =
    "<node>"
    "  <interface name='com.canonical.dbusmenu'>"
    "    <property name='Version' type='u' access='read'/>"
    "    <property name='TextDirection' type='s' access='read'/>"
    "    <property name='Status' type='s' access='read'/>"
    "    <property name='IconThemePath' type='as' access='read'/>"
    "    <method name='GetLayout'>"
    "      <arg name='parentId' type='i' direction='in'/>"
    "      <arg name='recursionDepth' type='i' direction='in'/>"
    "      <arg name='propertyNames' type='as' direction='in'/>"
    "      <arg name='revision' type='u' direction='out'/>"
    "      <arg name='layout' type='(ia{sv}av)' direction='out'/>"
    "    </method>"
    "    <method name='GetGroupProperties'>"
    "      <arg name='ids' type='ai' direction='in'/>"
    "      <arg name='propertyNames' type='as' direction='in'/>"
    "      <arg name='properties' type='a(ia{sv})' direction='out'/>"
    "    </method>"
    "    <method name='GetProperty'>"
    "      <arg name='id' type='i' direction='in'/>"
    "      <arg name='name' type='s' direction='in'/>"
    "      <arg name='value' type='v' direction='out'/>"
    "    </method>"
    "    <method name='Event'>"
    "      <arg name='id' type='i' direction='in'/>"
    "      <arg name='eventId' type='s' direction='in'/>"
    "      <arg name='data' type='v' direction='in'/>"
    "      <arg name='timestamp' type='u' direction='in'/>"
    "    </method>"
    "    <method name='EventGroup'>"
    "      <arg name='events' type='a(isvu)' direction='in'/>"
    "      <arg name='idErrors' type='ai' direction='out'/>"
    "    </method>"
    "    <method name='AboutToShow'>"
    "      <arg name='id' type='i' direction='in'/>"
    "      <arg name='needUpdate' type='b' direction='out'/>"
    "    </method>"
    "    <method name='AboutToShowGroup'>"
    "      <arg name='ids' type='ai' direction='in'/>"
    "      <arg name='updatesNeeded' type='ai' direction='out'/>"
    "      <arg name='idErrors' type='ai' direction='out'/>"
    "    </method>"
    "    <signal name='ItemsPropertiesUpdated'>"
    "      <arg name='updatedProps' type='a(ia{sv})'/>"
    "      <arg name='removedProps' type='a(ias)'/>"
    "    </signal>"
    "    <signal name='LayoutUpdated'>"
    "      <arg name='revision' type='u'/>"
    "      <arg name='parent' type='i'/>"
    "    </signal>"
    "    <signal name='ItemActivationRequested'>"
    "      <arg name='id' type='i'/>"
    "      <arg name='timestamp' type='u'/>"
    "    </signal>"
    "  </interface>"
    "</node>";

// ---------- ACTIONS ---------- //

// Show the main window and bring it to the front
static void show_window(void) {
  errands_window_show(); // Fork: restores the maximized state
}

// Quit later, so the D-Bus reply to the panel is sent first
static gboolean quit_idle_cb(gpointer user_data) {
  errands_window_save_state(); // Fork: keep the maximized state and pending settings
  g_application_quit(G_APPLICATION(state.app));
  return G_SOURCE_REMOVE;
}

static void on_menu_item_clicked(int id) {
  switch (id) {
  case MENU_OPEN: show_window(); break;
  case MENU_QUIT: g_idle_add(quit_idle_cb, NULL); break;
  default: break;
  }
}

// ---------- ICON (org.kde.StatusNotifierItem) ---------- //

static GVariant *item_get_property(GDBusConnection *conn, const char *sender, const char *path, const char *iface,
                                   const char *prop, GError **error, gpointer user_data) {
  if (g_str_equal(prop, "Category")) return g_variant_new_string("ApplicationStatus");
  if (g_str_equal(prop, "Id")) return g_variant_new_string("errands");
  if (g_str_equal(prop, "Title")) return g_variant_new_string("Errands");
  if (g_str_equal(prop, "Status")) return g_variant_new_string("Active");
  if (g_str_equal(prop, "WindowId")) return g_variant_new_int32(0);
  if (g_str_equal(prop, "IconName")) return g_variant_new_string(APP_ID); // The app icon, found in the icon theme
  if (g_str_equal(prop, "IconThemePath")) return g_variant_new_string("");
  if (g_str_equal(prop, "ItemIsMenu")) return g_variant_new_boolean(FALSE); // Left click = Activate, not the menu
  if (g_str_equal(prop, "Menu")) return g_variant_new_object_path(MENU_PATH);
  if (g_str_equal(prop, "ToolTip")) return g_variant_new("(sa(iiay)ss)", "", NULL, "Errands", "");
  g_set_error(error, G_DBUS_ERROR, G_DBUS_ERROR_UNKNOWN_PROPERTY, "Unknown property %s", prop);
  return NULL;
}

static void item_method_call(GDBusConnection *conn, const char *sender, const char *path, const char *iface,
                             const char *method, GVariant *params, GDBusMethodInvocation *invocation, gpointer user_data) {
  // Left click: show the window. The right-click menu is drawn by the panel from /MenuBar.
  if (g_str_equal(method, "Activate") || g_str_equal(method, "SecondaryActivate")) show_window();
  g_dbus_method_invocation_return_value(invocation, NULL);
}

static const GDBusInterfaceVTable item_vtable = {item_method_call, item_get_property, NULL, {0}};

// ---------- MENU (com.canonical.dbusmenu) ---------- //

// Properties of one menu item, as a{sv}
static GVariant *menu_item_props(int id) {
  GVariantBuilder props;
  g_variant_builder_init(&props, G_VARIANT_TYPE("a{sv}"));
  switch (id) {
  case MENU_ROOT: g_variant_builder_add(&props, "{sv}", "children-display", g_variant_new_string("submenu")); break;
  case MENU_OPEN: g_variant_builder_add(&props, "{sv}", "label", g_variant_new_string(_("Open"))); break;
  case MENU_SEPARATOR: g_variant_builder_add(&props, "{sv}", "type", g_variant_new_string("separator")); break;
  case MENU_QUIT: g_variant_builder_add(&props, "{sv}", "label", g_variant_new_string(_("Quit"))); break;
  default: break;
  }
  if (id != MENU_ROOT) {
    g_variant_builder_add(&props, "{sv}", "enabled", g_variant_new_boolean(TRUE));
    g_variant_builder_add(&props, "{sv}", "visible", g_variant_new_boolean(TRUE));
  }
  return g_variant_builder_end(&props);
}

// One menu item with no children, as (ia{sv}av)
static GVariant *menu_item_layout(int id) {
  return g_variant_new("(i@a{sv}@av)", id, menu_item_props(id), g_variant_new_array(G_VARIANT_TYPE_VARIANT, NULL, 0));
}

// The whole menu: root with its three children
static GVariant *menu_layout(void) {
  GVariantBuilder children;
  g_variant_builder_init(&children, G_VARIANT_TYPE("av"));
  g_variant_builder_add(&children, "v", menu_item_layout(MENU_OPEN));
  g_variant_builder_add(&children, "v", menu_item_layout(MENU_SEPARATOR));
  g_variant_builder_add(&children, "v", menu_item_layout(MENU_QUIT));
  return g_variant_new("(i@a{sv}av)", MENU_ROOT, menu_item_props(MENU_ROOT), &children);
}

static GVariant *menu_get_property(GDBusConnection *conn, const char *sender, const char *path, const char *iface,
                                   const char *prop, GError **error, gpointer user_data) {
  if (g_str_equal(prop, "Version")) return g_variant_new_uint32(3);
  if (g_str_equal(prop, "TextDirection")) return g_variant_new_string("ltr");
  if (g_str_equal(prop, "Status")) return g_variant_new_string("normal");
  if (g_str_equal(prop, "IconThemePath")) return g_variant_new_strv(NULL, 0);
  g_set_error(error, G_DBUS_ERROR, G_DBUS_ERROR_UNKNOWN_PROPERTY, "Unknown property %s", prop);
  return NULL;
}

static void menu_method_call(GDBusConnection *conn, const char *sender, const char *path, const char *iface,
                             const char *method, GVariant *params, GDBusMethodInvocation *invocation, gpointer user_data) {
  if (g_str_equal(method, "GetLayout")) {
    // Our menu is tiny: always send all of it, whatever part was asked for
    g_dbus_method_invocation_return_value(invocation, g_variant_new("(u@(ia{sv}av))", 1, menu_layout()));
  } else if (g_str_equal(method, "GetGroupProperties")) {
    g_autoptr(GVariant) ids = g_variant_get_child_value(params, 0);
    GVariantBuilder result;
    g_variant_builder_init(&result, G_VARIANT_TYPE("a(ia{sv})"));
    for (gsize i = 0; i < g_variant_n_children(ids); i++) {
      gint32 id = 0;
      g_variant_get_child(ids, i, "i", &id);
      g_variant_builder_add(&result, "(i@a{sv})", id, menu_item_props(id));
    }
    g_dbus_method_invocation_return_value(invocation, g_variant_new("(a(ia{sv}))", &result));
  } else if (g_str_equal(method, "GetProperty")) {
    gint32 id = 0;
    const char *name = NULL;
    g_variant_get(params, "(i&s)", &id, &name);
    g_autoptr(GVariant) props = g_variant_ref_sink(menu_item_props(id));
    g_autoptr(GVariant) value = g_variant_lookup_value(props, name, NULL);
    if (value) g_dbus_method_invocation_return_value(invocation, g_variant_new("(v)", value));
    else g_dbus_method_invocation_return_error(invocation, G_DBUS_ERROR, G_DBUS_ERROR_INVALID_ARGS, "No such property");
  } else if (g_str_equal(method, "Event")) {
    gint32 id = 0;
    const char *event_id = NULL;
    g_variant_get(params, "(i&svu)", &id, &event_id, NULL, NULL);
    if (g_str_equal(event_id, "clicked")) on_menu_item_clicked(id);
    g_dbus_method_invocation_return_value(invocation, NULL);
  } else if (g_str_equal(method, "EventGroup")) {
    g_autoptr(GVariant) events = g_variant_get_child_value(params, 0);
    for (gsize i = 0; i < g_variant_n_children(events); i++) {
      gint32 id = 0;
      const char *event_id = NULL;
      g_variant_get_child(events, i, "(i&svu)", &id, &event_id, NULL, NULL);
      if (g_str_equal(event_id, "clicked")) on_menu_item_clicked(id);
    }
    g_dbus_method_invocation_return_value(invocation, g_variant_new("(@ai)", g_variant_new_array(G_VARIANT_TYPE_INT32, NULL, 0)));
  } else if (g_str_equal(method, "AboutToShow")) {
    g_dbus_method_invocation_return_value(invocation, g_variant_new("(b)", FALSE));
  } else if (g_str_equal(method, "AboutToShowGroup")) {
    g_dbus_method_invocation_return_value(invocation,
                                          g_variant_new("(@ai@ai)", g_variant_new_array(G_VARIANT_TYPE_INT32, NULL, 0),
                                                        g_variant_new_array(G_VARIANT_TYPE_INT32, NULL, 0)));
  } else {
    g_dbus_method_invocation_return_error(invocation, G_DBUS_ERROR, G_DBUS_ERROR_UNKNOWN_METHOD, "Unknown method %s", method);
  }
}

static const GDBusInterfaceVTable menu_vtable = {menu_method_call, menu_get_property, NULL, {0}};

// ---------- REGISTRATION ---------- //

static void on_register_finish_cb(GObject *source, GAsyncResult *res, gpointer user_data) {
  g_autoptr(GError) error = NULL;
  g_autoptr(GVariant) ret = g_dbus_connection_call_finish(G_DBUS_CONNECTION(source), res, &error);
  if (error) g_warning("Tray: Failed to register the icon: %s", error->message);
  else g_message("Tray: Icon registered");
}

// The panel's watcher is available (at startup, or after it restarted): register our icon
static void on_watcher_appeared_cb(GDBusConnection *conn, const char *name, const char *owner, gpointer user_data) {
  // Our unique bus name: the watcher then looks for the icon at the default path, /StatusNotifierItem
  const char *service = g_dbus_connection_get_unique_name(conn);
  g_dbus_connection_call(conn, "org.kde.StatusNotifierWatcher", "/StatusNotifierWatcher", "org.kde.StatusNotifierWatcher",
                         "RegisterStatusNotifierItem", g_variant_new("(s)", service), NULL, G_DBUS_CALL_FLAGS_NONE, -1, NULL,
                         on_register_finish_cb, NULL);
}

static void on_watcher_vanished_cb(GDBusConnection *conn, const char *name, gpointer user_data) {
  g_message("Tray: No panel watcher available (no system tray?)");
}

// ---------- AUTOSTART ---------- //

// ~/.config/autostart/<app id>.desktop (the real home folder, also inside the Flatpak)
static gchar *autostart_file_path(void) {
  return g_build_filename(g_get_home_dir(), ".config", "autostart", APP_ID ".desktop", NULL);
}

gboolean errands_tray_get_autostart(void) {
  g_autofree gchar *path = autostart_file_path();
  return g_file_test(path, G_FILE_TEST_EXISTS);
}

void errands_tray_set_autostart(gboolean enabled) {
  g_autofree gchar *path = autostart_file_path();
  if (!enabled) {
    if (g_remove(path) == 0) g_message("Tray: Autostart disabled");
    return;
  }
  g_autofree gchar *dir = g_path_get_dirname(path);
  g_mkdir_with_parents(dir, 0755);
  // "--hidden": start with the window hidden, only the tray icon is shown
  g_autofree gchar *contents = g_strdup_printf("[Desktop Entry]\n"
                                               "Type=Application\n"
                                               "Name=Errands\n"
                                               "Exec=flatpak run %s --hidden\n"
                                               "Icon=%s\n"
                                               "X-GNOME-Autostart-enabled=true\n",
                                               APP_ID, APP_ID);
  g_autoptr(GError) error = NULL;
  if (!g_file_set_contents(path, contents, -1, &error)) g_warning("Tray: Failed to enable autostart: %s", error->message);
  else g_message("Tray: Autostart enabled (%s)", path);
}

// ---------- INIT ---------- //

void errands_tray_init(void) {
  if (connection) return;
  connection = g_application_get_dbus_connection(G_APPLICATION(state.app));
  if (!connection) {
    g_warning("Tray: No D-Bus connection");
    return;
  }

  g_autoptr(GError) error = NULL;
  g_autoptr(GDBusNodeInfo) item_info = g_dbus_node_info_new_for_xml(item_xml, &error);
  g_autoptr(GDBusNodeInfo) menu_info = item_info ? g_dbus_node_info_new_for_xml(menu_xml, &error) : NULL;
  if (!item_info || !menu_info) {
    g_warning("Tray: Bad D-Bus interface description: %s", error ? error->message : "?");
    return;
  }
  if (!g_dbus_connection_register_object(connection, ITEM_PATH, item_info->interfaces[0], &item_vtable, NULL, NULL, &error) ||
      !g_dbus_connection_register_object(connection, MENU_PATH, menu_info->interfaces[0], &menu_vtable, NULL, NULL, &error)) {
    g_warning("Tray: Failed to publish the icon: %s", error ? error->message : "?");
    return;
  }

  g_bus_watch_name_on_connection(connection, "org.kde.StatusNotifierWatcher", G_BUS_NAME_WATCHER_FLAGS_NONE,
                                 on_watcher_appeared_cb, on_watcher_vanished_cb, NULL, NULL);
}
