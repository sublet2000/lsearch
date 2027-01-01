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

#define G_LOG_DOMAIN "fsearch-window"

#ifdef HAVE_CONFIG_H
#include <config.h>
#endif

#include "fsearch_bookmarks_ui.h"
#include "fsearch_column.h"
#include "fsearch_config.h"
#include "fsearch_database.h"
#include "fsearch_database_info.h"
#include "fsearch_database_search_info.h"
#include "fsearch_drag.h"
#include "fsearch_file_utils.h"
#include "fsearch_history_ui.h"
#include "fsearch_shortcuts_ui.h"
#include "fsearch_list_view.h"
#include "fsearch_listview_popup.h"
#include "fsearch_navigation.h"
#include "fsearch_result_view.h"
#include "fsearch_preview_pane.h"
#include "fsearch_statusbar.h"
#include "fsearch_window.h"
#include "fsearch_window_actions.h"
#include <glib/gi18n.h>
#include <math.h>

// How long a search has to stay before it can be found with "Back"
#define NAVIGATION_DELAY_MS 1000
#define WINDOW_SIZE_DELAY_MS 250

struct _FsearchApplicationWindow {
    GtkApplicationWindow parent_instance;

    GtkWidget *app_menu;
    GtkWidget *bookmarks_page;
    GtkWidget *filter_combobox;
    GtkWidget *filter_revealer;
    GtkWidget *headerbar_box;
    GtkWidget *listview_scrolled_window;
    GtkWidget *main_box;
    GtkWidget *menu_box;
    GtkWidget *overlay_database_empty;
    GtkWidget *overlay_database_loading;
    GtkWidget *overlay_database_updating;
    GtkWidget *overlay_query_empty;
    GtkWidget *overlay_results_empty;
    GtkWidget *overlay_results_sorting;
    GtkWidget *popover_update_button_stack;
    GtkWidget *search_box;
    GtkWidget *search_button_revealer;
    GtkWidget *search_entry;
    GtkWidget *main_stack;
    GtkWidget *main_database_overlay_stack;
    GtkWidget *main_result_overlay;
    GtkWidget *main_search_overlay_stack;

    GtkWidget *statusbar;
    // NULL if the preview pane was never shown
    GtkWidget *preview_paned;
    GtkWidget *preview_pane;

    char *active_filter_name;

    FsearchDatabase *db;
    FsearchDatabaseWork *work_search;
    // The last finished search, if files still have to be read for it
    FsearchDatabaseWork *work_read_files;
    FsearchDatabaseWork *work_sort;
    FsearchDatabaseWork *work_total_size;
    guint total_size_timeout_id;

    guint apply_overlay_timeout_id;
    int32_t apply_depth;
    bool applying_overlay_shown;

    uint32_t num_files_selected;
    uint32_t num_folders_selected;

    FsearchResultView *result_view;

    FsearchNavigation *navigation;
    guint navigation_timeout_id;
    // The last size which wasn't the one of a maximized or fullscreen window, or 0
    int normal_width;
    int normal_height;
    guint window_size_timeout_id;

    // What was typed while the results had the focus
    GString *jump_text;
    guint jump_timeout_id;
    // Enter was pressed before the search has finished
    bool select_result_after_search;
    // The text of the search entry gets selected when the mouse button is released
    bool select_search_on_release;
    // Smooth scrolling needs several events for a step
    double zoom_scroll_delta;
};

#define JUMP_TIMEOUT_MS 2000

typedef enum {
    OVERLAY_DATABASE,
    OVERLAY_DATABASE_EMPTY,
    OVERLAY_DATABASE_LOADING,
    OVERLAY_DATABASE_UPDATING,
    OVERLAY_QUERY_EMPTY,
    OVERLAY_RESULTS,
    OVERLAY_RESULTS_EMPTY,
    OVERLAY_RESULTS_SORTING,
    NUM_OVERLAYS,
} FsearchOverlay;

G_DEFINE_TYPE(FsearchApplicationWindow, fsearch_application_window, GTK_TYPE_APPLICATION_WINDOW)

static void
perform_search(FsearchApplicationWindow *win);

static void
show_overlay(FsearchApplicationWindow *win, FsearchOverlay overlay);

static void
fsearch_window_set_overlay_for_database_state(FsearchApplicationWindow *win, uint32_t num_items);

static void
on_filter_combobox_changed(GtkComboBox *widget, gpointer user_data);

static void
modify_selection(FsearchApplicationWindow *self, FsearchSelectionType type, int32_t start_idx, int32_t end_idx) {
    const guint win_id = gtk_application_window_get_id(GTK_APPLICATION_WINDOW(self));
    g_autoptr(FsearchDatabaseWork) work = fsearch_database_work_new_modify_selection(win_id, type, start_idx, end_idx);
    fsearch_database_queue_work(self->db, work);
}

static void
redraw_listview(FsearchApplicationWindow *self) {
    g_assert(FSEARCH_IS_APPLICATION_WINDOW(self));
    gtk_widget_queue_draw(GTK_WIDGET(self->result_view->list_view));
}

static FsearchFilter *
get_active_filter(FsearchApplicationWindow *win) {
    FsearchApplication *app = FSEARCH_APPLICATION_DEFAULT;
    FsearchConfig *config = fsearch_application_get_config(app);
    const uint32_t active_filter = gtk_combo_box_get_active(GTK_COMBO_BOX(win->filter_combobox));
    return fsearch_filter_manager_get_filter(config->filters, active_filter);
}

static FsearchQueryFlags
get_query_flags() {
    FsearchApplication *app = FSEARCH_APPLICATION_DEFAULT;
    FsearchConfig *config = fsearch_application_get_config(app);
    FsearchQueryFlags flags = 0;
    if (config->match_case) {
        flags |= QUERY_FLAG_MATCH_CASE;
    }
    if (config->auto_match_case) {
        flags |= QUERY_FLAG_AUTO_MATCH_CASE;
    }
    if (config->enable_regex) {
        flags |= QUERY_FLAG_REGEX;
    }
    if (config->match_whole_word) {
        flags |= QUERY_FLAG_WHOLE_WORD;
    }
    if (config->ignore_accents) {
        flags |= QUERY_FLAG_IGNORE_ACCENTS;
    }
    if (config->search_in_path) {
        flags |= QUERY_FLAG_SEARCH_IN_PATH;
    }
    if (config->auto_search_in_path) {
        flags |= QUERY_FLAG_AUTO_SEARCH_IN_PATH;
    }
    return flags;
}

static const char *
get_query_text(FsearchApplicationWindow *win) {
    return gtk_entry_get_text(GTK_ENTRY(win->search_entry));
}

static FsearchApplicationWindow *
get_window_for_id(uint32_t win_id) {
    FsearchApplication *app = FSEARCH_APPLICATION_DEFAULT;
    return FSEARCH_APPLICATION_WINDOW(gtk_application_get_window_by_id(GTK_APPLICATION(app), win_id));
}

static gboolean
is_empty_search(FsearchApplicationWindow *win) {
    const gchar *text = gtk_entry_get_text(GTK_ENTRY(win->search_entry));

    FsearchApplication *app = FSEARCH_APPLICATION_DEFAULT;
    FsearchConfig *config = fsearch_application_get_config(app);

    if (text && text[0] == '\0' && config->hide_results_on_empty_search) {
        return TRUE;
    }
    return FALSE;
}

static void
fsearch_window_listview_set_empty(FsearchApplicationWindow *self) {
    g_assert(FSEARCH_IS_APPLICATION_WINDOW(self));
    self->result_view->sort_order = fsearch_list_view_get_sort_order(self->result_view->list_view);
    self->result_view->sort_direction = fsearch_list_view_get_sort_direction(self->result_view->list_view);
    fsearch_list_view_set_config(self->result_view->list_view,
                                 0,
                                 self->result_view->sort_order,
                                 self->result_view->sort_direction);
}

static void
apply_overlay_reset(FsearchApplicationWindow *win) {
    if (win->apply_overlay_timeout_id) {
        g_source_remove(win->apply_overlay_timeout_id);
        win->apply_overlay_timeout_id = 0;
    }
    win->apply_depth = 0;
    win->applying_overlay_shown = false;
}

static gboolean
on_apply_overlay_timeout(gpointer user_data) {
    FsearchApplicationWindow *win = user_data;
    win->apply_overlay_timeout_id = 0;
    win->applying_overlay_shown = true;
    // Bring the database overlay stack to the front (over the results), then show the updating page.
    show_overlay(win, OVERLAY_DATABASE);
    show_overlay(win, OVERLAY_DATABASE_UPDATING);
    return G_SOURCE_REMOVE;
}

static void
on_database_apply_started(FsearchDatabase *db, gpointer user_data) {
    FsearchApplicationWindow *win = user_data;
    g_assert(FSEARCH_IS_APPLICATION_WINDOW(win));

    win->apply_depth++;
    if (win->apply_depth == 1 && !win->apply_overlay_timeout_id && !win->applying_overlay_shown) {
        win->apply_overlay_timeout_id = g_timeout_add(500, on_apply_overlay_timeout, win);
    }
}

static void
on_database_apply_finished(FsearchDatabase *db, gpointer user_data) {
    FsearchApplicationWindow *win = user_data;
    g_assert(FSEARCH_IS_APPLICATION_WINDOW(win));

    if (win->apply_depth > 0) {
        win->apply_depth--;
    }
    if (win->apply_depth > 0) {
        // Probably won't ever be reached in practice, since no two index updates will be applied simultanously
        // But still we should correctly handle this case and still keep the overlay up
        return;
    }

    if (win->apply_overlay_timeout_id) {
        g_source_remove(win->apply_overlay_timeout_id);
        win->apply_overlay_timeout_id = 0;
    }
    if (win->applying_overlay_shown) {
        win->applying_overlay_shown = false;
        // No need to perform a new search here, the results will be updated inplace and we receive a content changed
        // signal
        FsearchApplication *app = FSEARCH_APPLICATION_DEFAULT;
        fsearch_window_set_overlay_for_database_state(win, fsearch_application_get_num_db_entries(app));
    }
}

static void
database_load_started(FsearchApplicationWindow *win) {
    apply_overlay_reset(win);
    show_overlay(win, OVERLAY_DATABASE_LOADING);
}

static void
database_scan_started(FsearchApplicationWindow *win) {
    apply_overlay_reset(win);
    show_overlay(win, OVERLAY_DATABASE_UPDATING);

    GtkWidget *cancel_update_button = gtk_stack_get_child_by_name(GTK_STACK(win->popover_update_button_stack),
                                                                  "cancel_database_update");
    if (cancel_update_button) {
        gtk_stack_set_visible_child(GTK_STACK(win->popover_update_button_stack), cancel_update_button);
    }
}

static void
remove_search_entry_icons(FsearchApplicationWindow *win) {
    if (fsearch_application_get_config(FSEARCH_APPLICATION_DEFAULT)->windows_style) {
        gtk_entry_set_icon_from_icon_name(GTK_ENTRY(win->search_entry), GTK_ENTRY_ICON_PRIMARY, NULL);
        gtk_entry_set_icon_from_icon_name(GTK_ENTRY(win->search_entry), GTK_ENTRY_ICON_SECONDARY, NULL);
    }
}

static void
update_title(FsearchApplicationWindow *win) {
    const char *text = get_query_text(win);
    g_autofree char *title = fsearch_application_get_config(FSEARCH_APPLICATION_DEFAULT)->windows_style && *text
                               ? g_strdup_printf("%s - %s", text, g_get_application_name())
                               : g_strdup(g_get_application_name());
    gtk_window_set_title(GTK_WINDOW(win), title);
}

