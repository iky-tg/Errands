// Fork: planning view (weekly / monthly calendar of scheduled tasks)
// SPDX-License-Identifier: Zlib

#include "planning.h"
#include "config.h"
#include "data.h"
#include "planning-log.h"
#include "settings.h"
#include "state.h"
#include "task-item.h"
#include "task-list-item.h"
#include "sidebar.h"
#include "task-list.h"
#include "window.h"

#include <adwaita.h>
#include <glib/gi18n.h>

// What a drag does
enum {
  DRAG_MOVE,      // Whole bar: move start and end
  DRAG_START,     // Left edge: change the start only
  DRAG_END,       // Right edge: change the end only
};

// A task placed on the calendar: from day `start` to day `end` (julian days, inclusive)
typedef struct {
  ErrandsTaskItem *item;
  guint32 start;
  guint32 end;
  guint list_idx; // Index of its task list in task_lists_model (for the color)
  gint lane;      // Row inside a week, set while drawing each week
} PlanningEntry;

static void on_prev_clicked_cb(ErrandsPlanning *self);
static void on_next_clicked_cb(ErrandsPlanning *self);
static void on_today_clicked_cb(ErrandsPlanning *self);
static void on_view_toggled_cb(ErrandsPlanning *self, GtkToggleButton *btn);
static void on_list_selected_cb(ErrandsPlanning *self);
static void on_tasks_toggled_cb(ErrandsPlanning *self, GtkToggleButton *btn);
static void on_properties_toggled_cb(ErrandsPlanning *self);
static void on_map_cb(ErrandsPlanning *self);
static void on_bar_clicked_cb(GtkButton *bar, ErrandsPlanning *self);
static void on_bar_menu_cb(GtkGestureClick *gesture, int n_press, double x, double y, ErrandsPlanning *self);
static GdkContentProvider *on_drag_prepare_cb(GtkDragSource *source, double x, double y, ErrandsPlanning *self);
static void on_drag_begin_cb(GtkDragSource *source, GdkDrag *drag, ErrandsPlanning *self);
static gboolean on_drag_cancel_cb(GtkDragSource *source, GdkDrag *drag, GdkDragCancelReason reason, ErrandsPlanning *self);
static void on_drag_end_cb(GtkDragSource *source, GdkDrag *drag, gboolean delete_data, ErrandsPlanning *self);
static gboolean on_calendar_event_cb(GtkEventControllerLegacy *ctrl, GdkEvent *event, ErrandsPlanning *self);
static GdkDragAction on_drop_motion_cb(GtkDropTarget *target, double x, double y, ErrandsPlanning *self);
static void on_drop_leave_cb(GtkDropTarget *target, ErrandsPlanning *self);
static void setup_arrows(ErrandsPlanning *self);
static gboolean on_drop_cb(GtkDropTarget *target, const GValue *value, double x, double y, ErrandsPlanning *self);

// ---------- WIDGET TEMPLATE ---------- //

G_DEFINE_TYPE(ErrandsPlanning, errands_planning, ADW_TYPE_BREAKPOINT_BIN)

// All planning widgets (full page and split view), to redraw them when tasks change
static GSList *instances = NULL;

static void dispose(GObject *gobject) {
  ErrandsPlanning *self = ERRANDS_PLANNING(gobject);
  instances = g_slist_remove(instances, self);
  g_clear_handle_id(&self->refresh_id, g_source_remove);
  g_clear_handle_id(&self->arrow_timeout_id, g_source_remove);
  g_clear_pointer(&self->list_uids, g_ptr_array_unref);
  g_clear_pointer(&self->split_list_uid, g_free);
  gtk_widget_dispose_template(GTK_WIDGET(gobject), ERRANDS_TYPE_PLANNING);
  G_OBJECT_CLASS(errands_planning_parent_class)->dispose(gobject);
}

static void errands_planning_class_init(ErrandsPlanningClass *class) {
  G_OBJECT_CLASS(class)->dispose = dispose;
  GtkWidgetClass *wc = GTK_WIDGET_CLASS(class);
  g_type_ensure(ERRANDS_TYPE_TASK_PROPERTIES);
  gtk_widget_class_set_template_from_resource(wc, RESOURCE_PATH "/ui/planning.ui");
  gtk_widget_class_bind_template_child(wc, ErrandsPlanning, sidebar_btn);
  gtk_widget_class_bind_template_child(wc, ErrandsPlanning, period_label);
  gtk_widget_class_bind_template_child(wc, ErrandsPlanning, tasks_btn);
  gtk_widget_class_bind_template_child(wc, ErrandsPlanning, list_dropdown);
  gtk_widget_class_bind_template_child(wc, ErrandsPlanning, week_btn);
  gtk_widget_class_bind_template_child(wc, ErrandsPlanning, month_btn);
  gtk_widget_class_bind_template_child(wc, ErrandsPlanning, weekdays_box);
  gtk_widget_class_bind_template_child(wc, ErrandsPlanning, weeks_box);
  gtk_widget_class_bind_template_child(wc, ErrandsPlanning, weeks_overlay);
  gtk_widget_class_bind_template_child(wc, ErrandsPlanning, prev_arrow);
  gtk_widget_class_bind_template_child(wc, ErrandsPlanning, next_arrow);
  gtk_widget_class_bind_template_child(wc, ErrandsPlanning, overlay_split_view);
  gtk_widget_class_bind_template_child(wc, ErrandsPlanning, properties);
  gtk_widget_class_bind_template_child(wc, ErrandsPlanning, header_bar);
  gtk_widget_class_bind_template_callback(wc, on_prev_clicked_cb);
  gtk_widget_class_bind_template_callback(wc, on_next_clicked_cb);
  gtk_widget_class_bind_template_callback(wc, on_today_clicked_cb);
  gtk_widget_class_bind_template_callback(wc, on_view_toggled_cb);
  gtk_widget_class_bind_template_callback(wc, on_list_selected_cb);
  gtk_widget_class_bind_template_callback(wc, on_tasks_toggled_cb);
  gtk_widget_class_bind_template_callback(wc, on_properties_toggled_cb);
}

static void errands_planning_init(ErrandsPlanning *self) {
  self->month_view = TRUE;
  self->list_uids = g_ptr_array_new_with_free_func(g_free);
  g_date_clear(&self->anchor, 1);
  g_date_set_time_t(&self->anchor, time(NULL));
  gtk_widget_init_template(GTK_WIDGET(self));

  // Weekday names (Monday first), in the user's language
  GDate d;
  g_date_clear(&d, 1);
  g_date_set_dmy(&d, 1, G_DATE_JANUARY, 2024); // A Monday
  for (int i = 0; i < 7; i++) {
    char buf[64];
    g_date_strftime(buf, sizeof(buf), "%a", &d);
    GtkWidget *label = gtk_label_new(buf);
    gtk_widget_add_css_class(label, "dim-label");
    gtk_widget_add_css_class(label, "caption-heading");
    gtk_box_append(GTK_BOX(self->weekdays_box), label);
    g_date_add_days(&d, 1);
  }

  setup_arrows(self);
  // Issue #10: know when a mouse button is down, to not redraw the calendar under it
  GtkEventController *events = gtk_event_controller_legacy_new();
  gtk_event_controller_set_propagation_phase(events, GTK_PHASE_CAPTURE);
  g_signal_connect(events, "event", G_CALLBACK(on_calendar_event_cb), self);
  gtk_widget_add_controller(self->weeks_box, events);
  instances = g_slist_prepend(instances, self);
  g_signal_connect(self, "map", G_CALLBACK(on_map_cb), NULL);
  g_message("Planning: Created");
}

