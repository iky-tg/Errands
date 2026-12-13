// Fork addition: local UI state (expanded / collapsed tasks, completed / cancelled filters, "active only" filter).
// SPDX-License-Identifier: Zlib

#include "ui-state.h"

#include <glib.h>

static GHashTable *collapsed = NULL; // Set of collapsed task UIDs
static int completed_filter = -1;    // -1 = not saved yet
static int cancelled_filter = -1;
static gboolean active_only = FALSE;
static gboolean paused_only = FALSE;      // Fork
static gboolean paused_at_bottom = FALSE; // Fork
static gboolean inherit_color = FALSE;
static gchar *file_path = NULL;
static guint save_id = 0;
static gboolean dirty = FALSE;

static int clamp_filter(int v) { return (v < 0 || v > 2) ? -1 : v; }

static void ensure_loaded(void) {
  if (collapsed) return;
  collapsed = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
  g_autofree gchar *dir = g_build_filename(g_get_user_data_dir(), "errands", NULL);
  g_mkdir_with_parents(dir, 0755);
  file_path = g_build_filename(dir, "ui-state.ini", NULL);

  g_autoptr(GKeyFile) file = g_key_file_new();
  if (!g_key_file_load_from_file(file, file_path, G_KEY_FILE_NONE, NULL)) return;

  g_auto(GStrv) uids = g_key_file_get_string_list(file, "tasks", "collapsed", NULL, NULL);
  if (uids)
    for (gsize i = 0; uids[i]; i++) g_hash_table_add(collapsed, g_strdup(uids[i]));

  if (g_key_file_has_key(file, "filters", "completed", NULL))
    completed_filter = clamp_filter(g_key_file_get_integer(file, "filters", "completed", NULL));
  if (g_key_file_has_key(file, "filters", "cancelled", NULL))
    cancelled_filter = clamp_filter(g_key_file_get_integer(file, "filters", "cancelled", NULL));
  active_only = g_key_file_get_boolean(file, "filters", "active_only", NULL);
  paused_only = g_key_file_get_boolean(file, "filters", "paused_only", NULL);
  paused_at_bottom = g_key_file_get_boolean(file, "tasks", "paused_at_bottom", NULL);
  inherit_color = g_key_file_get_boolean(file, "tasks", "inherit_color", NULL);
  g_message("UI State: Loaded '%s' (%u collapsed tasks)", file_path, g_hash_table_size(collapsed));
}

static void write_file(void) {
  g_autoptr(GKeyFile) file = g_key_file_new();
  guint n = 0;
  g_autofree gpointer *keys = g_hash_table_get_keys_as_array(collapsed, &n);
  g_key_file_set_string_list(file, "tasks", "collapsed", (const gchar *const *)keys, n);
  if (completed_filter >= 0) g_key_file_set_integer(file, "filters", "completed", completed_filter);
  if (cancelled_filter >= 0) g_key_file_set_integer(file, "filters", "cancelled", cancelled_filter);
  g_key_file_set_boolean(file, "filters", "active_only", active_only);
  g_key_file_set_boolean(file, "filters", "paused_only", paused_only);
  g_key_file_set_boolean(file, "tasks", "paused_at_bottom", paused_at_bottom);
  g_key_file_set_boolean(file, "tasks", "inherit_color", inherit_color);
  g_autoptr(GError) error = NULL;
  if (!g_key_file_save_to_file(file, file_path, &error))
    g_warning("UI State: Failed to save '%s': %s", file_path, error->message);
  dirty = FALSE;
}

static gboolean save_cb(gpointer user_data) {
  save_id = 0;
  write_file();
  return G_SOURCE_REMOVE;
}

static void schedule_save(void) {
  dirty = TRUE;
  if (save_id) return;
  save_id = g_timeout_add(500, save_cb, NULL);
}

gboolean errands_ui_state_is_collapsed(const char *uid) {
  if (!uid) return FALSE;
  ensure_loaded();
  return g_hash_table_contains(collapsed, uid);
}

void errands_ui_state_set_collapsed(const char *uid, gboolean value) {
  if (!uid) return;
  ensure_loaded();
  gboolean changed = value ? g_hash_table_add(collapsed, g_strdup(uid)) : g_hash_table_remove(collapsed, uid);
  if (changed) schedule_save();
}

ErrandsStatusFilter errands_ui_state_get_completed_filter(ErrandsStatusFilter fallback) {
  ensure_loaded();
  return completed_filter < 0 ? fallback : (ErrandsStatusFilter)completed_filter;
}

ErrandsStatusFilter errands_ui_state_get_cancelled_filter(ErrandsStatusFilter fallback) {
  ensure_loaded();
  return cancelled_filter < 0 ? fallback : (ErrandsStatusFilter)cancelled_filter;
}

void errands_ui_state_set_completed_filter(ErrandsStatusFilter value) {
  ensure_loaded();
  if (completed_filter == (int)value) return;
  completed_filter = value;
  schedule_save();
}

void errands_ui_state_set_cancelled_filter(ErrandsStatusFilter value) {
  ensure_loaded();
  if (cancelled_filter == (int)value) return;
  cancelled_filter = value;
  schedule_save();
}

gboolean errands_ui_state_get_inherit_color(void) {
  ensure_loaded();
  return inherit_color;
}

void errands_ui_state_set_inherit_color(gboolean value) {
  ensure_loaded();
  if (inherit_color == value) return;
  inherit_color = value;
  schedule_save();
}

gboolean errands_ui_state_get_active_only(void) {
  ensure_loaded();
  return active_only;
}

void errands_ui_state_set_active_only(gboolean value) {
  ensure_loaded();
  if (active_only == value) return;
  active_only = value;
  schedule_save();
}

gboolean errands_ui_state_get_paused_only(void) {
  ensure_loaded();
  return paused_only;
}

void errands_ui_state_set_paused_only(gboolean value) {
  ensure_loaded();
  if (paused_only == value) return;
  paused_only = value;
  schedule_save();
}

gboolean errands_ui_state_get_paused_at_bottom(void) {
  ensure_loaded();
  return paused_at_bottom;
}

void errands_ui_state_set_paused_at_bottom(gboolean value) {
  ensure_loaded();
  if (paused_at_bottom == value) return;
  paused_at_bottom = value;
  schedule_save();
}

void errands_ui_state_flush(void) {
  if (!collapsed) return;
  g_clear_handle_id(&save_id, g_source_remove);
  if (dirty) write_file();
}
