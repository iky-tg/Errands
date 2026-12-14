// Fork: planning view (weekly / monthly calendar of scheduled tasks)
// SPDX-License-Identifier: Zlib

#include "planning.h"
#include "config.h"
#include "data.h"
#include "settings.h"
#include "state.h"
#include "task-item.h"
#include "task-list-item.h"

#include <adwaita.h>
#include <glib/gi18n.h>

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
static void on_properties_toggled_cb(ErrandsPlanning *self);
static void on_bar_clicked_cb(GtkButton *bar, ErrandsPlanning *self);
static GdkContentProvider *on_drag_prepare_cb(GtkDragSource *source, double x, double y, ErrandsPlanning *self);
static void on_drag_begin_cb(GtkDragSource *source, GdkDrag *drag, ErrandsPlanning *self);
static void on_drag_end_cb(GtkDragSource *source, GdkDrag *drag, gboolean delete_data, ErrandsPlanning *self);
static GdkDragAction on_drop_motion_cb(GtkDropTarget *target, double x, double y, ErrandsPlanning *self);
static void on_drop_leave_cb(GtkDropTarget *target, ErrandsPlanning *self);
static gboolean on_drop_cb(GtkDropTarget *target, const GValue *value, double x, double y, ErrandsPlanning *self);

// ---------- WIDGET TEMPLATE ---------- //

G_DEFINE_TYPE(ErrandsPlanning, errands_planning, ADW_TYPE_BREAKPOINT_BIN)

static void dispose(GObject *gobject) {
  ErrandsPlanning *self = ERRANDS_PLANNING(gobject);
  if (self->css_provider) {
    gtk_style_context_remove_provider_for_display(gdk_display_get_default(), GTK_STYLE_PROVIDER(self->css_provider));
    g_clear_object(&self->css_provider);
  }
  g_clear_pointer(&self->list_uids, g_ptr_array_unref);
  gtk_widget_dispose_template(GTK_WIDGET(gobject), ERRANDS_TYPE_PLANNING);
  G_OBJECT_CLASS(errands_planning_parent_class)->dispose(gobject);
}

static void errands_planning_class_init(ErrandsPlanningClass *class) {
  G_OBJECT_CLASS(class)->dispose = dispose;
  GtkWidgetClass *wc = GTK_WIDGET_CLASS(class);
  g_type_ensure(ERRANDS_TYPE_TASK_PROPERTIES);
  gtk_widget_class_set_template_from_resource(wc, RESOURCE_PATH "/ui/planning.ui");
  gtk_widget_class_bind_template_child(wc, ErrandsPlanning, sidebar_btn);
  gtk_widget_class_bind_template_child(wc, ErrandsPlanning, title);
  gtk_widget_class_bind_template_child(wc, ErrandsPlanning, list_dropdown);
  gtk_widget_class_bind_template_child(wc, ErrandsPlanning, week_btn);
  gtk_widget_class_bind_template_child(wc, ErrandsPlanning, month_btn);
  gtk_widget_class_bind_template_child(wc, ErrandsPlanning, weekdays_box);
  gtk_widget_class_bind_template_child(wc, ErrandsPlanning, weeks_box);
  gtk_widget_class_bind_template_child(wc, ErrandsPlanning, overlay_split_view);
  gtk_widget_class_bind_template_child(wc, ErrandsPlanning, properties);
  gtk_widget_class_bind_template_callback(wc, on_prev_clicked_cb);
  gtk_widget_class_bind_template_callback(wc, on_next_clicked_cb);
  gtk_widget_class_bind_template_callback(wc, on_today_clicked_cb);
  gtk_widget_class_bind_template_callback(wc, on_view_toggled_cb);
  gtk_widget_class_bind_template_callback(wc, on_list_selected_cb);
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

  self->css_provider = gtk_css_provider_new();
  gtk_style_context_add_provider_for_display(gdk_display_get_default(), GTK_STYLE_PROVIDER(self->css_provider),
                                             GTK_STYLE_PROVIDER_PRIORITY_APPLICATION + 1);
  g_message("Planning: Created");
}

// ---------- PRIVATE FUNCTIONS ---------- //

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
// and one per task color (same look as the task cards in the lists)
static void update_colors(ErrandsPlanning *self, GHashTable *task_colors) {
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
  GHashTableIter iter;
  gpointer key;
  g_hash_table_iter_init(&iter, task_colors);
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
  gtk_css_provider_load_from_string(self->css_provider, css->str);
}