// ---------- PRIVATE FUNCTIONS ---------- //

// Which planning it is, for the log
static const char *planning_name(ErrandsPlanning *self) { return self->external_properties ? "split" : "page"; }

// Convert a task date to a julian day. Returns 0 if there is no date.
static guint32 ical_to_julian(icaltimetype t) {
  if (icaltime_is_null_time(t) || !g_date_valid_dmy(t.day, t.month, t.year)) return 0;
  GDate d;
  g_date_clear(&d, 1);
  g_date_set_dmy(&d, t.day, t.month, t.year);
  return g_date_get_julian(&d);
}

static gboolean list_is_shown(ErrandsPlanning *self, ErrandsTaskListItem *list) {
  guint selected = gtk_drop_down_get_selected(GTK_DROP_DOWN(self->list_dropdown));
  if (selected == GTK_INVALID_LIST_POSITION || selected >= self->list_uids->len) return TRUE;
  const char *uid = g_ptr_array_index(self->list_uids, selected);
  return !uid || g_str_equal(uid, list->uid);
}

// Add the task and its sub-tasks to `entries` if they have a date
static void collect_tasks(GListModel *tasks, guint list_idx, GArray *entries) {
  for (guint i = 0; i < g_list_model_get_n_items(tasks); i++) {
    g_autoptr(ErrandsTaskItem) item = g_list_model_get_item(tasks, i);
    icalcomponent *ical = errands_task_item_get_ical(item);
    if (ical && errands_data_get_deleted(ical)) continue;
    // Completed and cancelled tasks (and their sub-tasks) are not planned anymore
    if (errands_task_item_get_completed(item) || errands_task_item_get_cancelled(item)) continue;
    guint32 start = ical_to_julian(errands_task_item_get_dtstart(item));
    guint32 end = ical_to_julian(errands_task_item_get_dtend(item));
    if (start || end) {
      if (!start) start = end;
      if (!end) end = start;
      if (end < start) {
        guint32 tmp = start;
        start = end;
        end = tmp;
      }
      PlanningEntry e = {.item = g_object_ref(item), .start = start, .end = end, .list_idx = list_idx, .lane = -1};
      g_array_append_val(entries, e);
    }
    collect_tasks(errands_task_item_get_children_model(item), list_idx, entries);
  }
}

static void clear_entry(PlanningEntry *e) { g_clear_object(&e->item); }

// Earlier start first, then longer task first
static gint compare_entries(gconstpointer a, gconstpointer b) {
  const PlanningEntry *ea = a, *eb = b;
  if (ea->start != eb->start) return ea->start < eb->start ? -1 : 1;
  guint32 la = ea->end - ea->start, lb = eb->end - eb->start;
  if (la != lb) return la > lb ? -1 : 1;
  return g_utf8_collate(errands_task_item_get_title(ea->item), errands_task_item_get_title(eb->item));
}

// One CSS class per task list (light background with the list color on the left),
// and one per task color (same look as the task cards in the lists).
// Issue #11: these styles apply to the whole app, so all the plannings share them, and the colors met before are kept.
// With one set of styles per planning, the list colors of one replaced the task colors of the other.
static void update_colors(GHashTable *task_colors) {
  static GtkCssProvider *provider = NULL;
  static GHashTable *known_colors = NULL;
  static char *loaded_css = NULL;
  if (!provider) {
    provider = gtk_css_provider_new();
    gtk_style_context_add_provider_for_display(gdk_display_get_default(), GTK_STYLE_PROVIDER(provider),
                                               GTK_STYLE_PROVIDER_PRIORITY_APPLICATION + 1);
    known_colors = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
  }
  GHashTableIter iter;
  gpointer key;
  g_hash_table_iter_init(&iter, task_colors);
  while (g_hash_table_iter_next(&iter, &key, NULL)) g_hash_table_add(known_colors, g_strdup(key));

  g_autoptr(GString) css = g_string_new("");
  GListModel *lists = G_LIST_MODEL(task_lists_model);
  for (guint i = 0; i < g_list_model_get_n_items(lists); i++) {
    g_autoptr(ErrandsTaskListItem) list = g_list_model_get_item(lists, i);
    if (list->color.alpha <= 0) continue; // No color: the default style is used
    g_string_append_printf(css,
                           ".planning-list-%u { background-color: rgba(%d,%d,%d,0.35); "
                           "border-left: 3px solid rgb(%d,%d,%d); }\n",
                           i, (int)(list->color.red * 255), (int)(list->color.green * 255), (int)(list->color.blue * 255),
                           (int)(list->color.red * 255), (int)(list->color.green * 255), (int)(list->color.blue * 255));
  }
  // Task colors come after the list colors, so they win
  g_hash_table_iter_init(&iter, known_colors);
  while (g_hash_table_iter_next(&iter, &key, NULL)) {
    GdkRGBA rgba;
    if (!gdk_rgba_parse(&rgba, key)) continue;
    int r = (int)(rgba.red * 255), g = (int)(rgba.green * 255), b = (int)(rgba.blue * 255);
    double brightness = (rgba.red * 0.299) + (rgba.green * 0.587) + (rgba.blue * 0.114);
    g_string_append_printf(css,
                           ".planning-color-%02X%02X%02X { background-color: rgb(%d,%d,%d); color: %s; "
                           "border-left: none; }\n",
                           r, g, b, r, g, b, brightness < 0.6 ? "white" : "black");
  }
  if (g_strcmp0(css->str, loaded_css) == 0) return;
  gtk_css_provider_load_from_string(provider, css->str);
  g_free(loaded_css);
  loaded_css = g_strdup(css->str);
}

// Issue #12: above the task list, the planning has its own list. Opened from the planning page (issue #8),
// it follows the choice of that page.
static gboolean has_own_list(ErrandsPlanning *self) { return self->external_properties && !self->split_from_page; }

// Fill the dropdown with "All Lists" and the task lists, keeping the current choice
static void update_dropdown(ErrandsPlanning *self) {
  // The list chosen last time (also after a restart), "" for all lists
  g_autofree char *current = g_strdup(has_own_list(self) ? self->split_list_uid
                                                        : errands_settings_get_planning_list_uid(state.settings));
  if (current && !*current) g_clear_pointer(&current, g_free);

  g_ptr_array_set_size(self->list_uids, 0);
  GtkStringList *names = gtk_string_list_new(NULL);
  gtk_string_list_append(names, _("All Lists"));
  g_ptr_array_add(self->list_uids, NULL);
  guint new_selected = 0;
  GListModel *lists = G_LIST_MODEL(task_lists_model);
  for (guint i = 0; i < g_list_model_get_n_items(lists); i++) {
    g_autoptr(ErrandsTaskListItem) list = g_list_model_get_item(lists, i);
    if (errands_data_get_deleted(list->ical)) continue;
    gtk_string_list_append(names, list->title ? list->title : "");
    g_ptr_array_add(self->list_uids, g_strdup(list->uid));
    if (current && g_str_equal(current, list->uid)) new_selected = self->list_uids->len - 1;
  }
  self->updating_dropdown = TRUE;
  gtk_drop_down_set_model(GTK_DROP_DOWN(self->list_dropdown), G_LIST_MODEL(names));
  gtk_drop_down_set_selected(GTK_DROP_DOWN(self->list_dropdown), new_selected);
  self->updating_dropdown = FALSE;
  g_object_unref(names);
}