static void
apply_style(FsearchApplicationWindow *win) {
    const FsearchConfig *config = fsearch_application_get_config(FSEARCH_APPLICATION_DEFAULT);
    const bool windows_style = config->windows_style;
    GtkEntry *entry = GTK_ENTRY(win->search_entry);
    if (windows_style) {
        gtk_entry_set_placeholder_text(entry, NULL);
        remove_search_entry_icons(win);
    }
    else {
        gtk_entry_set_placeholder_text(entry, _("Search…"));
        gtk_entry_set_icon_from_icon_name(entry, GTK_ENTRY_ICON_PRIMARY, "edit-find-symbolic");
        gtk_entry_set_icon_from_icon_name(entry,
                                          GTK_ENTRY_ICON_SECONDARY,
                                          *get_query_text(win) ? "edit-clear-symbolic" : NULL);
    }
    fsearch_list_view_set_windows_style(win->result_view->list_view, windows_style);
    fsearch_list_view_set_select_column(win->result_view->list_view,
                                        config_is_only_name_selectable(config) ? DATABASE_INDEX_PROPERTY_NAME : -1);
    fsearch_statusbar_set_windows_style(FSEARCH_STATUSBAR(win->statusbar), windows_style);
    fsearch_statusbar_set_show_result_count(FSEARCH_STATUSBAR(win->statusbar), config->show_result_count_with_selection);
    update_title(win);
}

static void
fsearch_window_apply_menubar_config(FsearchApplicationWindow *win) {
    FsearchConfig *config = fsearch_application_get_config(FSEARCH_APPLICATION_DEFAULT);
    gtk_widget_set_visible(win->menu_box, config->show_menubar);
    gtk_widget_set_visible(win->app_menu, !config->show_menubar);

    if (config->show_menubar) {
        gtk_window_set_titlebar(GTK_WINDOW(win), NULL);

        g_object_ref(G_OBJECT(win->search_box));
        gtk_container_remove(GTK_CONTAINER(win->headerbar_box), win->search_box);
        gtk_box_pack_start(GTK_BOX(win->menu_box), win->search_box, TRUE, TRUE, 0);
        gtk_box_reorder_child(GTK_BOX(win->menu_box), win->search_box, 0);
        g_object_unref(G_OBJECT(win->search_box));
    }
    else {
        GtkStyleContext *list_style = gtk_widget_get_style_context(win->listview_scrolled_window);
        gtk_style_context_add_class(list_style, "results_frame_csd_mode");
    }
    // ensure search entry still has focus after reordering the search_box
    gtk_widget_grab_focus(win->search_entry);
}

static void
fsearch_window_set_overlay_for_database_state(FsearchApplicationWindow *win, uint32_t num_items) {
    FsearchApplication *app = FSEARCH_APPLICATION_DEFAULT;
    if (num_items > 0) {
        show_overlay(win, OVERLAY_RESULTS);
        return;
    }

    FsearchDatabaseState state = fsearch_application_get_db_state(app);
    show_overlay(win, OVERLAY_DATABASE);
    if (state == FSEARCH_DATABASE_STATE_LOADING) {
        show_overlay(win, OVERLAY_DATABASE_LOADING);
    }
    else if (state == FSEARCH_DATABASE_STATE_SCANNING) {
        show_overlay(win, OVERLAY_DATABASE_UPDATING);
    }
    else {
        show_overlay(win, OVERLAY_DATABASE_EMPTY);
    }
}

static void
apply_filter_config(FsearchApplicationWindow *win) {
    FsearchApplication *app = FSEARCH_APPLICATION_DEFAULT;
    FsearchConfig *config = fsearch_application_get_config(app);
    g_signal_handlers_block_by_func(win->filter_combobox, on_filter_combobox_changed, win);
    gtk_combo_box_text_remove_all(GTK_COMBO_BOX_TEXT(win->filter_combobox));

    uint32_t active_filter = 0;
    for (uint32_t i = 0; i < fsearch_filter_manager_get_num_filters(config->filters); ++i) {
        FsearchFilter *filter = fsearch_filter_manager_get_filter(config->filters, i);
        if (filter && filter->name) {
            if (win->active_filter_name && !strcmp(win->active_filter_name, filter->name)) {
                // in order to restore the previously active filter we remember the index of the filter which matches
                // the active filter name
                active_filter = i;
            }
            gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(win->filter_combobox), NULL, filter->name);
            g_clear_pointer(&filter, fsearch_filter_unref);
        }
    }
    g_signal_handlers_unblock_by_func(win->filter_combobox, on_filter_combobox_changed, win);
    gtk_combo_box_set_active(GTK_COMBO_BOX(win->filter_combobox), (int32_t)active_filter);

    perform_search(win);
}

static void
fsearch_window_apply_config(FsearchApplicationWindow *self) {
    g_assert(FSEARCH_IS_APPLICATION_WINDOW(self));
    FsearchApplication *app = FSEARCH_APPLICATION_DEFAULT;
    FsearchConfig *config = fsearch_application_get_config(app);

    if (config->restore_window_size) {
        gtk_window_set_default_size(GTK_WINDOW(self), config->window_width, config->window_height);
    }
    fsearch_application_window_apply_search_revealer_config(self);
    fsearch_application_window_apply_statusbar_revealer_config(self);
    fsearch_application_window_apply_preview_pane_config(self);
    apply_filter_config(self);

    const uint32_t num_items = fsearch_application_get_num_db_entries(app);
    fsearch_window_set_overlay_for_database_state(self, num_items);
}

static void
fsearch_application_window_constructed(GObject *object) {
    FsearchApplicationWindow *self = (FsearchApplicationWindow *)object;
    g_assert(FSEARCH_IS_APPLICATION_WINDOW(self));

    G_OBJECT_CLASS(fsearch_application_window_parent_class)->constructed(object);

    FsearchApplication *app = FSEARCH_APPLICATION_DEFAULT;
    self->work_search = NULL;
    self->work_read_files = NULL;
    self->work_sort = NULL;
    self->work_total_size = NULL;
    self->total_size_timeout_id = 0;

    fsearch_window_apply_menubar_config(self);
    apply_style(self);

    switch (fsearch_application_get_db_state(app)) {
    case FSEARCH_DATABASE_STATE_LOADING:
        database_load_started(self);
        break;
    case FSEARCH_DATABASE_STATE_SCANNING:
        database_scan_started(self);
        break;
    default:
        break;
    }
}

static void
cancel_reading_files(FsearchApplicationWindow *win) {
    if (win->work_read_files) {
        fsearch_database_work_cancel(win->work_read_files);
        g_clear_pointer(&win->work_read_files, fsearch_database_work_unref);
    }
}

static void
cancel_total_size(FsearchApplicationWindow *win) {
    if (win->total_size_timeout_id) {
        g_source_remove(win->total_size_timeout_id);
        win->total_size_timeout_id = 0;
    }
    if (win->work_total_size) {
        fsearch_database_work_cancel(win->work_total_size);
        g_clear_pointer(&win->work_total_size, fsearch_database_work_unref);
    }
}

static gboolean
on_total_size_timeout(gpointer user_data) {
    FsearchApplicationWindow *win = user_data;
    win->total_size_timeout_id = 0;
    win->work_total_size = fsearch_database_work_new_get_total_size(
        gtk_application_window_get_id(GTK_APPLICATION_WINDOW(win)));
    fsearch_database_queue_work(win->db, win->work_total_size);
    return G_SOURCE_REMOVE;
}

static void
queue_total_size(FsearchApplicationWindow *win) {
    // It takes a moment with many results, so don't get in the way of typing and drawing
    cancel_total_size(win);
    const FsearchConfig *config = fsearch_application_get_config(FSEARCH_APPLICATION_DEFAULT);
    if (config->windows_style && !config->show_size_in_statusbar) {
        fsearch_statusbar_set_search_results_size(FSEARCH_STATUSBAR(win->statusbar), NULL);
        fsearch_statusbar_set_selection_size(FSEARCH_STATUSBAR(win->statusbar), NULL);
        return;
    }
    win->total_size_timeout_id = g_timeout_add(100, on_total_size_timeout, win);
}

static void
on_total_size_ready(FsearchDatabase *db, guint id, FsearchDatabaseSearchInfo *info, gpointer self) {
    FsearchApplicationWindow *win = get_window_for_id(id);
    // Without the work something has changed in the meantime, and there will be another signal
    if (!win || win != self || !win->work_total_size) {
        return;
    }
    g_clear_pointer(&win->work_total_size, fsearch_database_work_unref);

    const FsearchSizeFormat size_format = config_get_size_format(
        fsearch_application_get_config(FSEARCH_APPLICATION_DEFAULT));
    FsearchStatusbar *sb = FSEARCH_STATUSBAR(win->statusbar);

    g_autofree char *size = fsearch_file_utils_get_size_formatted(fsearch_database_search_info_get_total_size(info),
                                                                  size_format);
    fsearch_statusbar_set_search_results_size(sb, fsearch_database_search_info_get_num_entries(info) > 0 ? size : NULL);

    g_autofree char *size_selected = fsearch_file_utils_get_size_formatted(
        fsearch_database_search_info_get_total_size_selected(info),
        size_format);
    fsearch_statusbar_set_selection_size(sb, size_selected);
}

static void
fsearch_application_window_finalize(GObject *object) {
    FsearchApplicationWindow *self = (FsearchApplicationWindow *)object;
    g_assert(FSEARCH_IS_APPLICATION_WINDOW(self));

    if (self->apply_overlay_timeout_id) {
        g_source_remove(self->apply_overlay_timeout_id);
        self->apply_overlay_timeout_id = 0;
    }
    g_clear_handle_id(&self->navigation_timeout_id, g_source_remove);
    g_clear_handle_id(&self->window_size_timeout_id, g_source_remove);
    g_clear_pointer(&self->navigation, fsearch_navigation_free);
    g_clear_handle_id(&self->jump_timeout_id, g_source_remove);
    if (self->jump_text) {
        g_string_free(g_steal_pointer(&self->jump_text), TRUE);
    }
    g_clear_pointer(&self->active_filter_name, free);
    g_clear_pointer(&self->result_view, fsearch_result_view_free);
    g_clear_pointer(&self->work_search, fsearch_database_work_unref);
    g_clear_pointer(&self->work_sort, fsearch_database_work_unref);
    cancel_reading_files(self);
    cancel_total_size(self);
    g_clear_object(&self->db);

    G_OBJECT_CLASS(fsearch_application_window_parent_class)->finalize(object);
}

static void
show_overlay(FsearchApplicationWindow *win, FsearchOverlay overlay) {
    switch (overlay) {
    case OVERLAY_RESULTS:
        gtk_stack_set_visible_child(GTK_STACK(win->main_stack), win->main_result_overlay);
        break;
    case OVERLAY_RESULTS_EMPTY:
        gtk_stack_set_visible_child(GTK_STACK(win->main_search_overlay_stack), win->overlay_results_empty);
        break;
    case OVERLAY_RESULTS_SORTING:
        gtk_stack_set_visible_child(GTK_STACK(win->main_stack), win->overlay_results_sorting);
        break;
    case OVERLAY_DATABASE:
        gtk_stack_set_visible_child(GTK_STACK(win->main_stack), win->main_database_overlay_stack);
        break;
    case OVERLAY_DATABASE_EMPTY:
        gtk_stack_set_visible_child(GTK_STACK(win->main_database_overlay_stack), win->overlay_database_empty);
        break;
    case OVERLAY_QUERY_EMPTY:
        gtk_stack_set_visible_child(GTK_STACK(win->main_search_overlay_stack), win->overlay_query_empty);
        break;
    case OVERLAY_DATABASE_LOADING:
        gtk_stack_set_visible_child(GTK_STACK(win->main_database_overlay_stack), win->overlay_database_loading);
        break;
    case OVERLAY_DATABASE_UPDATING:
        gtk_stack_set_visible_child(GTK_STACK(win->main_database_overlay_stack), win->overlay_database_updating);
        break;
    default:
        gtk_stack_set_visible_child(GTK_STACK(win->main_stack), win->main_result_overlay);
        g_debug("[win] overlay %d unknown", overlay);
    }
}

