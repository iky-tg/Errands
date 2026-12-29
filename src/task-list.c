// Copyright (c) 2026 Vlad Krupinskii <vladkrupinskii@gmail.com>
// SPDX-License-Identifier: Zlib

#include "task-list.h"
#include "config.h"
#include "data.h"
#include "delete-list-dialog.h"
#include "rename-list-dialog.h"
#include "settings.h"
#include "sidebar.h"
#include "state.h"
#include "task-item.h"
#include "task-list-item.h"
#include "task-parser.h"
#include "task-properties.h"
#include "task.h"
#include "ui-state.h"
#include "utils.h"
#include "window.h"

#include <adwaita.h>
#include <gio/gio.h>
#include <glib-object.h>
#include <glib.h>
#include <glib/gi18n.h>
#include <gtk/gtk.h>
#include <libical/ical.h>
#include <stdio.h>

static void on_setup_item_cb(GtkSignalListItemFactory *self, GtkListItem *list_item);
static void on_bind_item_cb(GtkSignalListItemFactory *self, GtkListItem *list_item);
static void on_unbind_item_cb(GtkSignalListItemFactory *self, GtkListItem *list_item);

static void on_buffer_changed_cb(ErrandsTaskList *self, GtkTextBuffer *buffer);
static void on_task_list_search_cb(ErrandsTaskList *self, GtkSearchEntry *entry);
static void on_listview_activate_cb(GtkListView *list_view, guint position);
static void on_show_properties_toggled_cb(ErrandsTaskList *self);
static void on_planning_toggled_cb(ErrandsTaskList *self, GtkToggleButton *btn);
static void on_filters_changed_cb(GObject *object, GParamSpec *pspec, ErrandsTaskList *self);

static void on_focus_entry_action_cb(GSimpleAction *action, GVariant *param, ErrandsTaskList *self);
static void on_action_add_task_cb(GSimpleAction *action, GVariant *param, ErrandsTaskList *self);
static void on_action_export_cb(GSimpleAction *action, GVariant *param, ErrandsTaskList *self);
static void on_action_print_cb(GSimpleAction *action, GVariant *param, ErrandsTaskList *self);
static void on_action_rename_cb(GSimpleAction *action, GVariant *param, ErrandsTaskList *self);
static void on_action_delete_completed_cb(GSimpleAction *action, GVariant *param, ErrandsTaskList *self);
static void on_action_delete_cancelled_cb(GSimpleAction *action, GVariant *param, ErrandsTaskList *self);
static void on_action_delete_cb(GSimpleAction *action, GVariant *param, ErrandsTaskList *self);
static void on_action_completed_filter_cb(GSimpleAction *action, GVariant *param, ErrandsTaskList *self);
static void on_action_cancelled_filter_cb(GSimpleAction *action, GVariant *param, ErrandsTaskList *self);
static void on_action_toggle_expand_all_cb(GSimpleAction *action, GVariant *param, ErrandsTaskList *self);
static void on_action_active_only_cb(GSimpleAction *action, GVariant *param, ErrandsTaskList *self);
static void on_action_paused_only_cb(GSimpleAction *action, GVariant *param, ErrandsTaskList *self);
static void on_action_show_all_tasks_cb(GSimpleAction *action, GVariant *param, ErrandsTaskList *self);
static void on_tree_model_items_changed_cb(GListModel *model, guint position, guint removed, guint added,
                                           ErrandsTaskList *self);
static void restore_expanded_rows(ErrandsTaskList *self);
static void on_action_sort_order_cb(GSimpleAction *action, GVariant *param, ErrandsTaskList *self);
static void on_action_sort_by_cb(GSimpleAction *action, GVariant *param, ErrandsTaskList *self);

static gboolean today_filter_func(ErrandsTaskItem *item, ErrandsTaskList *self);
static gboolean tree_filter_func(GtkTreeListRow *row, ErrandsTaskList *self);
static int sort_func(ErrandsTaskItem *a, ErrandsTaskItem *b, ErrandsTaskList *self);

// Fork: convert status filters to / from the menu action targets
static const char *status_filter_to_string(int filter) {
  switch (filter) {
  case ERRANDS_STATUS_FILTER_HIDE_ALL: return "hide-all";
  case ERRANDS_STATUS_FILTER_HIDE_MAIN: return "hide-main";
  default: return "show";
  }
}

static ErrandsStatusFilter status_filter_from_string(const char *str) {
  if (g_str_equal(str, "hide-all")) return ERRANDS_STATUS_FILTER_HIDE_ALL;
  if (g_str_equal(str, "hide-main")) return ERRANDS_STATUS_FILTER_HIDE_MAIN;
  return ERRANDS_STATUS_FILTER_SHOW;
}

// ---------- WIDGET TEMPLATE ---------- //

// Mirror task_lists_model into toplevel_tasks_models, which feeds the "All" and "Today" pages
static void on_task_lists_changed_cb(GListModel *lists, guint position, guint removed, guint added, ErrandsTaskList *self) {
  g_autoptr(GPtrArray) tasks = g_ptr_array_new_with_free_func(g_object_unref);
  for (guint i = position; i < position + added; i++) {
    ErrandsTaskListItem *item = g_list_model_get_item(lists, i);
    g_ptr_array_add(tasks, g_object_ref(item->tasks));
    g_object_unref(item);
  }
  g_list_store_splice(self->toplevel_tasks_models, position, removed, tasks->pdata, tasks->len);
}

G_DEFINE_TYPE(ErrandsTaskList, errands_task_list, ADW_TYPE_BREAKPOINT_BIN)

static void finalize(GObject *gobject) {
  ErrandsTaskList *self = ERRANDS_TASK_LIST(gobject);
  g_clear_handle_id(&self->today_refilter_id, g_source_remove);
  g_clear_handle_id(&self->expand_restore_id, g_source_remove);
  g_clear_handle_id(&self->expand_btn_update_id, g_source_remove);
  g_clear_object(&self->today_filter);
  gtk_widget_dispose_template(GTK_WIDGET(gobject), ERRANDS_TYPE_TASK_LIST);
  G_OBJECT_CLASS(errands_task_list_parent_class)->finalize(gobject);
}

static void errands_task_list_class_init(ErrandsTaskListClass *klass) {
  g_type_ensure(ERRANDS_TYPE_TASK_PROPERTIES);
  g_type_ensure(ERRANDS_TYPE_PLANNING); // Fork

  G_OBJECT_CLASS(klass)->finalize = finalize;

  gtk_widget_class_set_template_from_resource(GTK_WIDGET_CLASS(klass), RESOURCE_PATH "/ui/task-list.ui");
  gtk_widget_class_bind_template_child(GTK_WIDGET_CLASS(klass), ErrandsTaskList, tb_view);
  gtk_widget_class_bind_template_child(GTK_WIDGET_CLASS(klass), ErrandsTaskList, loading_page);
  gtk_widget_class_bind_template_child(GTK_WIDGET_CLASS(klass), ErrandsTaskList, title);
  gtk_widget_class_bind_template_child(GTK_WIDGET_CLASS(klass), ErrandsTaskList, search_btn);
  gtk_widget_class_bind_template_child(GTK_WIDGET_CLASS(klass), ErrandsTaskList, menu_btn);
  gtk_widget_class_bind_template_child(GTK_WIDGET_CLASS(klass), ErrandsTaskList, search_bar);
  gtk_widget_class_bind_template_child(GTK_WIDGET_CLASS(klass), ErrandsTaskList, search_entry);
  gtk_widget_class_bind_template_child(GTK_WIDGET_CLASS(klass), ErrandsTaskList, entry_box);
  gtk_widget_class_bind_template_child(GTK_WIDGET_CLASS(klass), ErrandsTaskList, text_view);
  gtk_widget_class_bind_template_child(GTK_WIDGET_CLASS(klass), ErrandsTaskList, buffer);
  gtk_widget_class_bind_template_child(GTK_WIDGET_CLASS(klass), ErrandsTaskList, entry_apply_btn);
  gtk_widget_class_bind_template_child(GTK_WIDGET_CLASS(klass), ErrandsTaskList, scrl);
  gtk_widget_class_bind_template_child(GTK_WIDGET_CLASS(klass), ErrandsTaskList, list_view);
  gtk_widget_class_bind_template_child(GTK_WIDGET_CLASS(klass), ErrandsTaskList, sidebar_btn);
  gtk_widget_class_bind_template_child(GTK_WIDGET_CLASS(klass), ErrandsTaskList, expand_all_btn);
  gtk_widget_class_bind_template_child(GTK_WIDGET_CLASS(klass), ErrandsTaskList, planning_btn);   // Fork
  gtk_widget_class_bind_template_child(GTK_WIDGET_CLASS(klass), ErrandsTaskList, tasks_paned);    // Fork
  gtk_widget_class_bind_template_child(GTK_WIDGET_CLASS(klass), ErrandsTaskList, split_planning); // Fork
  gtk_widget_class_bind_template_child(GTK_WIDGET_CLASS(klass), ErrandsTaskList, overlay_split_view);
  gtk_widget_class_bind_template_child(GTK_WIDGET_CLASS(klass), ErrandsTaskList, properties);
  gtk_widget_class_bind_template_callback(GTK_WIDGET_CLASS(klass), on_task_list_search_cb);
  gtk_widget_class_bind_template_callback(GTK_WIDGET_CLASS(klass), on_listview_activate_cb);
  gtk_widget_class_bind_template_callback(GTK_WIDGET_CLASS(klass), on_setup_item_cb);
  gtk_widget_class_bind_template_callback(GTK_WIDGET_CLASS(klass), on_bind_item_cb);
  gtk_widget_class_bind_template_callback(GTK_WIDGET_CLASS(klass), on_unbind_item_cb);
  gtk_widget_class_bind_template_callback(GTK_WIDGET_CLASS(klass), on_show_properties_toggled_cb);
  gtk_widget_class_bind_template_callback(GTK_WIDGET_CLASS(klass), on_planning_toggled_cb); // Fork
  gtk_widget_class_bind_template_callback(GTK_WIDGET_CLASS(klass), on_buffer_changed_cb);
}

