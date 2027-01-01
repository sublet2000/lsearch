/*
FSearch - A fast file search utility
Copyright © 2026 Christian Boxdörfer

This program is free software; you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation; either version 2 of the License, or
(at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program; if not, see <http://www.gnu.org/licenses/>.
*/

#pragma once

#include <glib.h>
#include <gtk/gtk.h>
#include <stdbool.h>

#include "fsearch.h"
#include "fsearch_bookmarks.h"
#include "fsearch_list_view.h"
#include "fsearch_statusbar.h"

G_BEGIN_DECLS

#define FSEARCH_APPLICATION_WINDOW_TYPE (fsearch_application_window_get_type())

G_DECLARE_FINAL_TYPE(FsearchApplicationWindow,
                     fsearch_application_window,
                     FSEARCH,
                     APPLICATION_WINDOW,
                     GtkApplicationWindow)

FsearchApplicationWindow *
fsearch_application_window_new(FsearchApplication *app);

void
fsearch_application_window_prepare_shutdown(gpointer self);

FsearchListView *
fsearch_application_window_get_listview(FsearchApplicationWindow *self);

void
fsearch_application_window_update_listview_config(FsearchApplicationWindow *self);

// Shows and hides the columns according to the config and to what's indexed
void
fsearch_application_window_update_columns(FsearchApplicationWindow *self);

void
fsearch_application_window_size_columns_to_fit(FsearchApplicationWindow *self);

// Default columns, widths and order
void
fsearch_application_window_reset_columns(FsearchApplicationWindow *self);

void
fsearch_application_window_apply_preview_pane_config(FsearchApplicationWindow *win);

void
fsearch_application_window_apply_statusbar_revealer_config(FsearchApplicationWindow *win);

void
fsearch_application_window_focus_search_entry(FsearchApplicationWindow *win);

GtkEntry *
fsearch_application_window_get_search_entry(FsearchApplicationWindow *self);

FsearchStatusbar *
fsearch_application_window_get_statusbar(FsearchApplicationWindow *self);

void
fsearch_application_window_update_query_flags(FsearchApplicationWindow *self);

void
fsearch_application_window_remove_model(FsearchApplicationWindow *self);

void
fsearch_application_window_set_database_index_progress(FsearchApplicationWindow *self, const char *text);

uint32_t
fsearch_application_window_get_num_rows(FsearchApplicationWindow *self);

gint
fsearch_application_window_get_active_filter(FsearchApplicationWindow *self);

void
fsearch_application_window_set_active_filter(FsearchApplicationWindow *self, guint active_filter);

void
fsearch_application_window_apply_search_revealer_config(FsearchApplicationWindow *win);

void
fsearch_application_window_added(FsearchApplicationWindow *win, FsearchApplication *app);

void
fsearch_application_window_removed(FsearchApplicationWindow *win, FsearchApplication *app);

void
fsearch_application_window_cancel_current_task(FsearchApplicationWindow *win);

void
fsearch_application_window_invert_selection(FsearchApplicationWindow *self);

void
fsearch_application_window_unselect_all(FsearchApplicationWindow *self);

void
fsearch_application_window_select_all(FsearchApplicationWindow *self);

uint32_t
fsearch_application_window_get_num_selected(FsearchApplicationWindow *self);

void
fsearch_application_window_selection_for_each(FsearchApplicationWindow *self,
                                              FsearchDatabaseForeachFunc func,
                                              gpointer user_data);

FsearchDatabaseEntryInfo *
fsearch_application_window_get_entry_info_for_row(FsearchApplicationWindow *self, uint32_t row_idx);

void
fsearch_application_window_toggle_app_menu(FsearchApplicationWindow *self);

// The current search with all of its options, but without a name
FsearchBookmark *
fsearch_application_window_get_search(FsearchApplicationWindow *self);

// Applies what is set for new windows in the options, which is nothing by default
void
fsearch_application_window_go_home(FsearchApplicationWindow *self);

void
fsearch_application_window_set_search(FsearchApplicationWindow *self, const FsearchBookmark *search);

// Goes to another one of the searches in this window, 0 is the one a new window starts with
void
fsearch_application_window_navigate(FsearchApplicationWindow *self, int offset);

void
fsearch_application_window_refresh(FsearchApplicationWindow *self);

// Makes the columns and the window just as large as they have to be
void
fsearch_application_window_auto_fit(FsearchApplicationWindow *self);

void
fsearch_application_window_apply_on_top(FsearchApplicationWindow *self);

G_END_DECLS