static void
copy_path(FsearchDatabaseEntry *entry, gpointer user_data) {
    char **path = user_data;
    if (!*path && entry) {
        g_autoptr(GString) full_path = db_entry_get_path_full(entry);
        *path = full_path ? g_strdup(full_path->str) : NULL;
    }
}

static void
update_preview_pane(FsearchApplicationWindow *win) {
    if (!win->preview_pane || !gtk_widget_get_visible(win->preview_pane)) {
        return;
    }
    const uint32_t num_selected = win->num_files_selected + win->num_folders_selected;
    g_autofree char *path = NULL;
    if (num_selected == 1) {
        fsearch_application_window_selection_for_each(win, copy_path, &path);
    }
    g_autofree char *message = num_selected > 1
                                 ? g_strdup_printf(ngettext("%u item selected", "%u items selected", num_selected), num_selected)
                                 : g_strdup(_("Select a file to see its preview"));
    fsearch_preview_pane_set_file(win->preview_pane, path, message);
}

static bool
is_windows_style(void) {
    // Everything simply shows an empty list if there's nothing to show
    return fsearch_application_get_config(FSEARCH_APPLICATION_DEFAULT)->windows_style;
}

static void
get_item_text(FsearchDatabaseEntry *entry, gpointer user_data) {
    char **text = user_data;
    if (*text || !entry) {
        return;
    }
    const FsearchConfig *config = fsearch_application_get_config(FSEARCH_APPLICATION_DEFAULT);
    g_autoptr(GString) path = db_entry_get_path(entry);
    g_autofree char *display_path = g_filename_display_name(path ? path->str : "");
    g_autofree char *size = fsearch_file_utils_get_size_formatted(db_entry_get_size(entry),
                                                                  config_get_size_format(config));
    g_autofree char *time = fsearch_column_format_time(db_entry_get_mtime(entry), config->date_format);
    *text = g_strdup_printf(_("Size: %s, Date Modified: %s, Path: %s"), size, time, display_path);
}

static void
update_selected_item_text(FsearchApplicationWindow *win) {
    g_autofree char *text = NULL;
    const FsearchConfig *config = fsearch_application_get_config(FSEARCH_APPLICATION_DEFAULT);
    if (config->windows_style && config->show_selected_item_in_statusbar
        && win->num_files_selected + win->num_folders_selected == 1) {
        fsearch_application_window_selection_for_each(win, get_item_text, &text);
    }
    fsearch_statusbar_set_selected_item_text(FSEARCH_STATUSBAR(win->statusbar), text);
}

static void
apply_search_info(FsearchApplicationWindow *win, FsearchDatabaseSearchInfo *info, bool reset_view) {
    if (!info) {
        return;
    }
    g_autoptr(FsearchQuery) query = fsearch_database_search_info_get_query(info);
    if (query) {
        fsearch_statusbar_set_revealer_visibility(FSEARCH_STATUSBAR(win->statusbar),
                                                  FSEARCH_STATUSBAR_REVEALER_SMART_MATCH_CASE,
                                                  query->triggers_auto_match_case);
        fsearch_statusbar_set_revealer_visibility(FSEARCH_STATUSBAR(win->statusbar),
                                                  FSEARCH_STATUSBAR_REVEALER_SMART_SEARCH_IN_PATH,
                                                  query->triggers_auto_match_path);
    }
    fsearch_statusbar_set_revealer_visibility(FSEARCH_STATUSBAR(win->statusbar),
                                              FSEARCH_STATUSBAR_REVEALER_PARTIAL_RESULTS,
                                              !fsearch_database_search_info_get_is_complete(info));

    win->num_files_selected = fsearch_database_search_info_get_num_files_selected(info);
    win->num_folders_selected = fsearch_database_search_info_get_num_folders_selected(info);

    win->result_view->sort_order = fsearch_database_search_info_get_sort_order(info);
    win->result_view->sort_direction = fsearch_database_search_info_get_sort_direction(info);

    const uint32_t num_rows = fsearch_database_search_info_get_num_entries(info);
    fsearch_statusbar_set_num_search_results(FSEARCH_STATUSBAR(win->statusbar), num_rows);

    const uint32_t num_files = fsearch_database_search_info_get_num_files(info);
    const uint32_t num_folders = fsearch_database_search_info_get_num_folders(info);
    fsearch_statusbar_set_selection(FSEARCH_STATUSBAR(win->statusbar),
                                    win->num_files_selected,
                                    win->num_folders_selected,
                                    num_files,
                                    num_folders);

    if (reset_view) {
        fsearch_statusbar_set_search_results_size(FSEARCH_STATUSBAR(win->statusbar), NULL);
        fsearch_statusbar_set_selection_size(FSEARCH_STATUSBAR(win->statusbar), NULL);
    }
    queue_total_size(win);
    update_selected_item_text(win);
    update_preview_pane(win);

    fsearch_result_view_row_cache_reset(win->result_view);

    const bool empty_search = is_empty_search(win);
    if (reset_view) {
        fsearch_list_view_set_config(win->result_view->list_view,
                                     empty_search ? 0 : num_rows,
                                     win->result_view->sort_order,
                                     win->result_view->sort_direction);
    }
    else {
        fsearch_list_view_update(win->result_view->list_view,
                                 empty_search ? 0 : num_rows,
                                 win->result_view->sort_order,
                                 win->result_view->sort_direction);
    }
    fsearch_window_actions_update(win);

    if (empty_search && !is_windows_style()) {
        show_overlay(win, OVERLAY_QUERY_EMPTY);
        gtk_widget_show(win->main_search_overlay_stack);
    }
    else if (num_rows == 0 && !win->work_read_files && !is_windows_style()) {
        show_overlay(win, OVERLAY_RESULTS_EMPTY);
        gtk_widget_show(win->main_search_overlay_stack);
    }
    else {
        gtk_widget_hide(win->main_search_overlay_stack);
    }
}

// Detects a finished signal from a sort that was already superseded by a newer one.
static bool
sort_info_matches_tracked_work(FsearchApplicationWindow *win, FsearchDatabaseSearchInfo *info) {
    if (!win->work_sort) {
        return false;
    }
    return fsearch_database_work_sort_get_sort_order(win->work_sort) == fsearch_database_search_info_get_sort_order(info)
        && fsearch_database_work_sort_get_sort_direction(win->work_sort) == fsearch_database_search_info_get_sort_direction(info);
}

static void
on_sort_finished(FsearchDatabase *db, guint id, FsearchDatabaseSearchInfo *info, gpointer user_data) {
    FsearchApplicationWindow *win = get_window_for_id(id);

    if (win) {
        if (!sort_info_matches_tracked_work(win, info)) {
            return;
        }
        apply_search_info(win, info, true);

        g_clear_pointer(&win->work_sort, fsearch_database_work_unref);
    }
}

static void
on_sort_started(FsearchDatabase *db, gpointer data, gpointer user_data) {
    const guint win_id = GPOINTER_TO_UINT(data);
    FsearchApplicationWindow *win = get_window_for_id(win_id);
    if (win) {
        fsearch_statusbar_set_sort_status_delayed(FSEARCH_STATUSBAR(win->statusbar));
    }
}

static void
on_selection_changed(FsearchDatabase *db, guint id, FsearchDatabaseSearchInfo *info, gpointer self) {
    FsearchApplicationWindow *win = get_window_for_id(id);

    if (win) {
        apply_search_info(win, info, false);
    }
}

// Detects a finished signal from a search that was already superseded by a newer one.
static bool
search_info_matches_tracked_work(FsearchApplicationWindow *win, FsearchDatabaseSearchInfo *info) {
    // There's no info when the search was done before the index has been loaded
    if (!win->work_search || !info) {
        return false;
    }
    g_autoptr(FsearchQuery) tracked_query = fsearch_database_work_search_get_query(win->work_search);
    g_autoptr(FsearchQuery) info_query = fsearch_database_search_info_get_query(info);
    return tracked_query == info_query;
}

static void
select_most_opened_result(FsearchApplicationWindow *win) {
    win->select_result_after_search = false;
    const guint win_id = gtk_application_window_get_id(GTK_APPLICATION_WINDOW(win));
    fsearch_list_view_select_row(win->result_view->list_view,
                                 (int)fsearch_database_find_result(win->db, win_id, NULL, 0));
}

static void
on_search_finished(FsearchDatabase *db, guint id, FsearchDatabaseSearchInfo *info, gpointer self) {
    FsearchApplicationWindow *win = get_window_for_id(id);

    if (win) {
        if (!search_info_matches_tracked_work(win, info)) {
            return;
        }
        g_autoptr(FsearchQuery) query = fsearch_database_search_info_get_query(info);
        if (query->file_tests && !fsearch_database_search_info_get_is_complete(info)) {
            win->work_read_files = g_steal_pointer(&win->work_search);
        }
        fsearch_statusbar_set_search_progress(FSEARCH_STATUSBAR(win->statusbar), 0, 0);
        apply_search_info(win, info, true);
        g_clear_pointer(&win->work_search, fsearch_database_work_unref);
        if (win->select_result_after_search) {
            select_most_opened_result(win);
        }
    }
}

static void
on_search_progress(FsearchDatabase *db, guint id, guint num_read, guint num_files, gpointer self) {
    FsearchApplicationWindow *win = get_window_for_id(id);
    if (!win || win != self) {
        return;
    }
    if (num_files == 0) {
        g_clear_pointer(&win->work_read_files, fsearch_database_work_unref);
        if (fsearch_list_view_get_num_rows(win->result_view->list_view) == 0 && !is_empty_search(win)
            && !is_windows_style()) {
            show_overlay(win, OVERLAY_RESULTS_EMPTY);
            gtk_widget_show(win->main_search_overlay_stack);
        }
    }
    fsearch_statusbar_set_search_progress(FSEARCH_STATUSBAR(win->statusbar), num_read, num_files);
}

static void
on_search_started(FsearchDatabase *db, gpointer data, gpointer user_data) {
    const guint win_id = GPOINTER_TO_UINT(data);
    FsearchApplicationWindow *win = get_window_for_id(win_id);

    if (win) {
        fsearch_statusbar_set_query_status_delayed(FSEARCH_STATUSBAR(win->statusbar));
    }
    return;
}

static void
visit_search(FsearchApplicationWindow *win) {
    g_clear_handle_id(&win->navigation_timeout_id, g_source_remove);
    g_autoptr(FsearchBookmark) search = fsearch_application_window_get_search(win);
    fsearch_navigation_visit(win->navigation, search);
}

static gboolean
on_navigation_timeout(gpointer user_data) {
    FsearchApplicationWindow *win = user_data;
    win->navigation_timeout_id = 0;
    visit_search(win);
    return G_SOURCE_REMOVE;
}

void
fsearch_application_window_apply_on_top(FsearchApplicationWindow *win) {
    const FsearchConfig *config = fsearch_application_get_config(FSEARCH_APPLICATION_DEFAULT);
    gtk_window_set_keep_above(GTK_WINDOW(win),
                              config->on_top == CONFIG_ON_TOP_ALWAYS
                                  || (config->on_top == CONFIG_ON_TOP_WHILE_SEARCHING && *get_query_text(win)));
}

static void
clear_jump_text(FsearchApplicationWindow *win) {
    g_clear_handle_id(&win->jump_timeout_id, g_source_remove);
    if (win->jump_text->len > 0) {
        g_string_truncate(win->jump_text, 0);
        fsearch_statusbar_set_jump_text(FSEARCH_STATUSBAR(win->statusbar), NULL);
    }
}

static gboolean
on_jump_timeout(gpointer user_data) {
    FsearchApplicationWindow *win = user_data;
    win->jump_timeout_id = 0;
    clear_jump_text(win);
    return G_SOURCE_REMOVE;
}