static GListModel *task_children_func(gpointer item, gpointer user_data) {
  return g_object_ref(errands_task_item_get_children_model(ERRANDS_TASK_ITEM(item)));
}

static void errands_task_list_init(ErrandsTaskList *self) {
  gtk_widget_init_template(GTK_WIDGET(self));
  // Fork: the planning above the tasks opens its tasks in this list's properties panel
  errands_planning_set_embedded(ERRANDS_PLANNING(self->split_planning), self->properties);

  GSimpleActionGroup *ag = errands_add_action_group(self, "task-list");
  self->add_task_action = errands_add_action(ag, "add-task", on_action_add_task_cb, self, NULL);
  g_simple_action_set_enabled(self->add_task_action, FALSE);
  errands_add_action(ag, "focus-entry", on_focus_entry_action_cb, self, NULL);
  errands_add_action(ag, "rename", on_action_rename_cb, self, NULL);
  errands_add_action(ag, "print", on_action_print_cb, self, NULL);
  errands_add_action(ag, "export", on_action_export_cb, self, NULL);
  errands_add_action(ag, "delete-completed", on_action_delete_completed_cb, self, NULL);
  errands_add_action(ag, "delete-cancelled", on_action_delete_cancelled_cb, self, NULL);
  errands_add_action(ag, "delete", on_action_delete_cb, self, NULL);
  // Fork: 3-state filters for completed / cancelled tasks.
  // The first time, start from the original "show completed / cancelled" settings.
  self->completed_filter = errands_ui_state_get_completed_filter(
      errands_settings_get_show_completed(state.settings) ? ERRANDS_STATUS_FILTER_SHOW : ERRANDS_STATUS_FILTER_HIDE_ALL);
  self->cancelled_filter = errands_ui_state_get_cancelled_filter(
      errands_settings_get_show_cancelled(state.settings) ? ERRANDS_STATUS_FILTER_SHOW : ERRANDS_STATUS_FILTER_HIDE_ALL);
  errands_add_stateful_action(ag, "completed-filter", G_VARIANT_TYPE_STRING,
                              g_variant_new_string(status_filter_to_string(self->completed_filter)),
                              on_action_completed_filter_cb, self);
  errands_add_stateful_action(ag, "cancelled-filter", G_VARIANT_TYPE_STRING,
                              g_variant_new_string(status_filter_to_string(self->cancelled_filter)),
                              on_action_cancelled_filter_cb, self);
  errands_add_action(ag, "toggle-expand-all", on_action_toggle_expand_all_cb, self, NULL);
  // Fork: "Show Active Tasks Only" filter
  self->active_only = errands_ui_state_get_active_only();
  errands_add_stateful_action(ag, "active-only", NULL, g_variant_new_boolean(self->active_only), on_action_active_only_cb,
                              self);
  // Fork: "Show Paused Tasks Only" filter
  self->paused_only = errands_ui_state_get_paused_only();
  errands_add_stateful_action(ag, "paused-only", NULL, g_variant_new_boolean(self->paused_only), on_action_paused_only_cb,
                              self);
  self->active_only_action = G_SIMPLE_ACTION(g_action_map_lookup_action(G_ACTION_MAP(ag), "active-only"));
  self->paused_only_action = G_SIMPLE_ACTION(g_action_map_lookup_action(G_ACTION_MAP(ag), "paused-only"));
  // Fork: "Show All" unchecks both filters above
  errands_add_action(ag, "show-all-tasks", on_action_show_all_tasks_cb, self, NULL);
  errands_add_stateful_action(ag, "sort-order", G_VARIANT_TYPE_STRING,
                              g_variant_new_string(errands_settings_get_sort_order(state.settings) == 0 ? "desc" : "asc"),
                              on_action_sort_order_cb, self);
  const char *sort_by_str = NULL;
  switch (errands_settings_get_sort_by(state.settings)) {
  case SORT_TYPE_CREATION_DATE: sort_by_str = "created"; break;
  case SORT_TYPE_START_DATE: sort_by_str = "start"; break;
  case SORT_TYPE_DUE_DATE: sort_by_str = "due"; break;
  case SORT_TYPE_PRIORITY: sort_by_str = "priority"; break;
  case SORT_TYPE_MANUAL: sort_by_str = "manual"; break; // Fork
  default: sort_by_str = "created"; break;
  }
  errands_add_stateful_action(ag, "sort-by", G_VARIANT_TYPE_STRING, g_variant_new_string(sort_by_str), on_action_sort_by_cb,
                              self);
  self->sort_by_action = G_SIMPLE_ACTION(g_action_map_lookup_action(G_ACTION_MAP(ag), "sort-by")); // Fork

  g_signal_connect(state.settings, "notify::show-completed", G_CALLBACK(on_filters_changed_cb), self);
  g_signal_connect(state.settings, "notify::show-cancelled", G_CALLBACK(on_filters_changed_cb), self);

  gtk_search_bar_connect_entry(GTK_SEARCH_BAR(self->search_bar), GTK_EDITABLE(self->search_entry));

  self->toplevel_tasks_models = g_list_store_new(G_TYPE_LIST_MODEL);
  on_task_lists_changed_cb(G_LIST_MODEL(task_lists_model), 0, 0, g_list_model_get_n_items(G_LIST_MODEL(task_lists_model)), self);
  // Lists added later (by sync or by the user) must show up in "All" and "Today" too
  g_signal_connect_object(task_lists_model, "items-changed", G_CALLBACK(on_task_lists_changed_cb), self, 0);
  self->all_tasks_model = gtk_flatten_list_model_new(G_LIST_MODEL(self->toplevel_tasks_models));
  self->today_filter = GTK_FILTER(gtk_custom_filter_new((GtkCustomFilterFunc)today_filter_func, self, NULL));
  self->today_model = gtk_filter_list_model_new(G_LIST_MODEL(self->all_tasks_model), g_object_ref(self->today_filter));
  self->current_model = gtk_filter_list_model_new(NULL, NULL);
  // Fork: no auto-expand. Rows are expanded by restore_expanded_rows(), unless the user collapsed them.
  self->tree_model = gtk_tree_list_model_new(G_LIST_MODEL(self->current_model), false, false, task_children_func, NULL, NULL);
  g_signal_connect_object(self->tree_model, "items-changed", G_CALLBACK(on_tree_model_items_changed_cb), self, 0);
  self->tree_sorter = gtk_tree_list_row_sorter_new(GTK_SORTER(gtk_custom_sorter_new((GCompareDataFunc)sort_func, self, NULL)));
  GtkSortListModel *sort_model = gtk_sort_list_model_new(G_LIST_MODEL(self->tree_model), GTK_SORTER(self->tree_sorter));
  self->tree_filter = GTK_FILTER(gtk_custom_filter_new((GtkCustomFilterFunc)tree_filter_func, self, NULL));
  self->tree_filter_model = gtk_filter_list_model_new(G_LIST_MODEL(sort_model), self->tree_filter);

  gtk_list_view_set_model(GTK_LIST_VIEW(self->list_view),
                          GTK_SELECTION_MODEL(gtk_no_selection_new(G_LIST_MODEL(self->tree_filter_model))));
}