// Fill the dropdown with "All Lists" and the task lists, keeping the current choice
static void update_dropdown(ErrandsPlanning *self) {
  // The list chosen last time (also after a restart), "" for all lists
  g_autofree char *current = g_strdup(errands_settings_get_planning_list_uid(state.settings));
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

static GtkWidget *create_task_bar(ErrandsPlanning *self, PlanningEntry *e, gboolean cut_left, gboolean cut_right,
                                  GHashTable *task_colors) {
  const char *title = errands_task_item_get_title(e->item);
  GtkWidget *label = gtk_label_new(title);
  gtk_label_set_ellipsize(GTK_LABEL(label), PANGO_ELLIPSIZE_END);
  gtk_label_set_xalign(GTK_LABEL(label), 0);
  GtkWidget *bar = gtk_button_new();
  gtk_button_set_child(GTK_BUTTON(bar), label);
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

  // Drag: move the task to other days
  GtkDragSource *drag = gtk_drag_source_new();
  gtk_drag_source_set_actions(drag, GDK_ACTION_MOVE);
  gtk_event_controller_set_propagation_phase(GTK_EVENT_CONTROLLER(drag), GTK_PHASE_CAPTURE);
  g_signal_connect(drag, "prepare", G_CALLBACK(on_drag_prepare_cb), self);
  g_signal_connect(drag, "drag-begin", G_CALLBACK(on_drag_begin_cb), self);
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

  // Title: "December 2026" or "14 – 20 December 2026"
  g_autofree char *subtitle = NULL;
  if (self->month_view) subtitle = format_date(g_date_get_julian(&self->anchor), "%B %Y");
  else {
    g_autofree char *a = format_date(first, "%e %b");
    g_autofree char *b = format_date(last, "%e %b %Y");
    subtitle = g_strdup_printf("%s – %s", g_strstrip(a), g_strstrip(b));
  }
  adw_window_title_set_subtitle(self->title, subtitle);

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
  self->hover_day = NULL;
  GtkWidget *child;
  while ((child = gtk_widget_get_first_child(self->weeks_box))) gtk_box_remove(GTK_BOX(self->weeks_box), child);
  GDate t;
  g_date_clear(&t, 1);
  g_date_set_time_t(&t, time(NULL));
  guint32 today = g_date_get_julian(&t);
  g_autoptr(GHashTable) task_colors = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
  for (guint32 ws = first; ws <= last; ws += 7)
    gtk_box_append(GTK_BOX(self->weeks_box), create_week(self, ws, month, today, entries, task_colors));
  update_colors(self, task_colors);

  g_message("Planning: %u planned tasks shown", entries->len);
  g_array_unref(entries);
}

void errands_planning_show(ErrandsPlanning *self) {
  g_message("Planning: Show");
  // Week or month, as chosen last time (also after a restart)
  self->month_view = !errands_settings_get_planning_week(state.settings);
  gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(self->month_view ? self->month_btn : self->week_btn), TRUE);
  update_dropdown(self);
  errands_planning_refresh(self);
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
  if (item) errands_task_properties_show_properties(self->properties, item);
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
  // Remember which day of the bar was grabbed, so the task keeps its place under the pointer
  graphene_point_t p;
  if (!gtk_widget_compute_point(bar, grid, &GRAPHENE_POINT_INIT(x, y), &p)) return NULL;
  self->drag_day = GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(grid), "week-start")) + column_at(grid, p.x);
  GValue value = G_VALUE_INIT;
  g_value_init(&value, ERRANDS_TYPE_TASK_ITEM);
  g_value_set_object(&value, item);
  GdkContentProvider *provider = gdk_content_provider_new_for_value(&value);
  g_value_unset(&value);
  return provider;
}

static void set_hover_day(ErrandsPlanning *self, GtkWidget *day) {
  if (self->hover_day == day) return;
  if (self->hover_day) gtk_widget_remove_css_class(self->hover_day, "planning-drop-day");
  self->hover_day = day;
  if (day) gtk_widget_add_css_class(day, "planning-drop-day");
}

static void on_drag_begin_cb(GtkDragSource *source, GdkDrag *drag, ErrandsPlanning *self) {
  GtkWidget *bar = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(source));
  g_autoptr(GdkPaintable) icon = gtk_widget_paintable_new(bar);
  gtk_drag_source_set_icon(source, icon, 10, 10);
}

// Drag finished (dropped or cancelled): forget the grabbed day
static void on_drag_end_cb(GtkDragSource *source, GdkDrag *drag, gboolean delete_data, ErrandsPlanning *self) {
  self->drag_day = 0;
  set_hover_day(self, NULL);
}


static GdkDragAction on_drop_motion_cb(GtkDropTarget *target, double x, double y, ErrandsPlanning *self) {
  GtkWidget *grid = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(target));
  char key[8];
  g_snprintf(key, sizeof(key), "day%d", column_at(grid, x));
  set_hover_day(self, g_object_get_data(G_OBJECT(grid), key));
  return GDK_ACTION_MOVE;
}

static void on_drop_leave_cb(GtkDropTarget *target, ErrandsPlanning *self) { set_hover_day(self, NULL); }

static gboolean refresh_idle_cb(gpointer data) {
  errands_planning_refresh(ERRANDS_PLANNING(data));
  return G_SOURCE_REMOVE;
}

static gboolean on_drop_cb(GtkDropTarget *target, const GValue *value, double x, double y, ErrandsPlanning *self) {
  set_hover_day(self, NULL);
  if (!G_VALUE_HOLDS(value, ERRANDS_TYPE_TASK_ITEM)) return FALSE;
  ErrandsTaskItem *item = g_value_get_object(value);
  GtkWidget *grid = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(target));
  guint32 day = GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(grid), "week-start")) + column_at(grid, x);
  // A task dragged from the task list has no grab day: its first day goes under the pointer
  if (!self->drag_day) {
    guint32 first = ical_to_julian(errands_task_item_get_dtstart(item));
    if (!first) first = ical_to_julian(errands_task_item_get_dtend(item));
    if (!first) return FALSE;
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
  errands_settings_set_planning_list_uid(state.settings, uid ? uid : "");
  errands_planning_refresh(self);
}