// Selects the next result whose name starts with everything that was typed so far
static void
jump_to_text(FsearchApplicationWindow *win, bool is_first_char) {
    const guint win_id = gtk_application_window_get_id(GTK_APPLICATION_WINDOW(win));
    FsearchListView *list_view = win->result_view->list_view;
    const int cursor_idx = fsearch_list_view_get_cursor(list_view);
    const uint32_t start_idx = cursor_idx < 0 ? 0 : (uint32_t)cursor_idx + (is_first_char ? 1 : 0);

    int64_t idx = fsearch_database_find_result(win->db, win_id, win->jump_text->str, start_idx);
    if (idx < 0 && !is_first_char) {
        // The same letter again goes to the next name with this letter
        const char *text = win->jump_text->str;
        const gunichar first_char = g_utf8_get_char(text);
        bool is_same_char = true;
        for (const char *c = text; *c; c = g_utf8_next_char(c)) {
            is_same_char &= g_utf8_get_char(c) == first_char;
        }
        if (is_same_char) {
            g_autofree char *letter = g_strndup(text, g_utf8_next_char(text) - text);
            idx = fsearch_database_find_result(win->db, win_id, letter, (uint32_t)MAX(cursor_idx, 0) + 1);
        }
    }
    if (idx >= 0) {
        fsearch_list_view_select_row(list_view, (int)idx);
    }
}

static gboolean
handle_jump_key(FsearchApplicationWindow *win, const GdkEventKey *event) {
    if (event->state & (GDK_CONTROL_MASK | GDK_MOD1_MASK | GDK_SUPER_MASK | GDK_META_MASK)) {
        return GDK_EVENT_PROPAGATE;
    }
    GString *text = win->jump_text;
    if (event->keyval == GDK_KEY_BackSpace && text->len > 0) {
        g_string_truncate(text, g_utf8_find_prev_char(text->str, text->str + text->len) - text->str);
        if (text->len == 0) {
            clear_jump_text(win);
            return GDK_EVENT_STOP;
        }
        jump_to_text(win, false);
    }
    else {
        const gunichar c = gdk_keyval_to_unicode(event->keyval);
        // A space at the beginning selects the row
        if (!g_unichar_isprint(c) || (text->len == 0 && g_unichar_isspace(c))) {
            return GDK_EVENT_PROPAGATE;
        }
        const bool is_first_char = text->len == 0;
        g_string_append_unichar(text, c);
        jump_to_text(win, is_first_char);
    }
    fsearch_statusbar_set_jump_text(FSEARCH_STATUSBAR(win->statusbar), text->str);
    g_clear_handle_id(&win->jump_timeout_id, g_source_remove);
    win->jump_timeout_id = g_timeout_add(JUMP_TIMEOUT_MS, on_jump_timeout, win);
    return GDK_EVENT_STOP;
}

static void
perform_search(FsearchApplicationWindow *win) {
    if (!win) {
        return;
    }

    update_title(win);
    fsearch_application_window_apply_on_top(win);
    clear_jump_text(win);
    win->select_result_after_search = false;

    // Not every letter of a search is a place to go back to
    g_clear_handle_id(&win->navigation_timeout_id, g_source_remove);
    win->navigation_timeout_id = g_timeout_add(NAVIGATION_DELAY_MS, on_navigation_timeout, win);

    const gchar *text = get_query_text(win);
    const guint win_id = gtk_application_window_get_id(GTK_APPLICATION_WINDOW(win));
    FsearchFilter *filter = get_active_filter(win);
    FsearchConfig *config = fsearch_application_get_config(FSEARCH_APPLICATION_DEFAULT);
    g_autoptr(FsearchQuery) query = fsearch_query_new(text, filter, config->filters, get_query_flags(), "test");
    if (win->work_search) {
        fsearch_database_work_cancel(win->work_search);
    }
    cancel_reading_files(win);
    g_clear_pointer(&win->work_search, fsearch_database_work_unref);
    win->work_search = fsearch_database_work_new_search(win_id,
                                                        query,
                                                        fsearch_list_view_get_sort_order(win->result_view->list_view),
                                                        fsearch_list_view_get_sort_direction(win->result_view->list_view));
    g_clear_pointer(&filter, fsearch_filter_unref);
    fsearch_database_queue_work(win->db, win->work_search);
}

static void
on_fsearch_list_view_popup(FsearchListView *view, gboolean has_selection, gpointer user_data) {
    FsearchApplicationWindow *win = user_data;
    const guint win_id = gtk_application_window_get_id(GTK_APPLICATION_WINDOW(win));

    clear_jump_text(win);
    if (has_selection) {
        listview_popup_menu(GTK_WIDGET(win), win->db, win_id);
    }
    else {
        listview_popup_background_menu(GTK_WIDGET(win));
    }
}

static gboolean
on_listview_scroll_event(GtkWidget *widget, GdkEventScroll *event, gpointer user_data) {
    FsearchApplicationWindow *win = user_data;
    if (!(event->state & GDK_CONTROL_MASK)) {
        return GDK_EVENT_PROPAGATE;
    }
    // Scrolling up makes everything larger
    if (event->direction == GDK_SCROLL_SMOOTH) {
        win->zoom_scroll_delta -= event->delta_y;
    }
    else if (event->direction == GDK_SCROLL_UP || event->direction == GDK_SCROLL_DOWN) {
        win->zoom_scroll_delta = event->direction == GDK_SCROLL_UP ? 1 : -1;
    }
    if (fabs(win->zoom_scroll_delta) >= 1) {
        g_action_group_activate_action(G_ACTION_GROUP(win),
                                       "change_thumbnail_size",
                                       g_variant_new_int32(win->zoom_scroll_delta > 0 ? 1 : -1));
        win->zoom_scroll_delta = 0;
    }
    return GDK_EVENT_STOP;
}

static gboolean
on_listview_focus_out_event(GtkWidget *widget, GdkEvent *event, gpointer user_data) {
    clear_jump_text(user_data);
    return GDK_EVENT_PROPAGATE;
}

static gboolean
on_listview_key_press_event(GtkWidget *widget, GdkEvent *event, gpointer user_data) {
    FsearchApplicationWindow *win = user_data;
    g_assert(FSEARCH_IS_APPLICATION_WINDOW(win));
    return fsearch_shortcuts_ui_handle_key(win, event) || handle_jump_key(win, &event->key);
}

static void
on_fsearch_list_view_row_activated(FsearchListView *view, FsearchDatabaseIndexProperty col, int row_idx, gpointer user_data) {
    FsearchApplicationWindow *self = user_data;

    FsearchConfig *config = fsearch_application_get_config(FSEARCH_APPLICATION_DEFAULT);
    const bool launch_folder = config->double_click_path && col == DATABASE_INDEX_PROPERTY_PATH;
    if (!launch_folder && col != DATABASE_INDEX_PROPERTY_NAME && config->thumbnail_size == 0
        && config_is_only_name_selectable(config)) {
        return;
    }

    fsearch_window_action_open_row(self, (uint32_t)row_idx, launch_folder);
}

static void
on_search_entry_changed(GtkEntry *entry, gpointer user_data) {
    FsearchApplicationWindow *win = user_data;
    g_assert(FSEARCH_IS_APPLICATION_WINDOW(win));

    FsearchConfig *config = fsearch_application_get_config(FSEARCH_APPLICATION_DEFAULT);

    if (config->search_as_you_type) {
        perform_search(win);
    }
}

static char *
on_listview_query_tooltip(PangoLayout *layout,
                          uint32_t row_height,
                          uint32_t row_idx,
                          FsearchListViewColumn *col,
                          gpointer user_data) {
    FsearchApplicationWindow *win = FSEARCH_APPLICATION_WINDOW(user_data);
    return fsearch_result_view_query_tooltip(win->result_view, row_idx, col, layout, row_height);
}

static void
on_listview_draw_row(cairo_t *cr,
                     GdkWindow *bin_window,
                     PangoLayout *layout,
                     GtkStyleContext *context,
                     GList *columns,
                     cairo_rectangle_int_t *rect,
                     uint32_t row,
                     gboolean row_selected,
                     gboolean row_focused,
                     gboolean row_hovered,
                     gboolean right_to_left_text,
                     gpointer user_data) {
    FsearchApplicationWindow *win = FSEARCH_APPLICATION_WINDOW(user_data);

    if (!columns) {
        fsearch_result_view_draw_thumbnail(win->result_view,
                                           cr,
                                           bin_window,
                                           layout,
                                           context,
                                           rect,
                                           row,
                                           row_selected,
                                           row_focused,
                                           row_hovered);
        return;
    }

    fsearch_result_view_draw_row(win->result_view,
                                 cr,
                                 bin_window,
                                 layout,
                                 context,
                                 columns,
                                 rect,
                                 row,
                                 row_selected,
                                 row_focused,
                                 row_hovered,
                                 right_to_left_text);
}

static void
on_listview_sort(int sort_order, FsearchSortDirection sort_direction, gpointer user_data) {
    FsearchApplicationWindow *win = FSEARCH_APPLICATION_WINDOW(user_data);
    const guint win_id = gtk_application_window_get_id(GTK_APPLICATION_WINDOW(win));

    if (win->work_sort) {
        fsearch_database_work_cancel(win->work_sort);
    }
    g_clear_pointer(&win->work_sort, fsearch_database_work_unref);
    win->work_sort = fsearch_database_work_new_sort(win_id, sort_order, sort_direction);

    fsearch_database_queue_work(win->db, win->work_sort);
}

static int
on_listview_column_width(PangoLayout *layout,
                         uint32_t row_height,
                         uint32_t row,
                         FsearchListViewColumn *col,
                         gpointer user_data) {
    FsearchApplicationWindow *win = FSEARCH_APPLICATION_WINDOW(user_data);
    return fsearch_result_view_get_column_width(win->result_view, row, col, layout, row_height);
}

static bool
is_sorted_descending_first(FsearchDatabaseIndexProperty property, const FsearchConfig *config) {
    switch (property) {
    case DATABASE_INDEX_PROPERTY_SIZE:
    case DATABASE_INDEX_PROPERTY_RUN_COUNT:
        return config->sort_size_descending_first;
    case DATABASE_INDEX_PROPERTY_MODIFICATION_TIME:
    case DATABASE_INDEX_PROPERTY_CREATION_TIME:
    case DATABASE_INDEX_PROPERTY_ACCESS_TIME:
    case DATABASE_INDEX_PROPERTY_LAST_RUN_TIME:
        return config->sort_date_descending_first;
    default:
        return false;
    }
}

static void
add_columns(FsearchListView *view, FsearchConfig *config) {
    const bool restore = config->restore_column_config;
    const FsearchDatabaseIndexPropertyFlags index_flags = config_get_index_flags(config);

    g_autoptr(GPtrArray) columns = fsearch_column_get_all(restore ? config->column_order : NULL);
    for (uint32_t i = 0; i < columns->len; ++i) {
        const FsearchColumn *column = g_ptr_array_index(columns, i);
        const bool visible = restore ? fsearch_column_get_visible(column, config) : column->visible_by_default;
        FsearchListViewColumn *col = fsearch_list_view_column_new(
            column->property,
            _(column->title),
            column->align_right ? PANGO_ALIGN_RIGHT : PANGO_ALIGN_LEFT,
            PANGO_ELLIPSIZE_END,
            visible && fsearch_column_is_available(column, index_flags),
            column->property == DATABASE_INDEX_PROPERTY_NAME,
            restore ? fsearch_column_get_width(column, config) : column->default_width);
        fsearch_list_view_append_column(view, col);
        col->sort_descending_first = is_sorted_descending_first(col->type, config);

        if (column->property == DATABASE_INDEX_PROPERTY_FILETYPE) {
            fsearch_list_view_column_set_tooltip(
                col,
                _("Sorting by <b>Type</b> can take a few seconds with many results.\n\n"
                  "This sort order is not persistent, it will be reset when the search term "
                  "changes."));
            fsearch_list_view_column_set_emblem(col, "emblem-important-symbolic", TRUE);
        }
    }
}