ErrandsTaskList *errands_task_list_new() {
  ErrandsTaskList *self = g_object_new(ERRANDS_TYPE_TASK_LIST, NULL);
  return self;
}

// ---------- PRIVATE FUNCTIONS ---------- //

static inline bool match_search_query(ErrandsTaskItem *item, const char *query) {
  const char *search_blob = errands_task_item_get_search_blob(item);
  if (!search_blob) return false;
  return g_strstr_len(search_blob, -1, query) != NULL;
}

static gboolean task_match_search(ErrandsTaskItem *item, const char *query, gboolean ancestor_matched) {
  gboolean self_matched = match_search_query(item, query);
  gboolean matched = self_matched || ancestor_matched;
  errands_task_item_set_search_matched(item, matched);
  GListModel *children = errands_task_item_get_children_model(item);
  gboolean descendant_matched = false;
  for (guint i = 0; i < g_list_model_get_n_items(children); i++) {
    g_autoptr(ErrandsTaskItem) child = g_list_model_get_item(children, i);
    if (task_match_search(child, query, matched)) descendant_matched = true;
  }
  if (descendant_matched) {
    matched = true;
    errands_task_item_set_search_matched(item, true);
  }
  return matched;
}

static gboolean today_filter_func(ErrandsTaskItem *item, ErrandsTaskList *self) {
  // Match task
  if (errands_task_item_is_due(item)) return true;
  // Match parent tasks
  for (ErrandsTaskItem *parent = errands_task_item_get_parent(item); parent; parent = errands_task_item_get_parent(parent))
    if (errands_task_item_is_due(parent)) return true;
  // Match children tasks
  GListModel *children = errands_task_item_get_children_model(item);
  for (guint i = 0; i < g_list_model_get_n_items(children); i++) {
    g_autoptr(ErrandsTaskItem) child = g_list_model_get_item(children, i);
    if (today_filter_func(child, self)) return true;
  }
  return false;
}

// Fork: should this task be hidden because of its status (completed or cancelled)?
// - HIDE_ALL: hidden if the task or one of its parents has the status
// - HIDE_MAIN: hidden only if its main (top-level) task has the status
static gboolean hidden_by_status(ErrandsTaskItem *item, int filter, gboolean (*has_status)(ErrandsTaskItem *)) {
  switch (filter) {
  case ERRANDS_STATUS_FILTER_HIDE_ALL:
    for (ErrandsTaskItem *t = item; t; t = errands_task_item_get_parent(t))
      if (has_status(t)) return true;
    return false;
  case ERRANDS_STATUS_FILTER_HIDE_MAIN: {
    ErrandsTaskItem *root = item;
    while (errands_task_item_get_parent(root)) root = errands_task_item_get_parent(root);
    return has_status(root);
  }
  default: return false;
  }
}

// Fork: is this task, one of its parents or one of its sub-tasks active?
// Fork: does one of the sub-tasks (at any depth) have the "active" flag?
static gboolean has_active_descendant(ErrandsTaskItem *item) {
  GListModel *children = errands_task_item_get_children_model(item);
  for (guint i = 0; i < g_list_model_get_n_items(children); i++) {
    g_autoptr(ErrandsTaskItem) child = g_list_model_get_item(children, i);
    if (errands_task_item_get_active(child) || has_active_descendant(child)) return true;
  }
  return false;
}

// Fork: with "Show Active Tasks Only", a task stays visible if it is active,
// if one of its parents is active (to see what's inside), or if one of its sub-tasks is active (to keep the context)
static gboolean related_to_active(ErrandsTaskItem *item) {
  for (ErrandsTaskItem *t = item; t; t = errands_task_item_get_parent(t))
    if (errands_task_item_get_active(t)) return true;
  return has_active_descendant(item);
}

// Fork: same as above for paused tasks
static gboolean has_paused_descendant(ErrandsTaskItem *item) {
  GListModel *children = errands_task_item_get_children_model(item);
  for (guint i = 0; i < g_list_model_get_n_items(children); i++) {
    g_autoptr(ErrandsTaskItem) child = g_list_model_get_item(children, i);
    if (errands_task_item_get_paused(child) || has_paused_descendant(child)) return true;
  }
  return false;
}

static gboolean related_to_paused(ErrandsTaskItem *item) {
  for (ErrandsTaskItem *t = item; t; t = errands_task_item_get_parent(t))
    if (errands_task_item_get_paused(t)) return true;
  return has_paused_descendant(item);
}

static gboolean tree_filter_func(GtkTreeListRow *row, ErrandsTaskList *self) {
  g_autoptr(ErrandsTaskItem) item = gtk_tree_list_row_get_item(row);
  if (hidden_by_status(item, self->completed_filter, errands_task_item_get_completed)) return false;
  if (hidden_by_status(item, self->cancelled_filter, errands_task_item_get_cancelled)) return false;
  // Fork: "active only" and "paused only" filters. Both on: show active and paused tasks.
  if (self->active_only || self->paused_only) {
    gboolean shown = (self->active_only && related_to_active(item)) || (self->paused_only && related_to_paused(item));
    if (!shown) return false;
  }
  if (self->search_query && !errands_task_item_get_search_matched(item)) return false;
  return true;
}

// Fork: order of two tasks that the chosen sort sees as equal (same priority, same date...).
// Tasks placed by hand come first, in their manual order. Then the others, oldest first,
// so a new task goes to the bottom. Always the same rule, so the order stays consistent.
static int tie_break(ErrandsTaskItem *a, ErrandsTaskItem *b) {
  gboolean has_a = errands_task_item_has_manual_order(a);
  gboolean has_b = errands_task_item_has_manual_order(b);
  if (has_a != has_b) return has_a ? -1 : 1;
  if (has_a) {
    gint64 order_a = errands_task_item_get_manual_order(a);
    gint64 order_b = errands_task_item_get_manual_order(b);
    return (order_a > order_b) - (order_a < order_b);
  }
  return icaltime_compare(errands_data_get_created(errands_task_item_get_ical(a)),
                          errands_data_get_created(errands_task_item_get_ical(b)));
}