static char *format_date(guint32 julian, const char *format) {
  GDate d;
  g_date_clear(&d, 1);
  g_date_set_julian(&d, julian);
  char buf[128];
  g_date_strftime(buf, sizeof(buf), format, &d);
  return g_strdup(buf);
}

// Fork (issue #9): title shown in the planning: "main task : sub-task" if chosen for this sub-task.
// The title of the task itself doesn't change.
static char *get_planning_title(ErrandsTaskItem *item) {
  const char *title = errands_task_item_get_title(item);
  ErrandsTaskItem *parent = errands_task_item_get_parent(item);
  const char *parent_title = parent ? errands_task_item_get_title(parent) : NULL;
  if (!parent_title || !*parent_title || !errands_task_item_get_planning_parent(item)) return g_strdup(title ? title : "");
  return g_strdup_printf("%s : %s", parent_title, title ? title : "");
}

static GtkWidget *create_task_bar(ErrandsPlanning *self, PlanningEntry *e, gboolean cut_left, gboolean cut_right,
                                  GHashTable *task_colors) {
  g_autofree char *title = get_planning_title(e->item);
  GtkWidget *label = gtk_label_new(title);
  // Fork: long titles go on several lines instead of being cut
  gtk_label_set_wrap(GTK_LABEL(label), TRUE);
  gtk_label_set_wrap_mode(GTK_LABEL(label), PANGO_WRAP_WORD_CHAR);
  gtk_label_set_xalign(GTK_LABEL(label), 0);
  gtk_widget_set_valign(label, GTK_ALIGN_CENTER);
  gtk_widget_set_hexpand(label, TRUE);

  // Edges: grab them to change the start (left) or the end (right).
  // No handle where the task continues in another week: that edge isn't its real start / end.
  GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
  for (int side = 0; side < 2; side++) {
    gboolean cut = side == 0 ? cut_left : cut_right;
    GtkWidget *edge = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_set_size_request(edge, 8, -1);
    if (!cut) {
      gtk_widget_add_css_class(edge, "planning-handle");
      gtk_widget_set_cursor_from_name(edge, "ew-resize");
      g_object_set_data(G_OBJECT(edge), "drag-mode", GINT_TO_POINTER(side == 0 ? DRAG_START : DRAG_END));
      gtk_widget_set_tooltip_text(edge, side == 0 ? _("Drag to change the start date") : _("Drag to change the due date"));
    }
    if (side == 0) {
      gtk_box_append(GTK_BOX(box), edge);
      gtk_box_append(GTK_BOX(box), label);
    } else gtk_box_append(GTK_BOX(box), edge);
  }
  GtkWidget *bar = gtk_button_new();
  gtk_button_set_child(GTK_BUTTON(bar), box);
  gtk_widget_add_css_class(bar, "planning-bar");
  char list_class[32];
  g_snprintf(list_class, sizeof(list_class), "planning-list-%u", e->list_idx);
  gtk_widget_add_css_class(bar, list_class);
  // The task's own color, if it has one
  const char *color = errands_task_item_get_color(e->item);
  GdkRGBA rgba;
  if (color && gdk_rgba_parse(&rgba, color)) {
    char color_class[32];
    g_snprintf(color_class, sizeof(color_class), "planning-color-%02X%02X%02X", (int)(rgba.red * 255),
               (int)(rgba.green * 255), (int)(rgba.blue * 255));
    gtk_widget_add_css_class(bar, color_class);
    g_hash_table_add(task_colors, g_strdup(color));
  }
  if (cut_left) gtk_widget_add_css_class(bar, "planning-cut-left");
  if (cut_right) gtk_widget_add_css_class(bar, "planning-cut-right");
  if (errands_task_item_get_parent(e->item)) gtk_widget_add_css_class(bar, "planning-subtask");

  // Tooltip: title, dates and list
  g_autofree char *start = format_date(e->start, "%x");
  g_autofree char *end = format_date(e->end, "%x");
  ErrandsTaskListItem *list = errands_task_item_get_list(e->item);
  g_autofree char *tooltip =
      e->start == e->end ? g_strdup_printf("%s\n%s\n%s", title, start, list && list->title ? list->title : "")
                         : g_strdup_printf("%s\n%s → %s\n%s", title, start, end, list && list->title ? list->title : "");
  gtk_widget_set_tooltip_text(bar, tooltip);

  // Click: open the task properties
  g_object_set_data_full(G_OBJECT(bar), "item", g_object_ref(e->item), g_object_unref);
  g_signal_connect(bar, "clicked", G_CALLBACK(on_bar_clicked_cb), self);

  // Fork (issue #5): secondary click (right click): menu to open, complete, cancel or delete the task
  GtkGesture *menu_click = gtk_gesture_click_new();
  gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(menu_click), GDK_BUTTON_SECONDARY);
  g_signal_connect(menu_click, "pressed", G_CALLBACK(on_bar_menu_cb), self);
  gtk_widget_add_controller(bar, GTK_EVENT_CONTROLLER(menu_click));

  // Drag: move the task to other days
  GtkDragSource *drag = gtk_drag_source_new();
  gtk_drag_source_set_actions(drag, GDK_ACTION_MOVE);
  gtk_event_controller_set_propagation_phase(GTK_EVENT_CONTROLLER(drag), GTK_PHASE_CAPTURE);
  g_signal_connect(drag, "prepare", G_CALLBACK(on_drag_prepare_cb), self);
  g_signal_connect(drag, "drag-begin", G_CALLBACK(on_drag_begin_cb), self);
  g_signal_connect(drag, "drag-cancel", G_CALLBACK(on_drag_cancel_cb), self);
  g_signal_connect(drag, "drag-end", G_CALLBACK(on_drag_end_cb), self);
  gtk_widget_add_controller(bar, GTK_EVENT_CONTROLLER(drag));
  return bar;
}