void
fsearch_application_window_update_columns(FsearchApplicationWindow *win) {
    g_assert(FSEARCH_IS_APPLICATION_WINDOW(win));

    const FsearchConfig *config = fsearch_application_get_config(FSEARCH_APPLICATION_DEFAULT);
    const FsearchDatabaseIndexPropertyFlags index_flags = config_get_index_flags(config);
    FsearchListView *list_view = win->result_view->list_view;
    for (const GList *c = fsearch_list_view_get_columns(list_view); c != NULL; c = c->next) {
        FsearchListViewColumn *col = c->data;
        col->sort_descending_first = is_sorted_descending_first(col->type, config);
        const FsearchColumn *column = fsearch_column_get_for_property(col->type);
        fsearch_list_view_column_set_visible(list_view,
                                             col,
                                             fsearch_column_get_visible(column, config)
                                                 && fsearch_column_is_available(column, index_flags));
    }
}

void
fsearch_application_window_size_columns_to_fit(FsearchApplicationWindow *win) {
    g_assert(FSEARCH_IS_APPLICATION_WINDOW(win));

    FsearchListView *list_view = win->result_view->list_view;
    for (const GList *c = fsearch_list_view_get_columns(list_view); c != NULL; c = c->next) {
        fsearch_list_view_column_size_to_fit(list_view, c->data);
    }
}

void
fsearch_application_window_reset_columns(FsearchApplicationWindow *win) {
    g_assert(FSEARCH_IS_APPLICATION_WINDOW(win));

    FsearchConfig *config = fsearch_application_get_config(FSEARCH_APPLICATION_DEFAULT);
    FsearchListView *list_view = win->result_view->list_view;
    g_autoptr(GPtrArray) columns = fsearch_column_get_all(NULL);
    for (uint32_t i = 0; i < columns->len; ++i) {
        const FsearchColumn *column = g_ptr_array_index(columns, i);
        fsearch_column_set_visible(column, config, column->visible_by_default);

        FsearchListViewColumn *col = fsearch_list_view_get_first_column_for_type(list_view, column->property);
        // Moving them to the end one after the other results in the default order
        fsearch_list_view_move_column(list_view, col, columns->len);
        fsearch_list_view_column_set_width(list_view, col, column->default_width);
    }
    fsearch_application_window_update_columns(win);
}

static void
save_columns(FsearchListView *view, FsearchConfig *config) {
    g_autoptr(GString) order = g_string_new(NULL);
    for (const GList *c = fsearch_list_view_get_columns(view); c != NULL; c = c->next) {
        const FsearchListViewColumn *col = c->data;
        const FsearchColumn *column = fsearch_column_get_for_property(col->type);
        fsearch_column_set_width(column, config, col->width);
        g_string_append_printf(order, "%s%s", order->len > 0 ? "," : "", column->id);
    }
    g_free(config->column_order);
    config->column_order = g_strdup(order->str);
}

static guint
on_listview_row_num_selected(gpointer user_data) {
    FsearchApplicationWindow *win = FSEARCH_APPLICATION_WINDOW(user_data);
    return fsearch_application_window_get_num_selected(win);
}

static void
on_listview_row_unselect_all(gpointer user_data) {
    FsearchApplicationWindow *win = FSEARCH_APPLICATION_WINDOW(user_data);
    modify_selection(win, FSEARCH_SELECTION_TYPE_CLEAR, 0, 0);
}

static void
on_listview_row_toggle_range(int start_row, int end_row, gpointer user_data) {
    FsearchApplicationWindow *win = FSEARCH_APPLICATION_WINDOW(user_data);
    modify_selection(win, FSEARCH_SELECTION_TYPE_TOGGLE_RANGE, start_row, end_row);
}

static void
on_listview_row_select_range(int start_row, int end_row, gpointer user_data) {
    FsearchApplicationWindow *win = FSEARCH_APPLICATION_WINDOW(user_data);
    modify_selection(win, FSEARCH_SELECTION_TYPE_SELECT_RANGE, start_row, end_row);
}

static void
on_listview_row_select_toggle(int row, gpointer user_data) {
    FsearchApplicationWindow *win = FSEARCH_APPLICATION_WINDOW(user_data);
    modify_selection(win, FSEARCH_SELECTION_TYPE_TOGGLE, row, 0);
}

static void
on_listview_row_select(int row, gpointer user_data) {
    FsearchApplicationWindow *win = FSEARCH_APPLICATION_WINDOW(user_data);
    modify_selection(win, FSEARCH_SELECTION_TYPE_SELECT, row, 0);
}

static gboolean
on_listview_row_is_selected(int row, gpointer user_data) {
    FsearchApplicationWindow *win = FSEARCH_APPLICATION_WINDOW(user_data);

    g_autoptr(FsearchDatabaseEntryInfo) info = NULL;
    // TODO: handle async case where entry info isn't ready yet or maybe use blocking call?
    if (fsearch_database_try_get_item_info(win->result_view->db,
                                           win->result_view->view_id,
                                           row,
                                           FSEARCH_DATABASE_ENTRY_INFO_FLAG_SELECTED,
                                           &info)
        == FSEARCH_RESULT_SUCCESS) {
        return info ? fsearch_database_entry_info_get_selected(info) : FALSE;
    }
    return FALSE;
}

static void
fsearch_application_window_init_overlays(FsearchApplicationWindow *win) {
    g_assert(FSEARCH_IS_APPLICATION_WINDOW(win));

    g_autoptr(GtkBuilder) builder = gtk_builder_new_from_resource("/io/github/cboxdoerfer/fsearch/ui/"
                                                                  "fsearch_overlay.ui");

    win->main_database_overlay_stack = GTK_WIDGET(gtk_builder_get_object(builder, "main_database_overlay_stack"));
    win->main_search_overlay_stack = GTK_WIDGET(gtk_builder_get_object(builder, "main_search_overlay_stack"));

    // Overlay when no search results are found
    win->overlay_results_empty = GTK_WIDGET(gtk_builder_get_object(builder, "overlay_results_empty"));

    // Overlay when database is empty
    win->overlay_database_empty = GTK_WIDGET(gtk_builder_get_object(builder, "overlay_database_empty"));

    // Overlay when search query is empty
    win->overlay_query_empty = GTK_WIDGET(gtk_builder_get_object(builder, "overlay_query_empty"));

    // Overlay when database is updating
    win->overlay_database_updating = GTK_WIDGET(gtk_builder_get_object(builder, "overlay_database_updating"));

    // Overlay when database is loading
    win->overlay_database_loading = GTK_WIDGET(gtk_builder_get_object(builder, "overlay_database_loading"));

    // Overlay when results are being sorted
    win->overlay_results_sorting = GTK_WIDGET(gtk_builder_get_object(builder, "overlay_results_sorting"));

    gtk_stack_add_named(GTK_STACK(win->main_stack), win->overlay_results_sorting, "overlay_results_sorting");
    gtk_stack_add_named(GTK_STACK(win->main_stack), win->main_database_overlay_stack, "overlay_database_stack");

    gtk_overlay_add_overlay(GTK_OVERLAY(win->main_result_overlay), win->main_search_overlay_stack);
    gtk_stack_set_visible_child(GTK_STACK(win->main_stack), win->main_database_overlay_stack);

    gtk_widget_show(win->main_stack);
}

static void
fsearch_application_window_init_listview(FsearchApplicationWindow *win) {
    g_assert(FSEARCH_IS_APPLICATION_WINDOW(win));

    FsearchConfig *config = fsearch_application_get_config(FSEARCH_APPLICATION_DEFAULT);

    GtkAdjustment *hadj = gtk_scrolled_window_get_hadjustment(GTK_SCROLLED_WINDOW(win->listview_scrolled_window));
    GtkAdjustment *vadj = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(win->listview_scrolled_window));
    FsearchListView *list_view = fsearch_list_view_new(hadj, vadj);
    gtk_container_add(GTK_CONTAINER(win->listview_scrolled_window), GTK_WIDGET(list_view));

    gtk_widget_show(GTK_WIDGET(list_view));
    fsearch_list_view_set_query_tooltip_func(list_view, on_listview_query_tooltip, win);
    fsearch_list_view_set_draw_row_func(list_view, on_listview_draw_row, win);
    fsearch_list_view_set_column_width_func(list_view, on_listview_column_width, win);
    fsearch_list_view_set_sort_func(list_view, on_listview_sort, win);
    fsearch_list_view_set_selection_handlers(list_view,
                                             on_listview_row_is_selected,
                                             on_listview_row_select,
                                             on_listview_row_select_toggle,
                                             on_listview_row_select_range,
                                             on_listview_row_toggle_range,
                                             on_listview_row_unselect_all,
                                             on_listview_row_num_selected,
                                             win);
    fsearch_drag_setup(list_view, win);
    fsearch_list_view_set_single_click_activate(list_view, config->single_click_open);
    fsearch_list_view_set_image_size(list_view, config->thumbnail_size);
    gtk_widget_set_has_tooltip(GTK_WIDGET(list_view), config->enable_list_tooltips);

    add_columns(list_view, config);

    g_signal_connect_object(list_view, "row-popup", G_CALLBACK(on_fsearch_list_view_popup), win, G_CONNECT_AFTER);
    g_signal_connect_object(list_view, "row-activated", G_CALLBACK(on_fsearch_list_view_row_activated), win, G_CONNECT_AFTER);
    g_signal_connect(list_view, "key-press-event", G_CALLBACK(on_listview_key_press_event), win);
    g_signal_connect(list_view, "focus-out-event", G_CALLBACK(on_listview_focus_out_event), win);
    g_signal_connect(list_view, "scroll-event", G_CALLBACK(on_listview_scroll_event), win);

    win->result_view->list_view = list_view;
}

static void
on_database_changed(FsearchDatabase *db2, FsearchDatabaseInfo *info, gpointer user_data) {
    FsearchApplicationWindow *win = (FsearchApplicationWindow *)user_data;
    g_assert(FSEARCH_IS_APPLICATION_WINDOW(win));

    const uint32_t num_items = fsearch_database_info_get_num_entries(info);

    fsearch_window_set_overlay_for_database_state(win, num_items);
}

static void
on_database_update_finished(FsearchDatabase *db2, FsearchDatabaseInfo *info, gpointer user_data) {
    FsearchApplicationWindow *win = (FsearchApplicationWindow *)user_data;
    g_assert(FSEARCH_IS_APPLICATION_WINDOW(win));

    fsearch_window_listview_set_empty(win);
    fsearch_statusbar_set_num_search_results(FSEARCH_STATUSBAR(win->statusbar), 0);
    fsearch_statusbar_set_search_results_size(FSEARCH_STATUSBAR(win->statusbar), NULL);

    GtkWidget *update_database_button = gtk_stack_get_child_by_name(GTK_STACK(win->popover_update_button_stack),
                                                                    "update_database");
    if (update_database_button) {
        gtk_stack_set_visible_child(GTK_STACK(win->popover_update_button_stack), update_database_button);
    }

    const uint32_t num_items = fsearch_database_info_get_num_entries(info);

    fsearch_window_set_overlay_for_database_state(win, num_items);

    perform_search(win);
}

static void
on_database_load_started(FsearchDatabase *db2, gpointer user_data) {
    FsearchApplicationWindow *win = (FsearchApplicationWindow *)user_data;
    g_assert(FSEARCH_IS_APPLICATION_WINDOW(win));

    database_load_started(win);
}

static void
on_database_scan_started(FsearchDatabase *db2, gpointer user_data) {
    FsearchApplicationWindow *win = (FsearchApplicationWindow *)user_data;
    g_assert(FSEARCH_IS_APPLICATION_WINDOW(win));

    database_scan_started(win);
}

static void
on_search_entry_icon_changed(GtkEntry *entry, GParamSpec *pspec, gpointer user_data) {
    // The entry adds an icon to clear the text whenever there is some
    if (gtk_entry_get_icon_name(entry, GTK_ENTRY_ICON_SECONDARY)) {
        remove_search_entry_icons(user_data);
    }
}

static gboolean
on_window_key_press_event(GtkWidget *widget, GdkEventKey *event, gpointer user_data);