static int sort_func(ErrandsTaskItem *a, ErrandsTaskItem *b, ErrandsTaskList *self) {
  // Cancelled
  gboolean cancelled_a = errands_task_item_get_cancelled(a);
  gboolean cancelled_b = errands_task_item_get_cancelled(b);
  if (cancelled_a != cancelled_b) return cancelled_a - cancelled_b;

  // Completed
  gboolean completed_a = errands_task_item_get_completed(a);
  gboolean completed_b = errands_task_item_get_completed(b);
  if (completed_a != completed_b) return completed_a - completed_b;

  // Fork: manual order. Active tasks are not moved first here: the user decides.
  if (errands_settings_get_sort_by(state.settings) == SORT_TYPE_MANUAL) {
    gint64 order_a = errands_task_item_get_manual_order(a);
    gint64 order_b = errands_task_item_get_manual_order(b);
    return (order_a > order_b) - (order_a < order_b);
  }

  // Fork: active tasks first
  gboolean active_a = errands_task_item_get_active(a);
  gboolean active_b = errands_task_item_get_active(b);
  if (active_a != active_b) return active_b - active_a;

  // Fork: paused tasks right after the active ones, or at the bottom (setting)
  gboolean paused_a = errands_task_item_get_paused(a);
  gboolean paused_b = errands_task_item_get_paused(b);
  if (paused_a != paused_b) return errands_ui_state_get_paused_at_bottom() ? paused_a - paused_b : paused_b - paused_a;

  // Fork: the chosen sort decides first; when two tasks are equal for it (same priority, same date...),
  // the manual order decides. So moving a task never switches to the manual sort.
  bool asc_order = errands_settings_get_sort_order(state.settings) == SORT_ORDER_ASC;
  int result = 0;
  switch (errands_settings_get_sort_by(state.settings)) {
  case SORT_TYPE_CREATION_DATE: {
    icalcomponent *td_a = errands_task_item_get_ical(a);
    icalcomponent *td_b = errands_task_item_get_ical(b);
    icaltimetype creation_date_a = errands_data_get_created(asc_order ? td_b : td_a);
    icaltimetype creation_date_b = errands_data_get_created(asc_order ? td_a : td_b);
    result = icaltime_compare(creation_date_b, creation_date_a);
  } break;
  case SORT_TYPE_DUE_DATE: {
    // Fork: descending = latest date first, ascending = earliest first. Tasks without date always last.
    icaltimetype due_a = errands_task_item_get_dtend(a);
    icaltimetype due_b = errands_task_item_get_dtend(b);
    bool null_a = icaltime_is_null_time(due_a);
    bool null_b = icaltime_is_null_time(due_b);
    if (null_a != null_b) result = null_a - null_b;
    else if (!null_a) result = asc_order ? icaltime_compare(due_a, due_b) : icaltime_compare(due_b, due_a);
  } break;
  case SORT_TYPE_PRIORITY: {
    // Fork: iCalendar priority is 1 (highest) to 9 (lowest), 0 means "no priority".
    // Tasks without priority always go last, like tasks without date.
    gint prio_a = (gint)errands_task_item_get_priority(a);
    gint prio_b = (gint)errands_task_item_get_priority(b);
    bool none_a = prio_a == 0;
    bool none_b = prio_b == 0;
    if (none_a != none_b) result = none_a - none_b;
    else if (!none_a) result = asc_order ? prio_b - prio_a : prio_a - prio_b;
  } break;
  case SORT_TYPE_START_DATE: {
    // Fork: descending = latest date first, ascending = earliest first. Tasks without date always last.
    icaltimetype start_a = errands_task_item_get_dtstart(a);
    icaltimetype start_b = errands_task_item_get_dtstart(b);
    bool null_a = icaltime_is_null_time(start_a);
    bool null_b = icaltime_is_null_time(start_b);
    if (null_a != null_b) result = null_a - null_b;
    else if (!null_a) result = asc_order ? icaltime_compare(start_a, start_b) : icaltime_compare(start_b, start_a);
  } break;
  default: break;
  }
  if (result != 0) return result;
  return tie_break(a, b);
}

// Fork: the row is kept alive (reference) until the idle callback runs: it could be freed in between
// (list switched, filter changed...), which crashed the app
static void __expand_all_visible_rows_idle_cb(GtkTreeListRow *row) {
  gtk_tree_list_row_set_expanded(row, true);
  g_object_unref(row);
}

static void __expand_all_visible_rows(ErrandsTaskList *self) {
  GListModel *model = G_LIST_MODEL(gtk_list_view_get_model(GTK_LIST_VIEW(self->list_view)));
  bool expanded_any = false;
  for (guint i = 0; i < g_list_model_get_n_items(model); i++) {
    g_autoptr(GObject) obj = g_list_model_get_item(model, i);
    if (GTK_IS_TREE_LIST_ROW(obj)) {
      GtkTreeListRow *row = GTK_TREE_LIST_ROW(obj);
      if (gtk_tree_list_row_is_expandable(row) && !gtk_tree_list_row_get_expanded(row)) {
        g_idle_add_once((GSourceOnceFunc)__expand_all_visible_rows_idle_cb, g_object_ref(row));
        expanded_any = true;
      }
    }
  }
  // If we expanded something, schedule another check to expand newly visible rows
  if (expanded_any) g_idle_add_once((GSourceOnceFunc)__expand_all_visible_rows, self);
}

// ---------- TASKS LIST ---------- //

static void on_setup_item_cb(GtkSignalListItemFactory *self, GtkListItem *list_item) {
  ErrandsTask *task = errands_task_new();
  gtk_list_item_set_child(list_item, GTK_WIDGET(task));
}

static void on_bind_item_cb(GtkSignalListItemFactory *self, GtkListItem *list_item) {
  GtkTreeListRow *row = gtk_list_item_get_item(list_item);
  ErrandsTask *task = ERRANDS_TASK(gtk_list_item_get_child(list_item));
  gtk_tree_expander_set_list_row(GTK_TREE_EXPANDER(task->expander), row);
  g_autoptr(ErrandsTaskItem) item = gtk_tree_list_row_get_item(row);
  errands_task_set_item(task, item);
}

static void on_unbind_item_cb(GtkSignalListItemFactory *self, GtkListItem *list_item) {
  ErrandsTask *task = ERRANDS_TASK(gtk_list_item_get_child(list_item));
  errands_task_unbind_item(task);
}

// ---------- ACTIONS ---------- //

static void on_action_add_task_cb(GSimpleAction *action, GVariant *param, ErrandsTaskList *self) {
  if (!self->item) return;
  // Get text
  const char *new_text = NULL;
  g_object_get(self->buffer, "text", &new_text, NULL);
  g_autofree gchar *stripped = g_strstrip(g_strdup(new_text));
  const char *list_uid = self->item->uid;
  if (g_str_equal(stripped, "") || g_str_equal(list_uid, "")) return;

  g_autoptr(ErrandsTaskParser) p = errands_task_parser_parse(stripped);
  g_autoptr(ErrandsTaskItem) task = (ErrandsTaskItem *)errands_task_list_item_create_task(self->item, NULL, p->text);
  if (p->priority > 0) errands_task_item_set_priority(task, p->priority);
  for_range(i, 0, p->tags->len) {
    gchar *tag = g_ptr_array_index(p->tags, i);
    errands_task_item_add_tag(task, tag);
  }

  // Reset text
  g_object_set(self->buffer, "text", "", NULL);
  // Update UI
  errands_sidebar_task_list_update_counter(list_uid);
  errands_sidebar_update_filter_rows();
  g_message("Task List: Add task '%s' to task list '%s'", errands_task_item_get_uid(task), list_uid);
  errands_task_list_update(self);
  gtk_list_view_scroll_to(GTK_LIST_VIEW(self->list_view), 0, 0, NULL);
}

static void on_focus_entry_action_cb(GSimpleAction *action, GVariant *param, ErrandsTaskList *self) {
  gtk_widget_grab_focus(self->text_view);
}

static void on_action_export_finish_cb(GObject *obj, GAsyncResult *res, gpointer user_data) {
  g_autoptr(ErrandsTaskListItem) item = user_data;
  g_autoptr(GFile) f = gtk_file_dialog_save_finish(GTK_FILE_DIALOG(obj), res, NULL);
  if (!f || !item) return;
  g_autofree char *path = g_file_get_path(f);
  if (!path) {
    errands_window_add_toast(_("Export failed"), 2);
    return;
  }
  FILE *file = fopen(path, "w");
  if (!file) {
    errands_window_add_toast(_("Export failed"), 2);
    return;
  }
  const char *ical = icalcomponent_as_ical_string(item->ical);
  fprintf(file, "%s", ical);
  fclose(file);
  errands_window_add_toast(_("Exported"), 1);
  g_message("Export task list %s", item->uid);
}

static void on_action_export_cb(GSimpleAction *action, GVariant *param, ErrandsTaskList *self) {
  g_autoptr(GtkFileDialog) dialog = gtk_file_dialog_new();
  const char *filename = tmp_str_printf("%s.ics", self->item->uid);
  g_object_set(dialog, "initial-name", filename, NULL);
  gtk_file_dialog_save(dialog, GTK_WINDOW(state.main_window), NULL, (GAsyncReadyCallback)on_action_export_finish_cb,
                       g_object_ref(self->item));
}

static void on_action_rename_cb(GSimpleAction *action, GVariant *param, ErrandsTaskList *self) {
  errands_rename_list_dialog_show(errands_sidebar_find_list(self->item->uid));
}