// Draw one week (7 days from `week_start`) with the tasks that cross it
static GtkWidget *create_week(ErrandsPlanning *self, guint32 week_start, guint month, guint32 today, GArray *entries,
                              GHashTable *task_colors) {
  guint32 week_end = week_start + 6;
  GtkWidget *grid = gtk_grid_new();
  gtk_grid_set_column_homogeneous(GTK_GRID(grid), TRUE);
  gtk_grid_set_row_spacing(GTK_GRID(grid), 3);
  gtk_widget_add_css_class(grid, "planning-week");
  gtk_widget_set_size_request(grid, -1, self->month_view ? 120 : 400);
  gtk_widget_set_vexpand(grid, TRUE);
  g_object_set_data(G_OBJECT(grid), "week-start", GUINT_TO_POINTER(week_start));

  // Drop: a task dragged here moves to the day under the pointer
  GtkDropTarget *drop = gtk_drop_target_new(ERRANDS_TYPE_TASK_ITEM, GDK_ACTION_MOVE);
  g_signal_connect(drop, "motion", G_CALLBACK(on_drop_motion_cb), self);
  g_signal_connect(drop, "leave", G_CALLBACK(on_drop_leave_cb), self);
  g_signal_connect(drop, "drop", G_CALLBACK(on_drop_cb), self);
  gtk_widget_add_controller(grid, GTK_EVENT_CONTROLLER(drop));

  // Give each task of this week a row ("lane") where it doesn't overlap another task
  GArray *lane_ends = g_array_new(FALSE, TRUE, sizeof(guint32)); // Last day used in each lane
  for (guint i = 0; i < entries->len; i++) {
    PlanningEntry *e = &g_array_index(entries, PlanningEntry, i);
    e->lane = -1;
    if (e->end < week_start || e->start > week_end) continue;
    guint32 from = MAX(e->start, week_start);
    guint lane = 0;
    while (lane < lane_ends->len && g_array_index(lane_ends, guint32, lane) >= from) lane++;
    if (lane == lane_ends->len) g_array_set_size(lane_ends, lane + 1);
    g_array_index(lane_ends, guint32, lane) = MIN(e->end, week_end);
    e->lane = lane;
  }
  guint n_lanes = lane_ends->len;
  g_array_unref(lane_ends);

  // Day backgrounds, spanning the whole height of the week
  for (int col = 0; col < 7; col++) {
    guint32 day = week_start + col;
    GtkWidget *bg = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class(bg, "planning-day");
    GDate d;
    g_date_clear(&d, 1);
    g_date_set_julian(&d, day);
    if (self->month_view && g_date_get_month(&d) != month) gtk_widget_add_css_class(bg, "planning-other-month");
    if (g_date_get_weekday(&d) >= G_DATE_SATURDAY) gtk_widget_add_css_class(bg, "planning-weekend");
    gtk_grid_attach(GTK_GRID(grid), bg, col, 0, 1, n_lanes + 2);
    char key[8];
    g_snprintf(key, sizeof(key), "day%d", col);
    g_object_set_data(G_OBJECT(grid), key, bg);
    g_object_set_data(G_OBJECT(bg), "julian", GUINT_TO_POINTER(day));

    // Day number
    char buf[8];
    g_snprintf(buf, sizeof(buf), "%u", g_date_get_day(&d));
    GtkWidget *num = gtk_label_new(buf);
    gtk_widget_set_halign(num, GTK_ALIGN_CENTER);
    gtk_widget_set_margin_top(num, 4);
    gtk_widget_add_css_class(num, "planning-day-number");
    if (day == today) gtk_widget_add_css_class(num, "planning-today");
    if (self->month_view && g_date_get_month(&d) != month) gtk_widget_add_css_class(num, "dim-label");
    gtk_grid_attach(GTK_GRID(grid), num, col, 0, 1, 1);
  }

  // Task bars
  for (guint i = 0; i < entries->len; i++) {
    PlanningEntry *e = &g_array_index(entries, PlanningEntry, i);
    if (e->lane < 0) continue;
    guint32 from = MAX(e->start, week_start), to = MIN(e->end, week_end);
    GtkWidget *bar = create_task_bar(self, e, e->start < week_start, e->end > week_end, task_colors);
    gtk_grid_attach(GTK_GRID(grid), bar, from - week_start, e->lane + 1, to - from + 1, 1);
  }

  // Empty row at the bottom that takes the remaining height
  GtkWidget *filler = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
  gtk_widget_set_vexpand(filler, TRUE);
  gtk_grid_attach(GTK_GRID(grid), filler, 0, n_lanes + 1, 7, 1);
  return grid;
}

// ---------- PUBLIC FUNCTIONS ---------- //

void errands_planning_refresh(ErrandsPlanning *self) {
  if (!self || !task_lists_model) return;

  // Period shown: whole weeks, Monday to Sunday
  guint month = g_date_get_month(&self->anchor);
  guint32 first, last;
  if (self->month_view) {
    GDate d;
    g_date_clear(&d, 1);
    g_date_set_dmy(&d, 1, month, g_date_get_year(&self->anchor));
    first = g_date_get_julian(&d);
    last = first + g_date_get_days_in_month(month, g_date_get_year(&self->anchor)) - 1;
  } else {
    first = last = g_date_get_julian(&self->anchor);
  }
  GDate fd;
  g_date_clear(&fd, 1);
  g_date_set_julian(&fd, first);
  first -= g_date_get_weekday(&fd) - G_DATE_MONDAY;
  g_date_set_julian(&fd, last);
  last += G_DATE_SUNDAY - g_date_get_weekday(&fd);

  // Period: "December 2026" or "14 – 20 December 2026"
  g_autofree char *period = NULL;
  if (self->month_view) period = format_date(g_date_get_julian(&self->anchor), "%B %Y");
  else {
    g_autofree char *a = format_date(first, "%e %b");
    g_autofree char *b = format_date(last, "%e %b %Y");
    period = g_strdup_printf("%s – %s", g_strstrip(a), g_strstrip(b));
  }
  gtk_label_set_text(GTK_LABEL(self->period_label), period);

  // Collect the planned tasks of the shown lists
  GArray *entries = g_array_new(FALSE, FALSE, sizeof(PlanningEntry));
  g_array_set_clear_func(entries, (GDestroyNotify)clear_entry);
  GListModel *lists = G_LIST_MODEL(task_lists_model);
  for (guint i = 0; i < g_list_model_get_n_items(lists); i++) {
    g_autoptr(ErrandsTaskListItem) list = g_list_model_get_item(lists, i);
    if (errands_data_get_deleted(list->ical) || !list_is_shown(self, list)) continue;
    collect_tasks(G_LIST_MODEL(list->tasks), i, entries);
  }
  g_array_sort(entries, compare_entries);

  // Rebuild the weeks
  errands_planning_log("%s: redraw (button down: %d, dragging: %d)", planning_name(self), self->pressed,
                       self->drag_task_start != 0);
  self->preview_from = self->preview_to = 0;
  GtkWidget *child;
  while ((child = gtk_widget_get_first_child(self->weeks_box))) gtk_box_remove(GTK_BOX(self->weeks_box), child);
  GDate t;
  g_date_clear(&t, 1);
  g_date_set_time_t(&t, time(NULL));
  guint32 today = g_date_get_julian(&t);
  g_autoptr(GHashTable) task_colors = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
  for (guint32 ws = first; ws <= last; ws += 7)
    gtk_box_append(GTK_BOX(self->weeks_box), create_week(self, ws, month, today, entries, task_colors));
  update_colors(task_colors);

  g_message("Planning: %u planned tasks shown", entries->len);
  g_array_unref(entries);
}

void errands_planning_set_embedded(ErrandsPlanning *self, ErrandsTaskProperties *properties) {
  gtk_widget_set_visible(self->header_bar, FALSE);
  gtk_widget_set_visible(self->tasks_btn, FALSE); // Only useful in the split view opened from the planning page
  self->external_properties = properties;
}

// ---------- ISSUE #8: TASK LIST BELOW THE PLANNING ---------- //

// The split view already exists on the task list page (planning at the top, tasks at the bottom).
// The button of the planning page opens that one, and brings back the planning page when pressed again.

static void set_tasks_btn(ErrandsPlanning *self, gboolean active) {
  self->updating_tasks_btn = TRUE;
  gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(self->tasks_btn), active);
  self->updating_tasks_btn = FALSE;
}

// Show the list chosen in the dropdown (or all the tasks) below the planning
static void show_chosen_list(ErrandsPlanning *self) {
  ErrandsTaskList *task_list = state.main_window->task_list;
  guint selected = gtk_drop_down_get_selected(GTK_DROP_DOWN(self->list_dropdown));
  const char *uid = selected < self->list_uids->len ? g_ptr_array_index(self->list_uids, selected) : NULL;
  ErrandsTaskListItem *list = errands_sidebar_find_list(uid);
  adw_overlay_split_view_set_show_sidebar(task_list->overlay_split_view, FALSE);
  if (list) errands_task_list_show_task_list(task_list, list);
  else errands_task_list_show_all_tasks(task_list);
}

