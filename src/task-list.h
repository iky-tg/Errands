// Copyright (c) 2026 Vlad Krupinskii <vladkrupinskii@gmail.com>
// SPDX-License-Identifier: Zlib

#pragma once

#include "task-list-item.h"
#include "task-properties.h"

#include <adwaita.h>

typedef enum {
  ERRANDS_TASK_LIST_PAGE_ALL,
  ERRANDS_TASK_LIST_PAGE_TODAY,
  ERRANDS_TASK_LIST_PAGE_TASK_LIST,
} ErrandsTaskListPage;

#define ERRANDS_TYPE_TASK_LIST (errands_task_list_get_type())
G_DECLARE_FINAL_TYPE(ErrandsTaskList, errands_task_list, ERRANDS, TASK_LIST, AdwBreakpointBin)

struct _ErrandsTaskList {
  AdwBin parent_instance;

  AdwOverlaySplitView *overlay_split_view;
  AdwToolbarView *tb_view;
  GtkWidget *loading_page;
  GtkWidget *title;
  GtkWidget *search_btn;
  GtkWidget *menu_btn;
  GtkWidget *search_bar;
  GtkWidget *search_entry;
  GtkWidget *entry_box;
  GtkWidget *text_view;
  GtkTextBuffer *buffer;
  GtkWidget *entry_apply_btn;
  GtkWidget *scrl;
  GtkWidget *list_view;
  GtkWidget *sidebar_btn;
  GtkWidget *expand_all_btn; // Fork: expand / collapse all tasks
  GtkWidget *planning_btn;   // Fork: show / hide the planning above the tasks
  GtkPaned *tasks_paned;     // Fork
  GtkWidget *split_planning; // Fork: ErrandsPlanning
  ErrandsTaskProperties *properties;

  // Fork: remembered expanded state and status filters
  guint expand_restore_id;
  guint expand_btn_update_id;
  gboolean restoring_expand;
  int completed_filter; // ErrandsStatusFilter
  int cancelled_filter; // ErrandsStatusFilter
  gboolean active_only;
  gboolean paused_only; // Fork
  GSimpleAction *active_only_action; // Fork: unchecked by "Show All"
  GSimpleAction *paused_only_action; // Fork
  GSimpleAction *sort_by_action; // Fork: to switch the menu to "Manual" from code

  gchar *search_query;

  GListStore *toplevel_tasks_models; // Model of task models
  GtkFlattenListModel *all_tasks_model;
  GtkFilter *today_filter;
  GtkFilterListModel *today_model;
  guint today_refilter_id;
  GtkFilterListModel *current_model;
  GtkTreeListModel *tree_model;
  GtkTreeListRowSorter *tree_sorter;
  GtkFilter *tree_filter;
  GtkFilterListModel *tree_filter_model;

  GSimpleAction *add_task_action;

  ErrandsTaskListItem *item;
  ErrandsTaskListPage page;
};

ErrandsTaskList *errands_task_list_new();
// Update title and placeholder
void errands_task_list_update(ErrandsTaskList *self);
void errands_task_list_show_all_tasks(ErrandsTaskList *self);
void errands_task_list_show_today_tasks(ErrandsTaskList *self);
void errands_task_list_show_task_list(ErrandsTaskList *self, ErrandsTaskListItem *item);
void errands_task_list_sort(ErrandsTaskList *self, GtkSorterChange change);
void errands_task_list_filter(ErrandsTaskList *self, GtkFilterChange change);
// Fork: move a task up (direction < 0) or down (direction > 0) among its visible siblings.
// Switches the list to the manual sort first, keeping the current order.
void errands_task_list_move_task(ErrandsTaskList *self, ErrandsTaskItem *item, int direction);
// Fork: put `item` just before (or after) `target`. Both must have the same parent in the same list.
void errands_task_list_reorder(ErrandsTaskList *self, ErrandsTaskItem *item, ErrandsTaskItem *target, gboolean after);
// Re-evaluate which tasks belong to the "Today" page, e.g. after a due date changed
void errands_task_list_refilter_today(ErrandsTaskList *self);