static void on_action_delete_completed_cb(GSimpleAction *action, GVariant *param, ErrandsTaskList *self) {
  if (!self->item) return;
  gboolean deleted = errands_task_list_item_delete_completed(self->item);
  if (!deleted) {
    errands_window_add_toast(_("No tasks to delete"), 2);
    return;
  }
  errands_task_list_filter(self, GTK_FILTER_CHANGE_DIFFERENT);
  errands_window_add_toast(tmp_str_printf(_("Tasks deleted")), 2);
}

static void on_action_delete_cancelled_cb(GSimpleAction *action, GVariant *param, ErrandsTaskList *self) {
  if (!self->item) return;
  gboolean deleted = errands_task_list_item_delete_cancelled(self->item);
  if (!deleted) {
    errands_window_add_toast(_("No tasks to delete"), 2);
    return;
  }
  errands_task_list_filter(self, GTK_FILTER_CHANGE_DIFFERENT);
  errands_window_add_toast(tmp_str_printf(_("Tasks deleted")), 2);
}

static void on_action_delete_cb(GSimpleAction *action, GVariant *param, ErrandsTaskList *self) {
  errands_delete_list_dialog_show(errands_sidebar_find_list(self->item->uid));
}

// Fork: "Completed Tasks" menu section (show / hide all / hide main tasks only)
static void on_action_completed_filter_cb(GSimpleAction *action, GVariant *param, ErrandsTaskList *self) {
  g_simple_action_set_state(action, param);
  ErrandsStatusFilter value = status_filter_from_string(g_variant_get_string(param, NULL));
  self->completed_filter = value;
  errands_ui_state_set_completed_filter(value);
  // Keep the original boolean setting in sync (shown = "show", anything else = hidden)
  errands_settings_set_show_completed(state.settings, value == ERRANDS_STATUS_FILTER_SHOW);
  // Fork: "Hide All" <-> "Hide Main Tasks Only" doesn't change the setting: tell the tasks anyway,
  // so they show or hide their expand arrow
  g_object_notify(G_OBJECT(state.settings), "show-completed");
  gtk_filter_changed(self->tree_filter, GTK_FILTER_CHANGE_DIFFERENT);
  errands_task_list_update(self);
}

// Fork: "Cancelled Tasks" menu section (show / hide all / hide main tasks only)
static void on_action_cancelled_filter_cb(GSimpleAction *action, GVariant *param, ErrandsTaskList *self) {
  g_simple_action_set_state(action, param);
  ErrandsStatusFilter value = status_filter_from_string(g_variant_get_string(param, NULL));
  self->cancelled_filter = value;
  errands_ui_state_set_cancelled_filter(value);
  errands_settings_set_show_cancelled(state.settings, value == ERRANDS_STATUS_FILTER_SHOW);
  // Fork: "Hide All" <-> "Hide Main Tasks Only" doesn't change the setting: tell the tasks anyway,
  // so they show or hide their expand arrow
  g_object_notify(G_OBJECT(state.settings), "show-cancelled");
  gtk_filter_changed(self->tree_filter, GTK_FILTER_CHANGE_DIFFERENT);
  errands_task_list_update(self);
}

// Fork: "Show Active Tasks Only" menu item
static void on_action_active_only_cb(GSimpleAction *action, GVariant *param, ErrandsTaskList *self) {
  g_simple_action_set_state(action, param);
  self->active_only = g_variant_get_boolean(param);
  errands_ui_state_set_active_only(self->active_only);
  gtk_filter_changed(self->tree_filter, GTK_FILTER_CHANGE_DIFFERENT);
  errands_task_list_update(self);
}

// Fork: "Show Paused Tasks Only" menu item
static void on_action_paused_only_cb(GSimpleAction *action, GVariant *param, ErrandsTaskList *self) {
  g_simple_action_set_state(action, param);
  self->paused_only = g_variant_get_boolean(param);
  errands_ui_state_set_paused_only(self->paused_only);
  gtk_filter_changed(self->tree_filter, GTK_FILTER_CHANGE_DIFFERENT);
  errands_task_list_update(self);
}

// Fork: "Show All" menu item: uncheck "Show Active Tasks Only" and "Show Paused Tasks Only"
static void on_action_show_all_tasks_cb(GSimpleAction *action, GVariant *param, ErrandsTaskList *self) {
  self->active_only = FALSE;
  self->paused_only = FALSE;
  if (self->active_only_action) g_simple_action_set_state(self->active_only_action, g_variant_new_boolean(FALSE));
  if (self->paused_only_action) g_simple_action_set_state(self->paused_only_action, g_variant_new_boolean(FALSE));
  errands_ui_state_set_active_only(FALSE);
  errands_ui_state_set_paused_only(FALSE);
  gtk_filter_changed(self->tree_filter, GTK_FILTER_CHANGE_DIFFERENT);
  errands_task_list_update(self);
}

// ---------- FORK: MANUAL ORDER ---------- //

static int sort_func_ptr_cb(gconstpointer a, gconstpointer b, gpointer self) {
  return sort_func(*(ErrandsTaskItem **)a, *(ErrandsTaskItem **)b, self);
}

static int manual_order_ptr_cb(gconstpointer a, gconstpointer b) {
  gint64 order_a = errands_task_item_get_manual_order(*(ErrandsTaskItem **)a);
  gint64 order_b = errands_task_item_get_manual_order(*(ErrandsTaskItem **)b);
  return (order_a > order_b) - (order_a < order_b);
}

// Copy the tasks of a model into an array (with references)
static GPtrArray *model_to_array(GListModel *model) {
  GPtrArray *array = g_ptr_array_new_with_free_func(g_object_unref);
  for (guint i = 0; i < g_list_model_get_n_items(model); i++) g_ptr_array_add(array, g_list_model_get_item(model, i));
  return array;
}

// Save the order shown by the current sort (date, priority...) as the manual order, for a group of sibling
// tasks and all their sub-tasks. So switching to the manual sort keeps the list as the user sees it.
static void capture_current_order(ErrandsTaskList *self, GListModel *group) {
  g_autoptr(GPtrArray) tasks = model_to_array(group);
  g_ptr_array_sort_with_data(tasks, sort_func_ptr_cb, self);
  for (guint i = 0; i < tasks->len; i++) {
    ErrandsTaskItem *task = g_ptr_array_index(tasks, i);
    errands_task_item_set_manual_order(task, i);
    capture_current_order(self, errands_task_item_get_children_model(task));
  }
}

// Fork: before moving a task with another sort than "Manual", save the order currently shown for its siblings
// as their manual order. The chosen sort is kept: the manual order only breaks ties (see sort_func).
static void prepare_manual_order(ErrandsTaskList *self, GListModel *group) {
  if (errands_settings_get_sort_by(state.settings) == SORT_TYPE_MANUAL) return;
  capture_current_order(self, group);
}

void errands_task_list_reorder(ErrandsTaskList *self, ErrandsTaskItem *item, ErrandsTaskItem *target, gboolean after) {
  if (!item || !target || item == target) return;
  GListModel *group = G_LIST_MODEL(errands_task_item_get_parent_model(target));
  if (G_LIST_MODEL(errands_task_item_get_parent_model(item)) != group) return; // Not siblings
  prepare_manual_order(self, group);
  // Siblings in their current manual order, without the moved task
  g_autoptr(GPtrArray) tasks = model_to_array(group);
  g_ptr_array_sort(tasks, manual_order_ptr_cb);
  guint idx = 0;
  if (g_ptr_array_find(tasks, item, &idx)) g_ptr_array_remove_index(tasks, idx);
  // Insert it next to the target, then number everything again
  if (!g_ptr_array_find(tasks, target, &idx)) return;
  g_ptr_array_insert(tasks, after ? (gint)idx + 1 : (gint)idx, g_object_ref(item));
  for (guint i = 0; i < tasks->len; i++) errands_task_item_set_manual_order(g_ptr_array_index(tasks, i), i);
  errands_task_list_sort(self, GTK_SORTER_CHANGE_DIFFERENT);
  g_message("Task List: Moved task '%s' %s '%s'", errands_task_item_get_uid(item), after ? "after" : "before",
            errands_task_item_get_uid(target));
}