static void open_split(ErrandsPlanning *page) {
  ErrandsTaskList *task_list = state.main_window->task_list;
  ErrandsPlanning *split = ERRANDS_PLANNING(task_list->split_planning);
  g_message("Planning: Show task list");
  adw_overlay_split_view_set_show_sidebar(page->overlay_split_view, FALSE);
  split->anchor = page->anchor; // Same week / month
  split->split_from_page = TRUE;
  gtk_widget_set_visible(split->tasks_btn, TRUE);
  set_tasks_btn(split, TRUE);
  show_chosen_list(page);
  gtk_stack_set_visible_child_name(state.main_window->content_stack, "tasks");
  GtkToggleButton *planning_btn = GTK_TOGGLE_BUTTON(task_list->planning_btn);
  if (gtk_toggle_button_get_active(planning_btn)) errands_planning_show(split);
  else gtk_toggle_button_set_active(planning_btn, TRUE); // Shows the planning
}

void errands_planning_close_split(void) {
  ErrandsTaskList *task_list = state.main_window->task_list;
  ErrandsPlanning *split = ERRANDS_PLANNING(task_list->split_planning);
  if (!split->split_from_page) return;
  split->split_from_page = FALSE;
  state.main_window->planning->anchor = split->anchor;
  gtk_widget_set_visible(split->tasks_btn, FALSE);
  gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(task_list->planning_btn), FALSE);
}

static void on_tasks_toggled_cb(ErrandsPlanning *self, GtkToggleButton *btn) {
  if (self->updating_tasks_btn || !state.main_window) return;
  if (!self->external_properties) {
    set_tasks_btn(self, FALSE); // This page is hidden now: ready for the next time
    open_split(self);
    return;
  }
  // Pressed in the split view: back to the planning page
  g_message("Planning: Hide task list");
  adw_overlay_split_view_set_show_sidebar(state.main_window->task_list->overlay_split_view, FALSE);
  errands_planning_close_split();
  gtk_stack_set_visible_child_name(state.main_window->content_stack, "planning");
  errands_planning_show(state.main_window->planning);
}

static gboolean delayed_refresh_cb(gpointer data) {
  ErrandsPlanning *self = ERRANDS_PLANNING(data);
  if (self->drag_task_start) return G_SOURCE_CONTINUE; // A bar is being dragged: wait until it's dropped
  // Issue #10: a redraw between the click and the start of the drag replaces the bar, and the drag never starts
  if (self->pressed) return G_SOURCE_CONTINUE;
  self->refresh_id = 0;
  errands_planning_refresh(self);
  return G_SOURCE_REMOVE;
}

void errands_planning_tasks_changed(void) {
  for (GSList *l = instances; l; l = l->next) {
    ErrandsPlanning *self = l->data;
    if (!gtk_widget_get_mapped(GTK_WIDGET(self))) {
      self->dirty = TRUE;
      continue;
    }
    // Wait a little: several changes in a row give only one redraw
    g_clear_handle_id(&self->refresh_id, g_source_remove);
    self->refresh_id = g_timeout_add(400, delayed_refresh_cb, self);
  }
}

// Shown again after tasks changed while it was hidden
static void on_map_cb(ErrandsPlanning *self) {
  errands_planning_log("%s: shown", planning_name(self));
  if (!self->dirty) return;
  self->dirty = FALSE;
  errands_planning_show(self);
}

void errands_planning_show(ErrandsPlanning *self) {
  self->dirty = FALSE;
  g_message("Planning: Show");
  // Week or month, as chosen last time (also after a restart)
  self->month_view = !errands_settings_get_planning_week(state.settings);
  gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(self->month_view ? self->month_btn : self->week_btn), TRUE);
  update_dropdown(self);
  errands_planning_refresh(self);
}

void errands_planning_show_list(ErrandsPlanning *self, const char *uid) {
  g_free(self->split_list_uid);
  self->split_list_uid = g_strdup(uid);
  errands_planning_show(self);
}

// ---------- SIGNAL HANDLERS ---------- //

static void move_anchor(ErrandsPlanning *self, int direction) {
  if (self->month_view) {
    // Go to the 1st of the month to avoid jumping two months from the 31st
    g_date_set_day(&self->anchor, 1);
    if (direction > 0) g_date_add_months(&self->anchor, 1);
    else g_date_subtract_months(&self->anchor, 1);
  } else {
    if (direction > 0) g_date_add_days(&self->anchor, 7);
    else g_date_subtract_days(&self->anchor, 7);
  }
  errands_planning_refresh(self);
}

static void on_prev_clicked_cb(ErrandsPlanning *self) { move_anchor(self, -1); }
static void on_next_clicked_cb(ErrandsPlanning *self) { move_anchor(self, 1); }

static void on_today_clicked_cb(ErrandsPlanning *self) {
  g_date_set_time_t(&self->anchor, time(NULL));
  errands_planning_refresh(self);
}

static void on_view_toggled_cb(ErrandsPlanning *self, GtkToggleButton *btn) {
  if (!gtk_toggle_button_get_active(btn)) return; // Only react to the button that becomes active
  gboolean month_view = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(self->month_btn));
  if (month_view == self->month_view) return;
  self->month_view = month_view;
  if (state.settings) errands_settings_set_planning_week(state.settings, !month_view); // Remember the choice
  if (gtk_widget_get_mapped(GTK_WIDGET(self))) errands_planning_refresh(self);
}

static void on_bar_clicked_cb(GtkButton *bar, ErrandsPlanning *self) {
  ErrandsTaskItem *item = g_object_get_data(G_OBJECT(bar), "item");
  // In the split view, the task opens in the task list's panel (full height)
  if (item) errands_task_properties_show_properties(self->external_properties ? self->external_properties : self->properties, item);
}

// Fork (issue #5): actions of the menu opened by a secondary click on a bar
enum {
  MENU_PROPERTIES, // Open the task properties (same as a click on the bar)
  MENU_PARENT,     // Sub-task: show or hide the main task's name before its own name
  MENU_UNSCHEDULE, // Remove the dates: the task stays in its list but leaves the planning
  MENU_COMPLETE,   // Mark the task as completed
  MENU_CANCEL,     // Mark the task as cancelled
  MENU_DELETE,     // Delete the task
};