static gboolean
on_window_button_press_event(GtkWidget *widget, GdkEventButton *event, gpointer user_data);

static gboolean
on_search_entry_button_event(GtkWidget *widget, GdkEventButton *event, gpointer user_data);

static void
on_is_active_changed(FsearchApplicationWindow *win) {
    const FsearchConfig *config = fsearch_application_get_config(FSEARCH_APPLICATION_DEFAULT);
    if (gtk_window_is_active(GTK_WINDOW(win)) && config && config->focus_search_on_activate) {
        fsearch_application_window_focus_search_entry(win);
    }
}

static void
remember_window_size(FsearchApplicationWindow *win) {
    GdkWindow *window = gtk_widget_get_window(GTK_WIDGET(win));
    if (window
        && !(gdk_window_get_state(window)
             & (GDK_WINDOW_STATE_MAXIMIZED | GDK_WINDOW_STATE_FULLSCREEN | GDK_WINDOW_STATE_TILED))) {
        gtk_window_get_size(GTK_WINDOW(win), &win->normal_width, &win->normal_height);
    }
}

static gboolean
on_window_size_timeout(gpointer user_data) {
    FsearchApplicationWindow *win = user_data;
    win->window_size_timeout_id = 0;
    remember_window_size(win);
    return G_SOURCE_REMOVE;
}

static gboolean
on_window_configure_event(GtkWidget *widget, GdkEvent *event, gpointer user_data) {
    // The window can get its new size before it knows that it's maximized now
    FsearchApplicationWindow *win = FSEARCH_APPLICATION_WINDOW(widget);
    g_clear_handle_id(&win->window_size_timeout_id, g_source_remove);
    win->window_size_timeout_id = g_timeout_add(WINDOW_SIZE_DELAY_MS, on_window_size_timeout, win);
    return GDK_EVENT_PROPAGATE;
}

static void
fsearch_application_window_init(FsearchApplicationWindow *self) {
    g_assert(FSEARCH_IS_APPLICATION_WINDOW(self));

    self->navigation = fsearch_navigation_new();
    self->jump_text = g_string_new(NULL);
    gtk_widget_init_template(GTK_WIDGET(self));
    gtk_style_context_add_class(gtk_widget_get_style_context(GTK_WIDGET(self)), "fsearch-main-window");

    guint id = gtk_application_window_get_id(GTK_APPLICATION_WINDOW(self));
    self->result_view = fsearch_result_view_new(id);

    self->statusbar = GTK_WIDGET(fsearch_statusbar_new());
    gtk_box_pack_end(GTK_BOX(self->main_box), self->statusbar, FALSE, TRUE, 0);

    g_signal_connect(self->search_entry,
                     "notify::secondary-icon-name",
                     G_CALLBACK(on_search_entry_icon_changed),
                     self);

    g_signal_connect(self, "key-press-event", G_CALLBACK(on_window_key_press_event), NULL);
    g_signal_connect(self, "button-press-event", G_CALLBACK(on_window_button_press_event), NULL);
    g_signal_connect(self, "configure-event", G_CALLBACK(on_window_configure_event), NULL);
    g_signal_connect(self->search_entry, "button-press-event", G_CALLBACK(on_search_entry_button_event), self);
    g_signal_connect(self->search_entry, "button-release-event", G_CALLBACK(on_search_entry_button_event), self);

    fsearch_window_actions_init(self);
    fsearch_application_window_init_listview(self);
    fsearch_application_window_init_overlays(self);

    FsearchApplication *app = FSEARCH_APPLICATION_DEFAULT;
    self->db = fsearch_application_get_db(app);
    g_signal_connect_object(self->db, "search-started", G_CALLBACK(on_search_started), self, G_CONNECT_AFTER);
    g_signal_connect_object(self->db, "search-finished", G_CALLBACK(on_search_finished), self, G_CONNECT_AFTER);
    g_signal_connect_object(self->db, "search-progress", G_CALLBACK(on_search_progress), self, G_CONNECT_AFTER);
    g_signal_connect_object(self->db, "sort-started", G_CALLBACK(on_sort_started), self, G_CONNECT_AFTER);
    g_signal_connect_object(self->db, "sort-finished", G_CALLBACK(on_sort_finished), self, G_CONNECT_AFTER);
    g_signal_connect_object(self->db, "scan-started", G_CALLBACK(on_database_scan_started), self, G_CONNECT_AFTER);
    g_signal_connect_object(self->db, "scan-finished", G_CALLBACK(on_database_update_finished), self, G_CONNECT_AFTER);
    g_signal_connect_object(self->db, "database-changed", G_CALLBACK(on_database_changed), self, G_CONNECT_AFTER);
    g_signal_connect_object(self->db, "load-started", G_CALLBACK(on_database_load_started), self, G_CONNECT_AFTER);
    g_signal_connect_object(self->db, "load-finished", G_CALLBACK(on_database_update_finished), self, G_CONNECT_AFTER);
    g_signal_connect(self, "notify::is-active", G_CALLBACK(on_is_active_changed), NULL);
    g_signal_connect_object(self->db, "selection-changed", G_CALLBACK(on_selection_changed), self, G_CONNECT_AFTER);
    g_signal_connect_object(self->db, "total-size-ready", G_CALLBACK(on_total_size_ready), self, G_CONNECT_AFTER);
    g_signal_connect_object(self->db, "apply-started", G_CALLBACK(on_database_apply_started), self, G_CONNECT_AFTER);
    g_signal_connect_object(self->db, "apply-finished", G_CALLBACK(on_database_apply_finished), self, G_CONNECT_AFTER);
}

static void
on_filter_combobox_changed(GtkComboBox *widget, gpointer user_data) {
    FsearchApplicationWindow *win = user_data;
    g_assert(FSEARCH_IS_APPLICATION_WINDOW(win));

    int active = gtk_combo_box_get_active(GTK_COMBO_BOX(win->filter_combobox));
    char *active_filter_name = gtk_combo_box_text_get_active_text(GTK_COMBO_BOX_TEXT(win->filter_combobox));
    if (active_filter_name) {
        g_clear_pointer(&win->active_filter_name, free);
        win->active_filter_name = active_filter_name;
    }
    fsearch_statusbar_set_filter(FSEARCH_STATUSBAR(win->statusbar), active ? active_filter_name : NULL);

    perform_search(win);
}

static gboolean
on_search_entry_key_press_event(GtkWidget *widget, GdkEvent *event, gpointer user_data) {
    FsearchApplicationWindow *win = user_data;
    const guint keyval = event->key.keyval;
    const GdkModifierType modifiers = event->key.state & gtk_accelerator_get_default_mod_mask();
    const bool is_up_or_down = keyval == GDK_KEY_Up || keyval == GDK_KEY_Down || keyval == GDK_KEY_KP_Up
                            || keyval == GDK_KEY_KP_Down;
    if (is_up_or_down && modifiers == GDK_MOD1_MASK) {
        g_action_group_activate_action(G_ACTION_GROUP(win), "show_history", NULL);
        return GDK_EVENT_STOP;
    }
    if (is_up_or_down && modifiers == 0) {
        FsearchListView *list_view = win->result_view->list_view;
        gtk_widget_grab_focus(GTK_WIDGET(list_view));
        if (fsearch_application_window_get_num_selected(win) == 0) {
            fsearch_list_view_set_cursor(list_view, fsearch_list_view_get_cursor(list_view));
        }
        return GDK_EVENT_STOP;
    }
    if (keyval == GDK_KEY_space && modifiers == GDK_CONTROL_MASK) {
        g_autofree char *search = fsearch_history_ui_complete_search(get_query_text(win));
        if (search) {
            gtk_entry_set_text(GTK_ENTRY(widget), search);
            gtk_editable_set_position(GTK_EDITABLE(widget), -1);
        }
        return GDK_EVENT_STOP;
    }
    return GDK_EVENT_PROPAGATE;
}

static gboolean
on_search_entry_button_event(GtkWidget *widget, GdkEventButton *event, gpointer user_data) {
    FsearchApplicationWindow *win = user_data;
    const FsearchConfig *config = fsearch_application_get_config(FSEARCH_APPLICATION_DEFAULT);
    if (event->type == GDK_BUTTON_PRESS) {
        win->select_search_on_release = config->select_search_on_click && event->button == GDK_BUTTON_PRIMARY
                                     && !gtk_widget_has_focus(widget);
    }
    else if (event->type == GDK_BUTTON_RELEASE && win->select_search_on_release) {
        win->select_search_on_release = false;
        // Otherwise the mouse was used to select a part of it
        if (!gtk_editable_get_selection_bounds(GTK_EDITABLE(widget), NULL, NULL)) {
            gtk_editable_select_region(GTK_EDITABLE(widget), 0, -1);
        }
    }
    return GDK_EVENT_PROPAGATE;
}

static void
on_search_entry_activate(GtkButton *widget, gpointer user_data) {
    FsearchApplicationWindow *win = user_data;
    g_assert(FSEARCH_IS_APPLICATION_WINDOW(win));

    FsearchConfig *config = fsearch_application_get_config(FSEARCH_APPLICATION_DEFAULT);
    if (config->search_as_you_type) {
        gtk_widget_grab_focus(GTK_WIDGET(win->result_view->list_view));
        if (win->work_search) {
            win->select_result_after_search = true;
        }
        else {
            select_most_opened_result(win);
        }
    }
    else {
        perform_search(win);
        fsearch_history_ui_add_search(win);
    }
}

static void
present_next_window(FsearchApplicationWindow *win, bool backwards, guint32 time) {
    // The list begins with the window that had the focus last, but the order must not change here
    const guint id = gtk_application_window_get_id(GTK_APPLICATION_WINDOW(win));
    GtkWindow *next = NULL;
    guint next_distance = G_MAXUINT;
    for (GList *w = gtk_application_get_windows(GTK_APPLICATION(FSEARCH_APPLICATION_DEFAULT)); w; w = w->next) {
        if (!FSEARCH_IS_APPLICATION_WINDOW(w->data) || w->data == win) {
            continue;
        }
        const guint other_id = gtk_application_window_get_id(GTK_APPLICATION_WINDOW(w->data));
        // Overflows if it has to start again at the other end, which makes it larger than all others
        const guint distance = backwards ? id - other_id : other_id - id;
        if (distance < next_distance) {
            next_distance = distance;
            next = w->data;
        }
    }
    if (next) {
        gtk_window_present_with_time(next, time);
    }
}

static gboolean
on_window_key_press_event(GtkWidget *widget, GdkEventKey *event, gpointer user_data) {
    FsearchApplicationWindow *win = FSEARCH_APPLICATION_WINDOW(widget);
    if (event->keyval == GDK_KEY_Escape && win->jump_text->len > 0) {
        clear_jump_text(win);
        return GDK_EVENT_STOP;
    }
    const GdkModifierType modifiers = event->state & gtk_accelerator_get_default_mod_mask();
    if ((event->keyval == GDK_KEY_Tab || event->keyval == GDK_KEY_ISO_Left_Tab)
        && (modifiers & ~GDK_SHIFT_MASK) == GDK_CONTROL_MASK) {
        present_next_window(win, modifiers & GDK_SHIFT_MASK, event->time);
        return GDK_EVENT_STOP;
    }
    return fsearch_shortcuts_ui_handle_shift(win, event);
}

static gboolean
on_window_button_press_event(GtkWidget *widget, GdkEventButton *event, gpointer user_data) {
    // The back and forward buttons of the mouse
    if (event->type != GDK_BUTTON_PRESS || (event->button != 8 && event->button != 9)) {
        return GDK_EVENT_PROPAGATE;
    }
    g_action_group_activate_action(G_ACTION_GROUP(widget), event->button == 8 ? "go_back" : "go_forward", NULL);
    return GDK_EVENT_STOP;
}