void errands_task_list_move_task(ErrandsTaskList *self, ErrandsTaskItem *item, int direction) {
  // Find the task in the list as shown (sorted and filtered)
  GListModel *model = G_LIST_MODEL(self->tree_filter_model);
  gint n = (gint)g_list_model_get_n_items(model);
  gint pos = -1;
  guint depth = 0;
  for (gint i = 0; i < n; i++) {
    g_autoptr(GtkTreeListRow) row = g_list_model_get_item(model, i);
    g_autoptr(ErrandsTaskItem) row_item = gtk_tree_list_row_get_item(row);
    if (row_item != item) continue;
    pos = i;
    depth = gtk_tree_list_row_get_depth(row);
    break;
  }
  if (pos < 0) return;
  // Nearest visible sibling above / below. Deeper rows (sub-tasks) are skipped;
  // a shallower row means we left the parent: no sibling in that direction.
  ErrandsTaskItem *neighbor = NULL;
  for (gint i = pos + (direction < 0 ? -1 : 1); i >= 0 && i < n; i += (direction < 0 ? -1 : 1)) {
    g_autoptr(GtkTreeListRow) row = g_list_model_get_item(model, i);
    guint row_depth = gtk_tree_list_row_get_depth(row);
    if (row_depth < depth) break;
    if (row_depth > depth) continue;
    g_autoptr(ErrandsTaskItem) row_item = gtk_tree_list_row_get_item(row);
    // On the "All" page, top-level tasks of other lists are not siblings
    if (errands_task_item_get_parent_model(row_item) == errands_task_item_get_parent_model(item)) neighbor = row_item;
    break;
  }
  if (!neighbor) return;
  errands_task_list_reorder(self, item, neighbor, direction > 0);
}

// ---------- FORK: EXPANDED / COLLAPSED STATE ---------- //

// Does this task have at least one sub-task?
static inline gboolean item_has_children(ErrandsTaskItem *item) {
  return g_list_model_get_n_items(errands_task_item_get_children_model(item)) > 0;
}

// Is at least one task with sub-tasks currently collapsed?
static gboolean any_row_collapsed(ErrandsTaskList *self, gboolean *has_parent_rows) {
  GListModel *model = G_LIST_MODEL(self->tree_model);
  if (has_parent_rows) *has_parent_rows = false;
  for (guint i = 0; i < g_list_model_get_n_items(model); i++) {
    g_autoptr(GtkTreeListRow) row = g_list_model_get_item(model, i);
    g_autoptr(ErrandsTaskItem) item = gtk_tree_list_row_get_item(row);
    if (!item_has_children(item)) continue;
    if (has_parent_rows) *has_parent_rows = true;
    if (!gtk_tree_list_row_get_expanded(row)) return true;
  }
  return false;
}

// Update the "expand / collapse all" button: arrow icon and tooltip show what a click will do.
// The button is disabled when no task in the list has sub-tasks.
static void update_expand_all_btn(ErrandsTaskList *self) {
  gboolean has_parent_rows = false;
  gboolean collapsed = any_row_collapsed(self, &has_parent_rows);
  gtk_widget_set_sensitive(self->expand_all_btn, has_parent_rows);
  gtk_button_set_icon_name(GTK_BUTTON(self->expand_all_btn),
                           collapsed ? "errands-down-symbolic" : "errands-up-symbolic");
  gtk_widget_set_tooltip_text(self->expand_all_btn, collapsed ? _("Expand All Tasks") : _("Collapse All Tasks"));
}

static gboolean update_expand_all_btn_idle_cb(ErrandsTaskList *self) {
  self->expand_btn_update_id = 0;
  update_expand_all_btn(self);
  return G_SOURCE_REMOVE;
}

// Update the button once, at the next idle time (many rows can change at once)
static void schedule_update_expand_all_btn(ErrandsTaskList *self) {
  if (self->expand_btn_update_id) return;
  self->expand_btn_update_id = g_idle_add((GSourceFunc)update_expand_all_btn_idle_cb, self);
}

// The user expanded or collapsed a task: remember it
static void on_row_expanded_cb(GtkTreeListRow *row, GParamSpec *pspec, ErrandsTaskList *self) {
  // Don't remember automatic expansions (restoring, search results, "Today" page)
  if (!self->restoring_expand && !self->search_query && self->page != ERRANDS_TASK_LIST_PAGE_TODAY) {
    g_autoptr(ErrandsTaskItem) item = gtk_tree_list_row_get_item(row);
    errands_ui_state_set_collapsed(errands_task_item_get_uid(item), !gtk_tree_list_row_get_expanded(row));
  }
  schedule_update_expand_all_btn(self);
}

// Listen to expand / collapse changes of a row (only once per row)
static void track_row(ErrandsTaskList *self, GtkTreeListRow *row) {
  if (g_object_get_data(G_OBJECT(row), "errands-tracked")) return;
  g_object_set_data(G_OBJECT(row), "errands-tracked", GINT_TO_POINTER(1));
  g_signal_connect_object(row, "notify::expanded", G_CALLBACK(on_row_expanded_cb), self, 0);
}

// Expand every task that the user did not collapse
static void restore_expanded_rows(ErrandsTaskList *self) {
  g_clear_handle_id(&self->expand_restore_id, g_source_remove);
  self->restoring_expand = true;
  GListModel *model = G_LIST_MODEL(self->tree_model);
  // The list grows while rows are expanded, so the new sub-task rows are visited too
  for (guint i = 0; i < g_list_model_get_n_items(model); i++) {
    g_autoptr(GtkTreeListRow) row = g_list_model_get_item(model, i);
    track_row(self, row);
    if (gtk_tree_list_row_get_expanded(row) || !gtk_tree_list_row_is_expandable(row)) continue;
    g_autoptr(ErrandsTaskItem) item = gtk_tree_list_row_get_item(row);
    // The "Today" page always shows everything
    if (self->page == ERRANDS_TASK_LIST_PAGE_TODAY || !errands_ui_state_is_collapsed(errands_task_item_get_uid(item)))
      gtk_tree_list_row_set_expanded(row, true);
  }
  self->restoring_expand = false;
  update_expand_all_btn(self);
}

// Collapse again the tasks that the user collapsed (e.g. after a search expanded everything)
static void reapply_collapsed_rows(ErrandsTaskList *self) {
  self->restoring_expand = true;
  GListModel *model = G_LIST_MODEL(self->tree_model);
  // Backwards, so collapsing a task doesn't shift the rows still to visit
  for (guint i = g_list_model_get_n_items(model); i > 0; i--) {
    g_autoptr(GtkTreeListRow) row = g_list_model_get_item(model, i - 1);
    if (!gtk_tree_list_row_get_expanded(row)) continue;
    g_autoptr(ErrandsTaskItem) item = gtk_tree_list_row_get_item(row);
    if (errands_ui_state_is_collapsed(errands_task_item_get_uid(item))) gtk_tree_list_row_set_expanded(row, false);
  }
  self->restoring_expand = false;
  restore_expanded_rows(self);
}

static gboolean restore_expanded_rows_idle_cb(ErrandsTaskList *self) {
  self->expand_restore_id = 0;
  restore_expanded_rows(self);
  return G_SOURCE_REMOVE;
}

// Rows were added or removed (list switched, task added, sync...):
// restore the remembered expanded state of the new rows at the next idle time
static void on_tree_model_items_changed_cb(GListModel *model, guint position, guint removed, guint added,
                                           ErrandsTaskList *self) {
  if (self->restoring_expand) return;
  if (added == 0) {
    schedule_update_expand_all_btn(self);
    return;
  }
  if (self->expand_restore_id) return;
  self->expand_restore_id = g_idle_add((GSourceFunc)restore_expanded_rows_idle_cb, self);
}