static void on_menu_item_clicked_cb(GtkButton *btn, ErrandsPlanning *self) {
  GtkWidget *popover = gtk_widget_get_ancestor(GTK_WIDGET(btn), GTK_TYPE_POPOVER);
  int action = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(btn), "menu-action"));
  ErrandsTaskItem *data_item = g_object_get_data(G_OBJECT(btn), "item");
  // Keep the task alive: closing the menu destroys this button (and its reference)
  g_autoptr(ErrandsTaskItem) item = data_item ? g_object_ref(data_item) : NULL;
  if (popover) gtk_popover_popdown(GTK_POPOVER(popover));
  if (!item) return;

  switch (action) {
  case MENU_PROPERTIES:
    errands_task_properties_show_properties(self->external_properties ? self->external_properties : self->properties,
                                            item);
    return;
  case MENU_PARENT:
    g_message("Planning: Toggle main task name for '%s'", errands_task_item_get_uid(item));
    errands_task_item_set_planning_parent(item, !errands_task_item_get_planning_parent(item));
    break;
  case MENU_UNSCHEDULE: {
    g_message("Planning: Unschedule task '%s'", errands_task_item_get_uid(item));
    icaltimetype none = icaltime_null_time();
    // A repeating task needs a date: the repetition goes too. First, because changing a date saves the task
    errands_task_item_set_rrule(item, NULL);
    errands_task_item_set_dtstart(item, &none);
    errands_task_item_set_dtend(item, &none);
    errands_sidebar_update_filter_rows(); // "Today" counter
  } break;
  case MENU_COMPLETE:
    g_message("Planning: Complete task '%s'", errands_task_item_get_uid(item));
    // Same as ticking the task in the list: sub-tasks are completed too, the task is saved
    errands_task_item_set_completed(item, TRUE);
    break;
  case MENU_CANCEL:
    g_message("Planning: Cancel task '%s'", errands_task_item_get_uid(item));
    errands_task_item_set_cancelled(item, TRUE);
    break;
  case MENU_DELETE: {
    // Same as "Delete" in the menu of the task in the list
    g_message("Planning: Delete task '%s'", errands_task_item_get_uid(item));
    ErrandsTaskListItem *list = errands_task_item_get_list(item);
    g_autofree char *list_uid = list ? g_strdup(list->uid) : NULL;
    errands_task_item_delete(item, ERRANDS_DELETION_FILTER_ANY);
    errands_sidebar_update_filter_rows();
    if (list_uid) errands_sidebar_task_list_update_counter(list_uid);
    if (state.main_window) errands_task_list_update(state.main_window->task_list);
  } break;
  }
  // Redraw: new name, or without the task (unscheduled, completed, cancelled and deleted tasks are not planned anymore)
  errands_planning_tasks_changed();
}

static GtkWidget *create_menu_item(ErrandsPlanning *self, ErrandsTaskItem *item, int action, const char *icon,
                                   const char *label) {
  GtkWidget *content = adw_button_content_new();
  adw_button_content_set_icon_name(ADW_BUTTON_CONTENT(content), icon);
  adw_button_content_set_label(ADW_BUTTON_CONTENT(content), label);
  gtk_widget_set_halign(content, GTK_ALIGN_START);
  GtkWidget *btn = gtk_button_new();
  gtk_button_set_child(GTK_BUTTON(btn), content);
  gtk_widget_add_css_class(btn, "flat");
  g_object_set_data(G_OBJECT(btn), "menu-action", GINT_TO_POINTER(action));
  g_object_set_data_full(G_OBJECT(btn), "item", g_object_ref(item), g_object_unref);
  g_signal_connect(btn, "clicked", G_CALLBACK(on_menu_item_clicked_cb), self);
  return btn;
}

// Fork (issue #5): secondary click on a bar: show a small menu next to it
static void on_bar_menu_cb(GtkGestureClick *gesture, int n_press, double x, double y, ErrandsPlanning *self) {
  GtkWidget *bar = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(gesture));
  ErrandsTaskItem *item = g_object_get_data(G_OBJECT(bar), "item");
  if (!item) return;
  gtk_gesture_set_state(GTK_GESTURE(gesture), GTK_EVENT_SEQUENCE_CLAIMED);

  GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
  gtk_box_append(GTK_BOX(box), create_menu_item(self, item, MENU_PROPERTIES, "document-properties-symbolic", _("Properties")));
  // Fork (issue #9): only for sub-tasks
  if (errands_task_item_get_parent(item))
    gtk_box_append(GTK_BOX(box), create_menu_item(self, item, MENU_PARENT, "errands-list-symbolic",
                                                  errands_task_item_get_planning_parent(item) ? _("Hide Main Task Name")
                                                                                              : _("Show Main Task Name")));
  gtk_box_append(GTK_BOX(box), create_menu_item(self, item, MENU_UNSCHEDULE, "errands-calendar-symbolic", _("Unschedule")));
  gtk_box_append(GTK_BOX(box), gtk_separator_new(GTK_ORIENTATION_HORIZONTAL));
  gtk_box_append(GTK_BOX(box), create_menu_item(self, item, MENU_COMPLETE, "object-select-symbolic", _("Mark as Completed")));
  gtk_box_append(GTK_BOX(box), create_menu_item(self, item, MENU_CANCEL, "errands-cancel-symbolic", _("Cancel Task")));
  gtk_box_append(GTK_BOX(box), gtk_separator_new(GTK_ORIENTATION_HORIZONTAL));
  GtkWidget *delete_btn = create_menu_item(self, item, MENU_DELETE, "user-trash-symbolic", _("Delete"));
  gtk_widget_add_css_class(delete_btn, "error");
  gtk_box_append(GTK_BOX(box), delete_btn);

  GtkWidget *popover = gtk_popover_new();
  gtk_popover_set_child(GTK_POPOVER(popover), box);
  gtk_widget_set_parent(popover, bar);
  gtk_popover_set_pointing_to(GTK_POPOVER(popover), &(GdkRectangle){(int)x, (int)y, 1, 1});
  // Remove the popover once closed (the bar may be rebuilt meanwhile)
  g_signal_connect(popover, "closed", G_CALLBACK(gtk_widget_unparent), NULL);
  gtk_popover_popup(GTK_POPOVER(popover));
}

// Column (0 = Monday) under the x position of a week grid
static int column_at(GtkWidget *grid, double x) {
  int width = gtk_widget_get_width(grid);
  if (width <= 0) return 0;
  return CLAMP((int)(x * 7 / width), 0, 6);
}

static GdkContentProvider *on_drag_prepare_cb(GtkDragSource *source, double x, double y, ErrandsPlanning *self) {
  GtkWidget *bar = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(source));
  GtkWidget *grid = gtk_widget_get_parent(bar);
  ErrandsTaskItem *item = g_object_get_data(G_OBJECT(bar), "item");
  if (!item || !grid) return NULL;
  // Grabbed by an edge? Then only that date changes
  self->drag_mode = DRAG_MOVE;
  for (GtkWidget *w = gtk_widget_pick(bar, x, y, GTK_PICK_DEFAULT); w && w != bar; w = gtk_widget_get_parent(w))
    if (g_object_get_data(G_OBJECT(w), "drag-mode")) {
      self->drag_mode = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(w), "drag-mode"));
      break;
    }
  // Remember which day of the bar was grabbed, so the task keeps its place under the pointer
  graphene_point_t p;
  if (!gtk_widget_compute_point(bar, grid, &GRAPHENE_POINT_INIT(x, y), &p)) return NULL;
  self->drag_day = GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(grid), "week-start")) + column_at(grid, p.x);
  // Days of the task, as drawn
  guint32 start = ical_to_julian(errands_task_item_get_dtstart(item));
  guint32 end = ical_to_julian(errands_task_item_get_dtend(item));
  if (!start) start = end;
  if (!end) end = start;
  self->drag_task_start = MIN(start, end);
  self->drag_task_end = MAX(start, end);
  errands_planning_log("%s: drag prepared (mode %d, task %.8s, days %u-%u, grabbed day %u)", planning_name(self),
                       self->drag_mode, errands_task_item_get_uid(item), self->drag_task_start, self->drag_task_end,
                       self->drag_day);
  GValue value = G_VALUE_INIT;
  g_value_init(&value, ERRANDS_TYPE_TASK_ITEM);
  g_value_set_object(&value, item);
  GdkContentProvider *provider = gdk_content_provider_new_for_value(&value);
  g_value_unset(&value);
  return provider;
}