static gboolean
on_fsearch_window_delete_event(GtkWidget *widget, GdkEvent *event, gpointer user_data) {
    FsearchApplicationWindow *win = FSEARCH_APPLICATION_WINDOW(widget);
    fsearch_application_window_prepare_shutdown(win);
    g_clear_pointer(&widget, gtk_widget_destroy);
    return TRUE;
}

static void
on_app_menu_show(GtkWidget *widget, gpointer user_data) {
    FsearchApplicationWindow *win = user_data;
    fsearch_bookmarks_ui_fill_popover_page(GTK_CONTAINER(win->bookmarks_page));
}

static void
fsearch_application_window_class_init(FsearchApplicationWindowClass *klass) {
    GObjectClass *object_class = G_OBJECT_CLASS(klass);
    GtkWidgetClass *widget_class = GTK_WIDGET_CLASS(klass);

    object_class->constructed = fsearch_application_window_constructed;
    object_class->finalize = fsearch_application_window_finalize;

    gtk_widget_class_set_template_from_resource(widget_class, "/io/github/cboxdoerfer/fsearch/ui/fsearch_window.ui");
    gtk_widget_class_bind_template_child(widget_class, FsearchApplicationWindow, app_menu);
    gtk_widget_class_bind_template_child(widget_class, FsearchApplicationWindow, bookmarks_page);
    gtk_widget_class_bind_template_callback(widget_class, on_app_menu_show);
    gtk_widget_class_bind_template_child(widget_class, FsearchApplicationWindow, filter_combobox);
    gtk_widget_class_bind_template_child(widget_class, FsearchApplicationWindow, filter_revealer);
    gtk_widget_class_bind_template_child(widget_class, FsearchApplicationWindow, headerbar_box);
    gtk_widget_class_bind_template_child(widget_class, FsearchApplicationWindow, listview_scrolled_window);
    gtk_widget_class_bind_template_child(widget_class, FsearchApplicationWindow, main_box);
    gtk_widget_class_bind_template_child(widget_class, FsearchApplicationWindow, main_stack);
    gtk_widget_class_bind_template_child(widget_class, FsearchApplicationWindow, main_result_overlay);
    gtk_widget_class_bind_template_child(widget_class, FsearchApplicationWindow, menu_box);
    gtk_widget_class_bind_template_child(widget_class, FsearchApplicationWindow, popover_update_button_stack);
    gtk_widget_class_bind_template_child(widget_class, FsearchApplicationWindow, search_box);
    gtk_widget_class_bind_template_child(widget_class, FsearchApplicationWindow, search_button_revealer);
    gtk_widget_class_bind_template_child(widget_class, FsearchApplicationWindow, search_entry);

    gtk_widget_class_bind_template_callback(widget_class, on_filter_combobox_changed);
    gtk_widget_class_bind_template_callback(widget_class, on_fsearch_window_delete_event);
    gtk_widget_class_bind_template_callback(widget_class, on_search_entry_activate);
    gtk_widget_class_bind_template_callback(widget_class, on_search_entry_changed);
    gtk_widget_class_bind_template_callback(widget_class, on_search_entry_key_press_event);
}

static void
create_preview_pane(FsearchApplicationWindow *win) {
    // The results take the left side of the new container
    win->preview_paned = gtk_paned_new(GTK_ORIENTATION_HORIZONTAL);
    win->preview_pane = fsearch_preview_pane_new();
    g_object_ref(win->main_stack);
    gtk_container_remove(GTK_CONTAINER(win->main_box), win->main_stack);
    gtk_paned_pack1(GTK_PANED(win->preview_paned), win->main_stack, TRUE, FALSE);
    g_object_unref(win->main_stack);
    gtk_paned_pack2(GTK_PANED(win->preview_paned), win->preview_pane, FALSE, FALSE);
    gtk_box_pack_start(GTK_BOX(win->main_box), win->preview_paned, TRUE, TRUE, 0);
    gtk_widget_show(win->preview_paned);

    const FsearchConfig *config = fsearch_application_get_config(FSEARCH_APPLICATION_DEFAULT);
    gtk_widget_set_size_request(win->preview_pane, 150, -1);
    int width = gtk_widget_get_allocated_width(win->main_box);
    if (width <= 1) {
        // The window isn't visible yet
        gtk_window_get_default_size(GTK_WINDOW(win), &width, NULL);
    }
    gtk_paned_set_position(GTK_PANED(win->preview_paned), MAX(width - config->preview_pane_width, 150));
}

void
fsearch_application_window_apply_preview_pane_config(FsearchApplicationWindow *win) {
    g_assert(FSEARCH_IS_APPLICATION_WINDOW(win));
    const FsearchConfig *config = fsearch_application_get_config(FSEARCH_APPLICATION_DEFAULT);
    if (config->show_preview_pane && !win->preview_pane) {
        create_preview_pane(win);
    }
    if (win->preview_pane) {
        gtk_widget_set_visible(win->preview_pane, config->show_preview_pane);
        update_preview_pane(win);
    }
}

void
fsearch_application_window_apply_statusbar_revealer_config(FsearchApplicationWindow *win) {
    FsearchApplication *app = FSEARCH_APPLICATION_DEFAULT;
    FsearchConfig *config = fsearch_application_get_config(app);
    GtkStyleContext *filter_style = gtk_widget_get_style_context(win->listview_scrolled_window);
    if (!config->show_statusbar) {
        gtk_style_context_add_class(filter_style, "results_frame_last");
    }
    else {
        gtk_style_context_remove_class(filter_style, "results_frame_last");
    }
    gtk_revealer_set_reveal_child(GTK_REVEALER(win->statusbar), config->show_statusbar);

    fsearch_statusbar_set_revealer_visibility(FSEARCH_STATUSBAR(win->statusbar),
                                              FSEARCH_STATUSBAR_REVEALER_MATCH_CASE,
                                              config->match_case);
    fsearch_statusbar_set_revealer_visibility(FSEARCH_STATUSBAR(win->statusbar),
                                              FSEARCH_STATUSBAR_REVEALER_WHOLE_WORD,
                                              config->match_whole_word);
    fsearch_statusbar_set_revealer_visibility(FSEARCH_STATUSBAR(win->statusbar),
                                              FSEARCH_STATUSBAR_REVEALER_MATCH_DIACRITICS,
                                              !config->ignore_accents);
    fsearch_statusbar_set_revealer_visibility(FSEARCH_STATUSBAR(win->statusbar),
                                              FSEARCH_STATUSBAR_REVEALER_REGEX,
                                              config->enable_regex);
    fsearch_statusbar_set_revealer_visibility(FSEARCH_STATUSBAR(win->statusbar),
                                              FSEARCH_STATUSBAR_REVEALER_SEARCH_IN_PATH,
                                              config->search_in_path);
}

void
fsearch_application_window_apply_search_revealer_config(FsearchApplicationWindow *win) {
    FsearchApplication *app = FSEARCH_APPLICATION_DEFAULT;
    FsearchConfig *config = fsearch_application_get_config(app);
    GtkStyleContext *filter_style = gtk_widget_get_style_context(win->filter_combobox);
    if (config->show_search_button && config->show_filter) {
        gtk_style_context_add_class(filter_style, "filter_centered");
    }
    else {
        gtk_style_context_remove_class(filter_style, "filter_centered");
    }
    GtkStyleContext *entry_style = gtk_widget_get_style_context(win->search_entry);
    if (config->show_search_button || config->show_filter) {
        gtk_style_context_add_class(entry_style, "search_entry_has_neighbours");
    }
    else {
        gtk_style_context_remove_class(entry_style, "search_entry_has_neighbours");
    }

    gtk_revealer_set_reveal_child(GTK_REVEALER(win->filter_revealer), config->show_filter);
    gtk_revealer_set_reveal_child(GTK_REVEALER(win->search_button_revealer), config->show_search_button);
}

void
fsearch_application_window_update_query_flags(FsearchApplicationWindow *win) {
    apply_filter_config(win);
}

void
fsearch_application_window_prepare_shutdown(gpointer self) {
    g_assert(FSEARCH_IS_APPLICATION_WINDOW(self));
    FsearchApplicationWindow *win = self;
    FsearchApplication *app = FSEARCH_APPLICATION_DEFAULT;
    FsearchConfig *config = fsearch_application_get_config(app);

    remember_window_size(win);
    if (win->normal_width > 0) {
        config->window_width = win->normal_width;
        config->window_height = win->normal_height;
    }
    if (win->preview_pane && gtk_widget_get_visible(win->preview_pane)) {
        config->preview_pane_width = gtk_widget_get_allocated_width(win->main_box)
                                   - gtk_paned_get_position(GTK_PANED(win->preview_paned));
    }

    if (win->result_view && win->result_view->list_view) {
        FsearchListView *list_view = win->result_view->list_view;
        config->sort_ascending = fsearch_list_view_get_sort_direction(list_view) == FSEARCH_SORT_DIRECTION_ASCENDING ? true : false;

        if (config->sort_by) {
            g_clear_pointer(&config->sort_by, g_free);
        }
        const FsearchColumn *sort_column = fsearch_column_get_for_property(fsearch_list_view_get_sort_order(list_view));
        config->sort_by = g_strdup(sort_column ? sort_column->sort_name : DATABASE_INDEX_PROPERTY_NAME_STRING);

        save_columns(list_view, config);
        fsearch_bookmarks_ui_window_closed(win);
    }
}

void
fsearch_application_window_added(FsearchApplicationWindow *win, FsearchApplication *app) {
    g_assert(FSEARCH_IS_APPLICATION_WINDOW(win));
    guint win_id = gtk_application_window_get_id(GTK_APPLICATION_WINDOW(win));

    if (win_id <= 0) {
        g_warning("[window_added] window isn't part of FsearchApplication");
        return;
    }

    win->result_view->view_id = win_id;

    FsearchConfig *config = fsearch_application_get_config(app);

    FsearchDatabaseIndexProperty sort_order = DATABASE_INDEX_PROPERTY_NAME;
    const FsearchColumn *sort_column = config->restore_sort_order ? fsearch_column_get_for_sort_name(config->sort_by) : NULL;
    // file type order is not indexed, so it would make startup really slow
    // -> fall back to sort by name instead
    if (sort_column && sort_column->property != DATABASE_INDEX_PROPERTY_FILETYPE
        && fsearch_column_is_available(sort_column, config_get_index_flags(config))) {
        sort_order = sort_column->property;
    }
    const FsearchSortDirection sort_direction = config->restore_sort_order
                                    ? (config->sort_ascending ? FSEARCH_SORT_DIRECTION_ASCENDING : FSEARCH_SORT_DIRECTION_DESCENDING)
                                    : FSEARCH_SORT_DIRECTION_ASCENDING;

    fsearch_window_apply_config(win);
    fsearch_list_view_set_config(win->result_view->list_view, 0, sort_order, sort_direction);
    perform_search(win);
    visit_search(win);
}

void
fsearch_application_window_cancel_current_task(FsearchApplicationWindow *win) {
    g_assert(FSEARCH_IS_APPLICATION_WINDOW(win));
    if (win->work_search) {
        fsearch_database_work_cancel(win->work_search);
    }
    if (win->work_read_files) {
        fsearch_database_work_cancel(win->work_read_files);
    }
    if (win->work_sort) {
        fsearch_database_work_cancel(win->work_sort);
    }
}

void
fsearch_application_window_invert_selection(FsearchApplicationWindow *self) {
    g_assert(FSEARCH_IS_APPLICATION_WINDOW(self));
    modify_selection(self, FSEARCH_SELECTION_TYPE_INVERT, 0, 0);
}

void
fsearch_application_window_unselect_all(FsearchApplicationWindow *self) {
    g_assert(FSEARCH_IS_APPLICATION_WINDOW(self));
    modify_selection(self, FSEARCH_SELECTION_TYPE_CLEAR, 0, 0);
}

void
fsearch_application_window_select_all(FsearchApplicationWindow *self) {
    g_assert(FSEARCH_IS_APPLICATION_WINDOW(self));
    modify_selection(self, FSEARCH_SELECTION_TYPE_ALL, 0, 0);
}