// Fork: "expand / collapse all" button.
// Expands everything if at least one task is collapsed, otherwise collapses everything.
// The new state of every task is remembered.
static void on_action_toggle_expand_all_cb(GSimpleAction *action, GVariant *param, ErrandsTaskList *self) {
  GListModel *model = G_LIST_MODEL(self->tree_model);
  gboolean expand = any_row_collapsed(self, NULL);
  self->restoring_expand = true;
  if (expand) {
    // Forwards: expanding a task adds its sub-tasks right after it, they get visited next
    for (guint i = 0; i < g_list_model_get_n_items(model); i++) {
      g_autoptr(GtkTreeListRow) row = g_list_model_get_item(model, i);
      track_row(self, row);
      g_autoptr(ErrandsTaskItem) item = gtk_tree_list_row_get_item(row);
      errands_ui_state_set_collapsed(errands_task_item_get_uid(item), false);
      if (gtk_tree_list_row_is_expandable(row)) gtk_tree_list_row_set_expanded(row, true);
    }
  } else {
    // Backwards: deepest tasks first, so every level is remembered as collapsed
    for (guint i = g_list_model_get_n_items(model); i > 0; i--) {
      g_autoptr(GtkTreeListRow) row = g_list_model_get_item(model, i - 1);
      g_autoptr(ErrandsTaskItem) item = gtk_tree_list_row_get_item(row);
      if (!item_has_children(item)) continue;
      errands_ui_state_set_collapsed(errands_task_item_get_uid(item), true);
      gtk_tree_list_row_set_expanded(row, false);
    }
  }
  self->restoring_expand = false;
  update_expand_all_btn(self);
}

static void on_action_sort_order_cb(GSimpleAction *action, GVariant *param, ErrandsTaskList *self) {
  g_simple_action_set_state(action, param);
  const char *new = g_variant_get_string(param, NULL);
  ErrandsSettingsSortOrder order = g_str_equal(new, "desc") ? SORT_ORDER_DESC : SORT_ORDER_ASC;
  errands_settings_set_sort_order(state.settings, order);
  errands_task_list_sort(state.main_window->task_list, GTK_SORTER_CHANGE_INVERTED);
  g_message("Task List: Set sort order: %s", new);
}

static void on_action_sort_by_cb(GSimpleAction *action, GVariant *param, ErrandsTaskList *self) {
  g_simple_action_set_state(action, param);
  const char *new = g_variant_get_string(param, NULL);
  ErrandsSettingsSortType by = SORT_TYPE_CREATION_DATE;
  if (g_str_equal(new, "created")) by = SORT_TYPE_CREATION_DATE;
  else if (g_str_equal(new, "start")) by = SORT_TYPE_START_DATE;
  else if (g_str_equal(new, "due")) by = SORT_TYPE_DUE_DATE;
  else if (g_str_equal(new, "priority")) by = SORT_TYPE_PRIORITY;
  else if (g_str_equal(new, "manual")) by = SORT_TYPE_MANUAL; // Fork
  errands_settings_set_sort_by(state.settings, by);
  errands_task_list_sort(state.main_window->task_list, GTK_SORTER_CHANGE_DIFFERENT);
}

// ---------- PRINTING ---------- //

#define FONT_SIZE      12
#define LINE_HEIGHT    20
#define LINES_PER_PAGE 40

// Function to calculate number of pages and handle pagination
static void begin_print(GtkPrintOperation *operation, GtkPrintContext *context, gpointer user_data) {
  GString *str = user_data;
  const char *text = str->str;
  size_t num_lines = 0;
  char c;
  size_t len = 0;
  for (size_t i = 0; i < strlen(text); i++) {
    c = text[i];
    if (c == '\n') {
      num_lines++;
      len = 0;
      continue;
    }
    if (len > 73 && c != '\n') {
      num_lines++;
      len = 0;
    }
    len++;
  }
  const size_t total_pages = (num_lines + LINES_PER_PAGE - 1) / LINES_PER_PAGE;
  gtk_print_operation_set_n_pages(operation, total_pages);
}