// Highlight the days from `from` to `to` (julian, inclusive): where the dragged task would be.
// 0, 0 removes the highlight.
static void set_preview(ErrandsPlanning *self, guint32 from, guint32 to) {
  if (from == self->preview_from && to == self->preview_to) return;
  self->preview_from = from;
  self->preview_to = to;
  errands_planning_log("%s: days shown under the pointer: %u-%u", planning_name(self), from, to);
  for (GtkWidget *grid = gtk_widget_get_first_child(self->weeks_box); grid; grid = gtk_widget_get_next_sibling(grid))
    for (int col = 0; col < 7; col++) {
      char key[8];
      g_snprintf(key, sizeof(key), "day%d", col);
      GtkWidget *bg = g_object_get_data(G_OBJECT(grid), key);
      if (!bg) continue;
      guint32 day = GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(bg), "julian"));
      if (from && day >= from && day <= to) gtk_widget_add_css_class(bg, "planning-drop-day");
      else gtk_widget_remove_css_class(bg, "planning-drop-day");
    }
}

// ---------- ISSUE #6: ARROWS TO CHANGE THE MONTH (OR WEEK) WHILE DRAGGING ---------- //

// Time to wait on an arrow. Same duration as the "planning-arrow-fill" animation in style.css
#define ARROW_DELAY_MS 800

static void stop_arrows(ErrandsPlanning *self) {
  g_clear_handle_id(&self->arrow_timeout_id, g_source_remove);
  gtk_widget_remove_css_class(self->prev_arrow, "planning-arrow-hover");
  gtk_widget_remove_css_class(self->next_arrow, "planning-arrow-hover");
}

static void show_arrows(ErrandsPlanning *self, gboolean show) {
  if (!show) stop_arrows(self);
  gtk_widget_set_visible(self->prev_arrow, show);
  gtk_widget_set_visible(self->next_arrow, show);
}

// The calendar is rebuilt while dragging: GTK keeps the drag alive without the original bar
static gboolean arrow_timeout_cb(gpointer data) {
  ErrandsPlanning *self = ERRANDS_PLANNING(data);
  move_anchor(self, self->arrow_direction);
  return G_SOURCE_CONTINUE; // Still on the arrow: change again after the same time
}

static void on_arrow_enter_cb(GtkDropControllerMotion *motion, double x, double y, ErrandsPlanning *self) {
  GtkWidget *arrow = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(motion));
  stop_arrows(self);
  self->arrow_direction = arrow == self->prev_arrow ? -1 : 1;
  gtk_widget_add_css_class(arrow, "planning-arrow-hover");
  self->arrow_timeout_id = g_timeout_add(ARROW_DELAY_MS, arrow_timeout_cb, self);
}

static void on_arrow_leave_cb(GtkDropControllerMotion *motion, ErrandsPlanning *self) { stop_arrows(self); }

// Something is dragged over the calendar: show the arrows if it is a task
static void on_calendar_enter_cb(GtkDropControllerMotion *motion, double x, double y, ErrandsPlanning *self) {
  GdkDrop *drop = gtk_drop_controller_motion_get_drop(motion);
  if (drop && gdk_content_formats_contain_gtype(gdk_drop_get_formats(drop), ERRANDS_TYPE_TASK_ITEM)) show_arrows(self, TRUE);
}

static void on_calendar_leave_cb(GtkDropControllerMotion *motion, ErrandsPlanning *self) { show_arrows(self, FALSE); }

static void setup_arrows(ErrandsPlanning *self) {
  GtkEventController *calendar = gtk_drop_controller_motion_new();
  g_signal_connect(calendar, "enter", G_CALLBACK(on_calendar_enter_cb), self);
  g_signal_connect(calendar, "leave", G_CALLBACK(on_calendar_leave_cb), self);
  gtk_widget_add_controller(self->weeks_overlay, calendar);
  GtkWidget *arrows[] = {self->prev_arrow, self->next_arrow};
  for (int i = 0; i < 2; i++) {
    GtkEventController *motion = gtk_drop_controller_motion_new();
    g_signal_connect(motion, "enter", G_CALLBACK(on_arrow_enter_cb), self);
    g_signal_connect(motion, "leave", G_CALLBACK(on_arrow_leave_cb), self);
    gtk_widget_add_controller(arrows[i], motion);
  }
}

// Issue #10: follow the mouse buttons on the calendar. Doesn't stop the event.
static gboolean on_calendar_event_cb(GtkEventControllerLegacy *ctrl, GdkEvent *event, ErrandsPlanning *self) {
  switch (gdk_event_get_event_type(event)) {
  case GDK_BUTTON_PRESS:
    self->pressed = TRUE;
    errands_planning_log("%s: button %u down", planning_name(self), gdk_button_event_get_button(event));
    break;
  case GDK_BUTTON_RELEASE:
    self->pressed = FALSE;
    errands_planning_log("%s: button %u up", planning_name(self), gdk_button_event_get_button(event));
    break;
  case GDK_MOTION_NOTIFY:
    // The release can be missed (outside of the calendar, menu open...): the pointer moves without any button
    if (self->pressed &&
        !(gdk_event_get_modifier_state(event) & (GDK_BUTTON1_MASK | GDK_BUTTON2_MASK | GDK_BUTTON3_MASK))) {
      self->pressed = FALSE;
      errands_planning_log("%s: button up (seen later)", planning_name(self));
    }
    break;
  default: break;
  }
  return GDK_EVENT_PROPAGATE;
}

static void on_drag_begin_cb(GtkDragSource *source, GdkDrag *drag, ErrandsPlanning *self) {
  self->pressed = FALSE; // From now on, drag_task_start tells that the calendar is in use
  errands_planning_log("%s: drag started", planning_name(self));
  GtkWidget *bar = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(source));
  if (self->drag_mode == DRAG_MOVE) {
    // Moving: the bar follows the pointer
    // Issue #6: fixed image, because the bar disappears if the month changes while dragging
    g_autoptr(GdkPaintable) live = gtk_widget_paintable_new(bar);
    g_autoptr(GdkPaintable) icon = gdk_paintable_get_current_image(live);
    gtk_drag_source_set_icon(source, icon, 10, 10);
  } else {
    // Stretching: only a small arrow follows the pointer, the highlighted days show the new length
    gtk_drag_source_set_icon(source, NULL, 0, 0);
    GtkWidget *arrow = gtk_image_new_from_icon_name(self->drag_mode == DRAG_START ? "go-previous-symbolic" : "go-next-symbolic");
    gtk_drag_icon_set_child(GTK_DRAG_ICON(gtk_drag_icon_get_for_drag(drag)), arrow);
  }
}

static gboolean on_drag_cancel_cb(GtkDragSource *source, GdkDrag *drag, GdkDragCancelReason reason, ErrandsPlanning *self) {
  errands_planning_log("%s: drag cancelled (%s)", planning_name(self),
                       reason == GDK_DRAG_CANCEL_NO_TARGET        ? "not dropped on a day"
                       : reason == GDK_DRAG_CANCEL_USER_CANCELLED ? "by the user"
                                                                  : "error");
  return FALSE; // Usual animation
}