uint32_t
fsearch_application_window_get_num_selected(FsearchApplicationWindow *self) {
    g_assert(FSEARCH_IS_APPLICATION_WINDOW(self));

    return self->num_folders_selected + self->num_files_selected;
}

void
fsearch_application_window_selection_for_each(FsearchApplicationWindow *self,
                                              FsearchDatabaseForeachFunc func,
                                              gpointer user_data) {
    g_assert(FSEARCH_IS_APPLICATION_WINDOW(self));

    const guint win_id = gtk_application_window_get_id(GTK_APPLICATION_WINDOW(self));
    fsearch_database_selection_foreach(self->db, win_id, func, user_data);
}

FsearchDatabaseEntryInfo *
fsearch_application_window_get_entry_info_for_row(FsearchApplicationWindow *self, uint32_t row_idx) {
    g_assert(FSEARCH_IS_APPLICATION_WINDOW(self));

    return fsearch_result_view_get_entry_info(self->result_view, row_idx);
}

void
fsearch_application_window_focus_search_entry(FsearchApplicationWindow *win) {
    g_assert(FSEARCH_IS_APPLICATION_WINDOW(win));
    // Make sure the entry also has focus and the text is selected
    gtk_widget_grab_focus(win->search_entry);
}

GtkEntry *
fsearch_application_window_get_search_entry(FsearchApplicationWindow *self) {
    g_assert(FSEARCH_IS_APPLICATION_WINDOW(self));
    return GTK_ENTRY(self->search_entry);
}

FsearchStatusbar *
fsearch_application_window_get_statusbar(FsearchApplicationWindow *self) {
    g_assert(FSEARCH_IS_APPLICATION_WINDOW(self));
    return FSEARCH_STATUSBAR(self->statusbar);
}

void
fsearch_application_window_set_database_index_progress(FsearchApplicationWindow *self, const char *text) {
    g_assert(FSEARCH_IS_APPLICATION_WINDOW(self));
    fsearch_statusbar_set_database_index_text(FSEARCH_STATUSBAR(self->statusbar), text);
}

uint32_t
fsearch_application_window_get_num_rows(FsearchApplicationWindow *self) {
    if (self->result_view->list_view) {
        return fsearch_list_view_get_num_rows(self->result_view->list_view);
    }
    return 0;
}

gint
fsearch_application_window_get_active_filter(FsearchApplicationWindow *self) {
    return gtk_combo_box_get_active(GTK_COMBO_BOX(self->filter_combobox));
}

void
fsearch_application_window_set_active_filter(FsearchApplicationWindow *self, guint active_filter) {
    gtk_combo_box_set_active(GTK_COMBO_BOX(self->filter_combobox), (gint)active_filter);
}

void
fsearch_application_window_update_listview_config(FsearchApplicationWindow *win) {
    g_assert(FSEARCH_IS_APPLICATION_WINDOW(win));

    FsearchConfig *config = fsearch_application_get_config(FSEARCH_APPLICATION_DEFAULT);
    fsearch_list_view_set_single_click_activate(win->result_view->list_view, config->single_click_open);
    gtk_widget_set_has_tooltip(GTK_WIDGET(win->result_view->list_view), config->enable_list_tooltips);

    fsearch_application_window_update_columns(win);
    apply_style(win);
    // The sizes in the status bar could have another format now
    queue_total_size(win);
    update_selected_item_text(win);
    redraw_listview(win);
}

void
fsearch_application_window_toggle_app_menu(FsearchApplicationWindow *self) {
    g_assert(FSEARCH_IS_APPLICATION_WINDOW(self));
    GtkToggleButton *app_menu = GTK_TOGGLE_BUTTON(self->app_menu);
    gtk_toggle_button_set_active(app_menu, !gtk_toggle_button_get_active(app_menu));
}

FsearchBookmark *
fsearch_application_window_get_search(FsearchApplicationWindow *self) {
    g_assert(FSEARCH_IS_APPLICATION_WINDOW(self));

    FsearchBookmark *search = fsearch_bookmark_new(NULL, get_query_text(self));
    search->filter = g_strdup(self->active_filter_name);
    search->has_flags = true;
    search->flags = get_query_flags() & FSEARCH_BOOKMARK_QUERY_FLAGS;
    FsearchListView *list_view = self->result_view->list_view;
    const FsearchColumn *column = fsearch_column_get_for_property(fsearch_list_view_get_sort_order(list_view));
    if (column) {
        search->sort_by = g_strdup(column->id);
        search->sort_descending = fsearch_list_view_get_sort_direction(list_view) == FSEARCH_SORT_DIRECTION_DESCENDING;
    }
    return search;
}

void
fsearch_application_window_go_home(FsearchApplicationWindow *self) {
    g_assert(FSEARCH_IS_APPLICATION_WINDOW(self));

    const FsearchConfig *config = fsearch_application_get_config(FSEARCH_APPLICATION_DEFAULT);
    if (config->home_view >= 0) {
        g_action_group_change_action_state(G_ACTION_GROUP(self), "thumbnail_size", g_variant_new_int32(config->home_view));
    }

    g_autoptr(FsearchBookmark) search = fsearch_bookmark_new(NULL, config->home_search ? config->home_search : "");

    const struct {
        FsearchConfigHome value;
        FsearchQueryFlags flag;
        bool is_inverted;
    } options[] = {
        {config->home_match_case, QUERY_FLAG_MATCH_CASE, false},
        {config->home_match_whole_word, QUERY_FLAG_WHOLE_WORD, false},
        {config->home_match_path, QUERY_FLAG_SEARCH_IN_PATH, false},
        {config->home_match_diacritics, QUERY_FLAG_IGNORE_ACCENTS, true},
        {config->home_regex, QUERY_FLAG_REGEX, false},
    };
    search->flags = get_query_flags() & FSEARCH_BOOKMARK_QUERY_FLAGS;
    for (uint32_t i = 0; i < G_N_ELEMENTS(options); ++i) {
        if (options[i].value == CONFIG_HOME_LAST_VALUE) {
            continue;
        }
        search->has_flags = true;
        if ((options[i].value == CONFIG_HOME_ENABLED) != options[i].is_inverted) {
            search->flags |= options[i].flag;
        }
        else {
            search->flags &= ~options[i].flag;
        }
    }
    search->filter = g_strdup(config->home_filter);
    const FsearchColumn *column = config->home_sort ? fsearch_column_get_for_id(config->home_sort) : NULL;
    if (column) {
        search->sort_by = g_strdup(column->id);
        search->sort_descending = is_sorted_descending_first(column->property, config);
    }

    if (*search->query || search->has_flags || search->filter || search->sort_by) {
        fsearch_application_window_set_search(self, search);
    }
}

void
fsearch_application_window_set_search(FsearchApplicationWindow *self, const FsearchBookmark *search) {
    g_assert(FSEARCH_IS_APPLICATION_WINDOW(self));
    g_return_if_fail(search);

    FsearchConfig *config = fsearch_application_get_config(FSEARCH_APPLICATION_DEFAULT);

    const FsearchColumn *column = search->sort_by ? fsearch_column_get_for_id(search->sort_by) : NULL;
    if (column && fsearch_column_is_available(column, config_get_index_flags(config))) {
        FsearchListView *list_view = self->result_view->list_view;
        fsearch_list_view_set_config(list_view,
                                     fsearch_list_view_get_num_rows(list_view),
                                     column->property,
                                     search->sort_descending ? FSEARCH_SORT_DIRECTION_DESCENDING
                                                             : FSEARCH_SORT_DIRECTION_ASCENDING);
    }

    if (search->has_flags) {
        const struct {
            const char *action;
            FsearchQueryFlags flag;
            bool is_inverted;
        } options[] = {
            {"match_case", QUERY_FLAG_MATCH_CASE, false},
            {"search_mode", QUERY_FLAG_REGEX, false},
            {"search_in_path", QUERY_FLAG_SEARCH_IN_PATH, false},
            {"match_whole_word", QUERY_FLAG_WHOLE_WORD, false},
            {"match_diacritics", QUERY_FLAG_IGNORE_ACCENTS, true},
        };
        for (uint32_t i = 0; i < G_N_ELEMENTS(options); ++i) {
            g_action_group_change_action_state(G_ACTION_GROUP(self),
                                               options[i].action,
                                               g_variant_new_boolean(((search->flags & options[i].flag) != 0)
                                                                     != options[i].is_inverted));
        }
    }

    if (search->filter) {
        // If the filter is gone, then show everything instead of what the current one happens to let through
        guint active_filter = 0;
        for (uint32_t i = 0; i < fsearch_filter_manager_get_num_filters(config->filters); ++i) {
            g_autoptr(FsearchFilter) filter = fsearch_filter_manager_get_filter(config->filters, i);
            if (filter && g_strcmp0(filter->name, search->filter) == 0) {
                active_filter = i;
                break;
            }
        }
        fsearch_application_window_set_active_filter(self, active_filter);
    }

    gtk_entry_set_text(GTK_ENTRY(self->search_entry), search->query);
    gtk_editable_set_position(GTK_EDITABLE(self->search_entry), -1);

    // The changes above don't always start a search. If they did, then this one takes its place.
    perform_search(self);
}

void
fsearch_application_window_navigate(FsearchApplicationWindow *self, int offset) {
    g_assert(FSEARCH_IS_APPLICATION_WINDOW(self));
    visit_search(self);
    if (offset == 0) {
        g_autoptr(FsearchBookmark) empty = fsearch_bookmark_new(NULL, "");
        fsearch_application_window_set_search(self, empty);
        fsearch_application_window_set_active_filter(self, 0);
        fsearch_bookmarks_ui_start_window(self);
        visit_search(self);
    }
    else {
        const FsearchBookmark *search = fsearch_navigation_go(self->navigation, offset);
        if (!search) {
            return;
        }
        fsearch_application_window_set_search(self, search);
    }
    fsearch_application_window_focus_search_entry(self);
}

void
fsearch_application_window_refresh(FsearchApplicationWindow *self) {
    g_assert(FSEARCH_IS_APPLICATION_WINDOW(self));
    fsearch_result_view_refresh(self->result_view);
}

void
fsearch_application_window_auto_fit(FsearchApplicationWindow *self) {
    g_assert(FSEARCH_IS_APPLICATION_WINDOW(self));
    GtkWidget *list_view = GTK_WIDGET(self->result_view->list_view);
    fsearch_application_window_size_columns_to_fit(self);

    int list_width = 0;
    int list_height = 0;
    fsearch_list_view_get_full_size(self->result_view->list_view, &list_width, &list_height);
    int width = 0;
    int height = 0;
    gtk_window_get_size(GTK_WINDOW(self), &width, &height);
    width += list_width - gtk_widget_get_allocated_width(list_view);

    GdkDisplay *display = gtk_widget_get_display(GTK_WIDGET(self));
    GdkMonitor *monitor = gdk_display_get_monitor_at_window(display, gtk_widget_get_window(GTK_WIDGET(self)));
    GdkRectangle area = {};
    gdk_monitor_get_workarea(monitor, &area);
    // With thousands of results this is as high as the screen
    height = (int)MIN((gint64)height + list_height - gtk_widget_get_allocated_height(list_view), area.height);
    gtk_window_unmaximize(GTK_WINDOW(self));
    gtk_window_resize(GTK_WINDOW(self), CLAMP(width, 300, MAX(area.width, 300)), CLAMP(height, 200, MAX(area.height, 200)));
}

FsearchListView *
fsearch_application_window_get_listview(FsearchApplicationWindow *self) {
    g_assert(FSEARCH_IS_APPLICATION_WINDOW(self));
    return self->result_view->list_view;
}

FsearchApplicationWindow *
fsearch_application_window_new(FsearchApplication *app) {
    g_assert(FSEARCH_IS_APPLICATION(app));
    return g_object_new(FSEARCH_APPLICATION_WINDOW_TYPE, "application", app, NULL);
}