// Function to draw the text, handling LINES_PER_PAGE
static void print_draw_page(GtkPrintOperation *operation, GtkPrintContext *context, int page_nr, gpointer user_data) {
  cairo_t *cr = gtk_print_context_get_cairo_context(context);
  GString *str = user_data;
  const char *text = str->str;
  // Set the font to monospace and size to 12
  cairo_select_font_face(cr, "Monospace", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
  cairo_set_font_size(cr, FONT_SIZE);
  // Split the text into lines
  g_autofree gchar *text_copy = g_strdup(text); // Duplicate text to safely tokenize
  char *line = strtok(text_copy, "\n");
  // Calculate the start and end lines for the current page
  size_t start_line = page_nr * LINES_PER_PAGE;
  size_t end_line = start_line + LINES_PER_PAGE;
  const uint8_t x = 10; // Starting x position
  double y = 10;        // Starting y position for the first line
  // Iterate over each line and draw it if it belongs to the current page
  size_t current_line = 0;
  while (line) {
    if (current_line >= start_line && current_line < end_line) {
      cairo_move_to(cr, x, y);   // Move to the next line's position
      cairo_show_text(cr, line); // Draw the current line
      y += LINE_HEIGHT;          // Move down for the next line (LINE_HEIGHT between lines)
    }
    current_line++;
    line = strtok(NULL, "\n"); // Get the next line
  }
  // Ensure everything is drawn
  cairo_stroke(cr);
}

static void start_print(GString *str) {
  g_autoptr(GtkPrintOperation) print = gtk_print_operation_new();
  g_signal_connect(print, "draw-page", G_CALLBACK(print_draw_page), (gpointer)str);
  g_signal_connect(print, "begin-print", G_CALLBACK(begin_print), (gpointer)str);
  GtkPrintOperationResult result =
      gtk_print_operation_run(print, GTK_PRINT_OPERATION_ACTION_PRINT_DIALOG, GTK_WINDOW(state.main_window), NULL);
  if (result == GTK_PRINT_OPERATION_RESULT_ERROR) g_message("An error occurred during the print operation");
  else if (result == GTK_PRINT_OPERATION_RESULT_APPLY) g_message("Print operation successful");
}

static void on_action_print_cb(GSimpleAction *action, GVariant *param, ErrandsTaskList *self) {
  if (!self->item) return;
  g_autoptr(GString) str = g_string_new(tmp_str_printf("%s\n\n", self->item->title));
  for_range(i, 0, g_list_model_get_n_items(G_LIST_MODEL(self->item->tasks))) {
    g_autoptr(ErrandsTaskItem) item = g_list_model_get_item(G_LIST_MODEL(self->item->tasks), i);
    errands_task_item_print(item, str, 0, 73);
  }
  start_print(str);
}

// ---------- PUBLIC FUNCTIONS ---------- //

static gboolean refilter_today_idle_cb(ErrandsTaskList *self) {
  self->today_refilter_id = 0;
  gtk_filter_changed(self->today_filter, GTK_FILTER_CHANGE_DIFFERENT);
  errands_task_list_update(self);
  // Keep the "Today" counter in the sidebar in step with the list
  errands_sidebar_update_filter_rows();
  return G_SOURCE_REMOVE;
}

void errands_task_list_refilter_today(ErrandsTaskList *self) {
  if (!self || !self->today_filter) return;
  // Coalesce bursts of changes (e.g. a sync updating many tasks) into one refilter
  if (self->today_refilter_id) return;
  self->today_refilter_id = g_idle_add((GSourceFunc)refilter_today_idle_cb, self);
}

void errands_task_list_update(ErrandsTaskList *self) {
  const char *title = NULL;
  switch (self->page) {
  case ERRANDS_TASK_LIST_PAGE_ALL: {
    title = _("All Tasks");
    adw_window_title_set_subtitle(ADW_WINDOW_TITLE(self->title), "");
  } break;
  case ERRANDS_TASK_LIST_PAGE_TODAY: {
    title = _("Tasks for Today");
    adw_window_title_set_subtitle(ADW_WINDOW_TITLE(self->title), "");
  } break;
  case ERRANDS_TASK_LIST_PAGE_TASK_LIST: {
    title = self->item->title;
    g_autoptr(GPtrArray) tasks = vcalendar_to_array(self->item->ical);
    guint completed = 0, total = 0;
    for_range(i, 0, tasks->len) {
      icalcomponent *task = g_ptr_array_index(tasks, i);
      if (errands_data_get_deleted(task) || errands_data_get_cancelled(task)) continue;
      if (errands_data_is_completed(task)) completed++;
      total++;
    }
    const char *subtitle = tmp_str_printf(_("Completed: %d / %d"), completed, total) /* Fork: now translatable */;
    adw_window_title_set_subtitle(ADW_WINDOW_TITLE(self->title), subtitle);
  } break;
  }
  adw_window_title_set_title(ADW_WINDOW_TITLE(self->title), title);
  GListModel *model = G_LIST_MODEL(gtk_list_view_get_model(GTK_LIST_VIEW(self->list_view)));
  gtk_widget_set_visible(self->scrl, g_list_model_get_n_items(model) > 0);
}

typedef struct {
  GtkFilter *filter;
  GtkFilterChange change;
} _FilterCallbackData;

static _FilterCallbackData *__filter_cb_data_new(GtkFilter *filter, GtkFilterChange change) {
  _FilterCallbackData *cb_data = g_new0(_FilterCallbackData, 1);
  cb_data->filter = filter;
  cb_data->change = change;

  return cb_data;
}

static void __filter_cb(_FilterCallbackData *cb_data) {
  gtk_filter_changed(cb_data->filter, cb_data->change);
  g_free(cb_data);
}

typedef struct {
  ErrandsTaskList *self;
  GListModel *new_source_model;
} _ModelSwitchData;

static inline _ModelSwitchData *model_switch_data_new(ErrandsTaskList *self, GListModel *new_source_model) {
  _ModelSwitchData *data = g_new0(_ModelSwitchData, 1);
  data->self = self;
  data->new_source_model = new_source_model;
  return data;
}

static void switch_model_idle_cb(_ModelSwitchData *data) {
  gtk_filter_list_model_set_model(data->self->current_model, data->new_source_model);
  restore_expanded_rows(data->self); // Fork
  gtk_widget_set_visible(data->self->loading_page, false);
  errands_task_list_update(data->self);
  g_free(data);
}

void errands_task_list_show_today_tasks(ErrandsTaskList *self) {
  g_message("Task List: Show today tasks");
  self->item = NULL;
  self->page = ERRANDS_TASK_LIST_PAGE_TODAY;
  // Due dates may have changed since the filter last ran
  gtk_filter_changed(self->today_filter, GTK_FILTER_CHANGE_DIFFERENT);
  gtk_widget_set_visible(self->entry_box, false);
  gtk_widget_set_visible(self->menu_btn, false);
  _ModelSwitchData *data = model_switch_data_new(self, G_LIST_MODEL(self->today_model));
  gtk_widget_set_visible(self->loading_page, true);
  g_idle_add_once((GSourceOnceFunc)switch_model_idle_cb, data);
  __expand_all_visible_rows(self);
}

void errands_task_list_show_all_tasks(ErrandsTaskList *self) {
  self->item = NULL;
  self->page = ERRANDS_TASK_LIST_PAGE_ALL;
  gtk_widget_set_visible(self->entry_box, false);
  gtk_widget_set_visible(self->menu_btn, false);
  gtk_widget_set_visible(self->loading_page, true);
  _ModelSwitchData *data = model_switch_data_new(self, G_LIST_MODEL(self->all_tasks_model));
  g_idle_add_once((GSourceOnceFunc)switch_model_idle_cb, data);
  g_message("Task List: Show All Tasks");
}

void errands_task_list_show_task_list(ErrandsTaskList *self, ErrandsTaskListItem *item) {
  ErrandsTaskListItem *old_item = self->item;
  if (item == old_item) return;
  self->item = item;
  self->page = ERRANDS_TASK_LIST_PAGE_TASK_LIST;
  gtk_widget_set_visible(self->entry_box, true);
  gtk_widget_set_visible(self->menu_btn, true);
  gtk_widget_set_visible(self->loading_page, self->item->count >= 100 || !old_item || old_item->count >= 100);
  _ModelSwitchData *data = model_switch_data_new(self, G_LIST_MODEL(item->tasks));
  g_idle_add_once((GSourceOnceFunc)switch_model_idle_cb, data);
  g_message("Task List: Show task list %s", item->uid);
}

void errands_task_list_sort(ErrandsTaskList *self, GtkSorterChange change) {
  gtk_sorter_changed(GTK_SORTER(self->tree_sorter), change);
}

void errands_task_list_filter(ErrandsTaskList *self, GtkFilterChange change) {
  // Fork: a task's visibility now also depends on its parents, so always re-check everything
  change = GTK_FILTER_CHANGE_DIFFERENT;
  g_idle_add_once((GSourceOnceFunc)__filter_cb, __filter_cb_data_new(self->tree_filter, change));
}

// ---------- CALLBACKS ---------- //

static void on_buffer_changed_cb(ErrandsTaskList *self, GtkTextBuffer *buffer) {
  const char *text = NULL;
  g_object_get(buffer, "text", &text, NULL);
  g_simple_action_set_enabled(self->add_task_action, text && !g_str_equal(text, ""));
}

static void on_task_list_search_cb(ErrandsTaskList *self, GtkSearchEntry *entry) {
  const char *text = gtk_editable_get_text(GTK_EDITABLE(entry));
  // Clear previous query
  gboolean was_searching = self->search_query != NULL;
  g_clear_pointer(&self->search_query, g_free);
  // Only search when the query is at least 2 chars
  if (text && *text && strlen(text) >= 2) self->search_query = g_utf8_casefold(text, -1);
  g_message("Task List: Search '%s'", self->search_query ? self->search_query : "");
  if (self->search_query) {
    // Mark matching tasks (and their ancestors) across the entire tree
    for (guint i = 0; i < g_list_model_get_n_items(G_LIST_MODEL(self->current_model)); i++) {
      g_autoptr(ErrandsTaskItem) item = g_list_model_get_item(G_LIST_MODEL(self->current_model), i);
      task_match_search(item, self->search_query, false);
    }
  }
  gtk_filter_changed(self->tree_filter, GTK_FILTER_CHANGE_DIFFERENT);
  if (self->search_query) g_idle_add_once((GSourceOnceFunc)__expand_all_visible_rows, self);
  // Fork: search finished, collapse again the tasks the user had collapsed
  else if (was_searching) reapply_collapsed_rows(self);
}

static void on_listview_activate_cb(GtkListView *list_view, guint position) {
  g_autoptr(GtkTreeListRow) row = g_list_model_get_item(G_LIST_MODEL(gtk_list_view_get_model(list_view)), position);
  if (!row) return;
  if (GTK_IS_TREE_LIST_ROW(row)) gtk_tree_list_row_set_expanded(row, !gtk_tree_list_row_get_expanded(row));
}

static void on_show_properties_toggled_cb(ErrandsTaskList *self) {
  gboolean opened = adw_overlay_split_view_get_show_sidebar(self->overlay_split_view);
  adw_toolbar_view_set_top_bar_style(state.main_window->task_list->tb_view,
                                     opened ? ADW_TOOLBAR_RAISED_BORDER : ADW_TOOLBAR_FLAT);
  if (opened) return;
  errands_task_properties_close(self->properties);
}

// Fork: the planning button splits the page (planning at the top, tasks at the bottom) or hides the planning
static void on_planning_toggled_cb(ErrandsTaskList *self, GtkToggleButton *btn) {
  gboolean active = gtk_toggle_button_get_active(btn);
  g_message("Task List: %s planning", active ? "Show" : "Hide");
  gtk_widget_set_visible(self->split_planning, active);
  if (!active) {
    // Issue #8: opened from the planning page, and only the tasks are kept: select their list in the sidebar
    if (ERRANDS_PLANNING(self->split_planning)->split_from_page) {
      errands_planning_close_split();
      errands_sidebar_select_shown_list(self->item);
    }
    return;
  }
  ErrandsPlanning *planning = ERRANDS_PLANNING(self->split_planning);
  if (planning->split_from_page) errands_planning_show(planning);
  // Issue #12: start with the list shown below (all lists on the "All" and "Today" pages)
  else errands_planning_show_list(planning, self->item ? self->item->uid : NULL);
  // Half of the height for each part (the separator can then be moved by hand)
  int height = gtk_widget_get_height(GTK_WIDGET(self->tasks_paned));
  // Issue #8: this page was never shown yet: use the height of the page it replaces
  if (height <= 0) height = gtk_widget_get_height(GTK_WIDGET(state.main_window->content_stack));
  if (height > 0) gtk_paned_set_position(self->tasks_paned, height / 2);
}

static void on_filters_changed_cb(GObject *object, GParamSpec *pspec, ErrandsTaskList *self) {
  errands_task_list_refilter_today(self);
}