// Drag finished (dropped or cancelled): forget the grabbed day
static void on_drag_end_cb(GtkDragSource *source, GdkDrag *drag, gboolean delete_data, ErrandsPlanning *self) {
  errands_planning_log("%s: drag finished", planning_name(self));
  self->pressed = FALSE;
  self->drag_day = 0;
  self->drag_mode = DRAG_MOVE;
  self->drag_task_start = self->drag_task_end = 0;
  set_preview(self, 0, 0);
  show_arrows(self, FALSE);
}

// Put `date` on `day` (julian), keeping its time. If the task has no such date yet,
// it is made from the other date of the task (same type: day only, or day and time).
static icaltimetype date_on_day(icaltimetype date, icaltimetype other, guint32 day) {
  icaltimetype base = icaltime_is_null_time(date) ? other : date;
  icaltime_adjust(&base, (int)day - (int)ical_to_julian(base), 0, 0, 0);
  return base;
}

// Pull one edge of the task to `day`. Issue #10: an edge pulled past the other one extends the task on that side
// (a task on Tuesday whose left edge goes to Thursday: Tuesday to Thursday).
static gboolean resize_task(ErrandsTaskItem *item, int mode, guint32 day) {
  icaltimetype start = errands_task_item_get_dtstart(item);
  icaltimetype due = errands_task_item_get_dtend(item);
  guint32 start_day = ical_to_julian(start), due_day = ical_to_julian(due);
  if (!start_day && !due_day) return FALSE;
  // Days of the task, as drawn. The edge that isn't pulled stays there.
  guint32 first = start_day ? start_day : due_day, last = due_day ? due_day : start_day;
  guint32 fixed = mode == DRAG_START ? MAX(first, last) : MIN(first, last);
  guint32 new_first = MIN(day, fixed), new_last = MAX(day, fixed);
  if (new_first == first && new_last == last) return FALSE;
  g_message("Planning: Change dates of task '%s'", errands_task_item_get_uid(item));
  icaltimetype new_start = date_on_day(start, due, new_first);
  icaltimetype new_due = date_on_day(due, start, new_last);
  if (new_first != start_day) errands_task_item_set_dtstart(item, &new_start);
  if (new_last != due_day) errands_task_item_set_dtend(item, &new_due);
  return TRUE;
}

static GdkDragAction on_drop_motion_cb(GtkDropTarget *target, double x, double y, ErrandsPlanning *self) {
  GtkWidget *grid = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(target));
  guint32 day = GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(grid), "week-start")) + column_at(grid, x);
  guint32 s = self->drag_task_start, e = self->drag_task_end;
  if (!s || !self->drag_day) set_preview(self, day, day); // Task dragged from elsewhere
  else if (self->drag_mode == DRAG_START) set_preview(self, MIN(day, e), MAX(day, e));
  else if (self->drag_mode == DRAG_END) set_preview(self, MIN(day, s), MAX(day, s));
  else set_preview(self, s + (day - self->drag_day), e + (day - self->drag_day));
  return GDK_ACTION_MOVE;
}

static void on_drop_leave_cb(GtkDropTarget *target, ErrandsPlanning *self) { set_preview(self, 0, 0); }

static gboolean refresh_idle_cb(gpointer data) {
  errands_planning_refresh(ERRANDS_PLANNING(data));
  return G_SOURCE_REMOVE;
}

static gboolean on_drop_cb(GtkDropTarget *target, const GValue *value, double x, double y, ErrandsPlanning *self) {
  set_preview(self, 0, 0);
  show_arrows(self, FALSE);
  if (!G_VALUE_HOLDS(value, ERRANDS_TYPE_TASK_ITEM)) return FALSE;
  ErrandsTaskItem *item = g_value_get_object(value);
  GtkWidget *grid = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(target));
  guint32 day = GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(grid), "week-start")) + column_at(grid, x);
  errands_planning_log("%s: dropped on day %u (mode %d, grabbed day %u)", planning_name(self), day, self->drag_mode,
                       self->drag_day);
  // Dragged by an edge: change only the start or the end
  if (self->drag_mode != DRAG_MOVE) {
    int mode = self->drag_mode;
    self->drag_mode = DRAG_MOVE;
    self->drag_day = 0;
    if (!resize_task(item, mode, day)) return FALSE;
    g_idle_add_full(G_PRIORITY_DEFAULT_IDLE, refresh_idle_cb, g_object_ref(self), g_object_unref);
    return TRUE;
  }
  // A task dragged from the task list has no grab day: its first day goes under the pointer
  if (!self->drag_day) {
    guint32 first = ical_to_julian(errands_task_item_get_dtstart(item));
    if (!first) first = ical_to_julian(errands_task_item_get_dtend(item));
    if (!first) {
      // Fork (issue #4): task without any date: it is planned on the day where it is dropped
      // (start and due date = that day, day only, no time)
      GDate d;
      g_date_clear(&d, 1);
      g_date_set_julian(&d, day);
      icaltimetype date = icaltime_null_date();
      date.year = g_date_get_year(&d);
      date.month = g_date_get_month(&d);
      date.day = g_date_get_day(&d);
      g_message("Planning: Plan task '%s' on a day", errands_task_item_get_uid(item));
      errands_task_item_set_dtstart(item, &date);
      errands_task_item_set_dtend(item, &date);
      g_idle_add_full(G_PRIORITY_DEFAULT_IDLE, refresh_idle_cb, g_object_ref(self), g_object_unref);
      return TRUE;
    }
    self->drag_day = first;
  }
  int delta = (int)day - (int)self->drag_day;
  self->drag_day = 0;
  if (delta == 0) return FALSE;
  g_message("Planning: Move task '%s' by %d days", errands_task_item_get_uid(item), delta);

  // Shift start and due by the same number of days (keeps the time and the length of the task)
  icaltimetype start = errands_task_item_get_dtstart(item);
  icaltimetype due = errands_task_item_get_dtend(item);
  if (!icaltime_is_null_time(start)) {
    icaltime_adjust(&start, delta, 0, 0, 0);
    errands_task_item_set_dtstart(item, &start);
  }
  if (!icaltime_is_null_time(due)) {
    icaltime_adjust(&due, delta, 0, 0, 0);
    errands_task_item_set_dtend(item, &due);
  }
  // Redraw after the drop is finished (the grid under the pointer is rebuilt)
  g_idle_add_full(G_PRIORITY_DEFAULT_IDLE, refresh_idle_cb, g_object_ref(self), g_object_unref);
  return TRUE;
}

// The properties panel was closed: save the changes and redraw (dates or color may have changed)
static void on_properties_toggled_cb(ErrandsPlanning *self) {
  if (adw_overlay_split_view_get_show_sidebar(self->overlay_split_view)) return;
  errands_task_properties_close(self->properties);
  errands_planning_refresh(self);
}

static void on_list_selected_cb(ErrandsPlanning *self) {
  if (self->updating_dropdown) return;
  // Remember the choice
  guint selected = gtk_drop_down_get_selected(GTK_DROP_DOWN(self->list_dropdown));
  const char *uid = selected < self->list_uids->len ? g_ptr_array_index(self->list_uids, selected) : NULL;
  if (has_own_list(self)) {
    g_free(self->split_list_uid);
    self->split_list_uid = g_strdup(uid);
  } else errands_settings_set_planning_list_uid(state.settings, uid ? uid : "");
  if (self->split_from_page) show_chosen_list(self); // Issue #8: the tasks below follow the choice
  errands_planning_refresh(self);
}
