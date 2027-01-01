/*
   LSearch - A fast file search utility
   Copyright © 2026 LSearch contributors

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

#include "fsearch_history_ui.h"

#include "fsearch.h"
#include "fsearch_bookmarks.h"
#include "fsearch_column.h"
#include "fsearch_database.h"
#include "fsearch_database_work.h"
#include "fsearch_file_utils.h"
#include "fsearch_history.h"
#include "fsearch_run_history.h"

#include <glib/gi18n.h>
#include <string.h>

#define MAX_SEARCHES 1000

static FsearchHistory *search_history = NULL;

void
fsearch_history_ui_init(void) {
    g_return_if_fail(!search_history);

    g_autofree char *state_dir = fsearch_file_utils_get_app_user_state_dir();
    g_autofree char *search_history_path = g_build_filename(state_dir, "search_history", NULL);
    g_autofree char *run_history_path = g_build_filename(state_dir, "run_history", NULL);
    search_history = fsearch_history_new(search_history_path, MAX_SEARCHES);
    fsearch_run_history_init(run_history_path);
}

void
fsearch_history_ui_free(void) {
    g_clear_pointer(&search_history, fsearch_history_free);
    fsearch_run_history_free();
}

static int64_t
get_now(void) {
    return g_get_real_time() / G_USEC_PER_SEC;
}

void
fsearch_history_ui_add_search(FsearchApplicationWindow *win) {
    const FsearchConfig *config = fsearch_application_get_config(FSEARCH_APPLICATION_DEFAULT);
    if (!config->enable_search_history) {
        return;
    }
    g_autoptr(FsearchBookmark) search = fsearch_application_window_get_search(win);
    g_autoptr(GPtrArray) texts = g_ptr_array_new();
    g_strstrip(search->query);
    g_ptr_array_add(texts, search->query);
    fsearch_history_add(search_history, texts, get_now());
}

char *
fsearch_history_ui_complete_search(const char *text) {
    g_return_val_if_fail(text, NULL);
    const FsearchConfig *config = fsearch_application_get_config(FSEARCH_APPLICATION_DEFAULT);
    if (!config->enable_search_history || !*text) {
        return NULL;
    }
    g_autofree char *folded_text = g_utf8_casefold(text, -1);
    const FsearchHistoryItem *best = NULL;
    g_autoptr(GPtrArray) items = fsearch_history_get_items(search_history);
    for (uint32_t i = 0; i < items->len; ++i) {
        const FsearchHistoryItem *item = g_ptr_array_index(items, i);
        g_autofree char *folded_item = g_utf8_casefold(item->text, -1);
        if (g_str_has_prefix(folded_item, folded_text) && strlen(folded_item) > strlen(folded_text)
            && (!best || item->count > best->count)) {
            best = item;
        }
    }
    return best ? g_strdup(best->text) : NULL;
}

static void
notify_database(void) {
    g_autoptr(FsearchDatabase) db = fsearch_application_get_db(FSEARCH_APPLICATION_DEFAULT);
    g_autoptr(FsearchDatabaseWork) work = fsearch_database_work_new_notify_run_history_changed();
    fsearch_database_queue_work(db, work);
}

void
fsearch_history_ui_add_runs(GPtrArray *paths) {
    const FsearchConfig *config = fsearch_application_get_config(FSEARCH_APPLICATION_DEFAULT);
    if (!config->enable_run_history || paths->len == 0) {
        return;
    }
    fsearch_run_history_add(paths, get_now());
    notify_database();
}

void
fsearch_history_ui_clear_searches(void) {
    fsearch_history_clear(search_history);
}

void
fsearch_history_ui_clear_runs(void) {
    fsearch_run_history_clear();
    notify_database();
}

// region dialog

enum {
    COLUMN_SEARCH,
    COLUMN_COUNT,
    COLUMN_LAST_TIME,
    NUM_COLUMNS,
};

typedef struct {
    FsearchApplicationWindow *win;
    GtkWidget *dialog;
    GtkWidget *tree_view;
    GtkWidget *open_button;
    GtkWidget *remove_button;
    GtkWidget *remove_all_button;
} HistoryDialog;

static char *
get_selected_search(HistoryDialog *self) {
    GtkTreeModel *model = NULL;
    GtkTreeIter iter;
    if (!gtk_tree_selection_get_selected(gtk_tree_view_get_selection(GTK_TREE_VIEW(self->tree_view)), &model, &iter)) {
        return NULL;
    }
    char *search = NULL;
    gtk_tree_model_get(model, &iter, COLUMN_SEARCH, &search, -1);
    return search;
}

static void
update_buttons(HistoryDialog *self) {
    GtkTreeModel *model = gtk_tree_view_get_model(GTK_TREE_VIEW(self->tree_view));
    g_autofree char *search = get_selected_search(self);
    gtk_widget_set_sensitive(self->open_button, search != NULL);
    gtk_widget_set_sensitive(self->remove_button, search != NULL);
    gtk_widget_set_sensitive(self->remove_all_button, model && gtk_tree_model_iter_n_children(model, NULL) > 0);
}

static void
update_list(HistoryDialog *self, int selected) {
    g_autoptr(GtkListStore) store = gtk_list_store_new(NUM_COLUMNS, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING);
    g_autoptr(GPtrArray) items = fsearch_history_get_items(search_history);
    const char *date_format = fsearch_application_get_config(FSEARCH_APPLICATION_DEFAULT)->date_format;
    for (uint32_t i = 0; i < items->len; ++i) {
        const FsearchHistoryItem *item = g_ptr_array_index(items, i);
        g_autofree char *count = g_strdup_printf("%u", item->count);
        g_autofree char *last_time = fsearch_column_format_time(item->last_time, date_format);
        gtk_list_store_insert_with_values(store,
                                          NULL,
                                          -1,
                                          COLUMN_SEARCH,
                                          item->text,
                                          COLUMN_COUNT,
                                          count,
                                          COLUMN_LAST_TIME,
                                          last_time,
                                          -1);
    }
    gtk_tree_view_set_model(GTK_TREE_VIEW(self->tree_view), GTK_TREE_MODEL(store));
    selected = MIN(selected, (int)items->len - 1);
    if (selected >= 0) {
        g_autoptr(GtkTreePath) path = gtk_tree_path_new_from_indices(selected, -1);
        gtk_tree_view_set_cursor(GTK_TREE_VIEW(self->tree_view), path, NULL, FALSE);
    }
    update_buttons(self);
}

static void
on_open_clicked(HistoryDialog *self) {
    g_autofree char *text = get_selected_search(self);
    if (text) {
        // Only the text, everything else stays as it is in the window
        g_autoptr(FsearchBookmark) search = fsearch_bookmark_new(NULL, text);
        fsearch_application_window_set_search(self->win, search);
        gtk_widget_destroy(self->dialog);
    }
}

static void
on_remove_clicked(HistoryDialog *self) {
    g_autofree char *text = get_selected_search(self);
    if (!text) {
        return;
    }
    g_autoptr(GtkTreePath) path = NULL;
    gtk_tree_view_get_cursor(GTK_TREE_VIEW(self->tree_view), &path, NULL);
    const int selected = path ? gtk_tree_path_get_indices(path)[0] : 0;
    fsearch_history_remove(search_history, text);
    update_list(self, selected);
}

static void
on_remove_all_clicked(HistoryDialog *self) {
    fsearch_history_clear(search_history);
    update_list(self, 0);
}

static void
on_show_runs_clicked(HistoryDialog *self) {
    g_autoptr(FsearchBookmark) search = fsearch_bookmark_new(NULL, "runcount:>0");
    search->sort_by = g_strdup(fsearch_column_get_for_property(DATABASE_INDEX_PROPERTY_LAST_RUN_TIME)->id);
    search->sort_descending = true;
    fsearch_application_window_set_search(self->win, search);
    gtk_widget_destroy(self->dialog);
}

static void
on_forget_runs_clicked(HistoryDialog *self) {
    fsearch_run_history_clear();
    notify_database();
}

static void
on_toggled(GtkToggleButton *button, gpointer user_data) {
    bool *option = user_data;
    *option = gtk_toggle_button_get_active(button);
    config_save(fsearch_application_get_config(FSEARCH_APPLICATION_DEFAULT));
}

static GtkWidget *
add_button(HistoryDialog *self, GtkWidget *box, const char *label, GCallback callback) {
    GtkWidget *button = gtk_button_new_with_mnemonic(label);
    gtk_container_add(GTK_CONTAINER(box), button);
    g_signal_connect_swapped(button, "clicked", callback, self);
    return button;
}

static GtkWidget *
new_option_button(const char *label, bool *option) {
    GtkWidget *button = gtk_check_button_new_with_mnemonic(label);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(button), *option);
    g_signal_connect(button, "toggled", G_CALLBACK(on_toggled), option);
    return button;
}

static void
add_column(GtkWidget *tree_view, const char *title, int column_id, int width, bool expand) {
    GtkCellRenderer *renderer = gtk_cell_renderer_text_new();
    g_object_set(renderer, "ellipsize", PANGO_ELLIPSIZE_END, NULL);
    GtkTreeViewColumn *column = gtk_tree_view_column_new_with_attributes(title, renderer, "text", column_id, NULL);
    gtk_tree_view_column_set_resizable(column, TRUE);
    gtk_tree_view_column_set_expand(column, expand);
    gtk_tree_view_column_set_sizing(column, GTK_TREE_VIEW_COLUMN_FIXED);
    gtk_tree_view_column_set_fixed_width(column, width);
    gtk_tree_view_append_column(GTK_TREE_VIEW(tree_view), column);
}

void
fsearch_history_ui_show_dialog(FsearchApplicationWindow *win) {
    g_return_if_fail(search_history);
    FsearchConfig *config = fsearch_application_get_config(FSEARCH_APPLICATION_DEFAULT);

    HistoryDialog *self = g_new0(HistoryDialog, 1);
    self->win = win;
    self->dialog = gtk_dialog_new_with_buttons(_("History"),
                                               GTK_WINDOW(win),
                                               GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT
                                                   | GTK_DIALOG_USE_HEADER_BAR,
                                               NULL,
                                               NULL);
    gtk_window_set_default_size(GTK_WINDOW(self->dialog), 600, 450);

    self->tree_view = gtk_tree_view_new();
    add_column(self->tree_view, _("Search"), COLUMN_SEARCH, 200, true);
    add_column(self->tree_view, _("Used"), COLUMN_COUNT, 60, false);
    add_column(self->tree_view, _("Last Used"), COLUMN_LAST_TIME, 130, false);
    GtkWidget *scrolled = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(scrolled), GTK_SHADOW_IN);
    gtk_container_add(GTK_CONTAINER(scrolled), self->tree_view);

    GtkWidget *buttons = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    self->open_button = add_button(self, buttons, _("_Open"), G_CALLBACK(on_open_clicked));
    gtk_widget_set_can_default(self->open_button, TRUE);
    self->remove_button = add_button(self, buttons, _("_Remove"), G_CALLBACK(on_remove_clicked));
    self->remove_all_button = add_button(self, buttons, _("Remove _All"), G_CALLBACK(on_remove_all_clicked));

    GtkWidget *list_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    gtk_box_pack_start(GTK_BOX(list_box), scrolled, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(list_box), buttons, FALSE, FALSE, 0);

    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_container_set_border_width(GTK_CONTAINER(box), 12);
    gtk_box_pack_start(GTK_BOX(box), list_box, TRUE, TRUE, 0);

    GtkWidget *search_button = new_option_button(_("Remember _searches when a result is opened"),
                                                 &config->enable_search_history);
    gtk_box_pack_start(GTK_BOX(box), search_button, FALSE, FALSE, 0);

    GtkWidget *run_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    GtkWidget *run_button = new_option_button(_("Remember opened _files"), &config->enable_run_history);
    gtk_box_pack_start(GTK_BOX(run_box), run_button, TRUE, TRUE, 0);
    add_button(self, run_box, _("Sho_w Them"), G_CALLBACK(on_show_runs_clicked));
    add_button(self, run_box, _("For_get Them"), G_CALLBACK(on_forget_runs_clicked));
    gtk_box_pack_start(GTK_BOX(box), run_box, FALSE, FALSE, 0);

    gtk_box_pack_start(GTK_BOX(gtk_dialog_get_content_area(GTK_DIALOG(self->dialog))), box, TRUE, TRUE, 0);

    g_signal_connect_swapped(self->tree_view, "row-activated", G_CALLBACK(on_open_clicked), self);
    g_signal_connect_swapped(gtk_tree_view_get_selection(GTK_TREE_VIEW(self->tree_view)),
                             "changed",
                             G_CALLBACK(update_buttons),
                             self);
    g_object_set_data_full(G_OBJECT(self->dialog), "history-dialog", self, g_free);
    gtk_widget_grab_default(self->open_button);
    update_list(self, 0);
    gtk_widget_show_all(self->dialog);
}

// endregion
