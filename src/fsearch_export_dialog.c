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

#include "fsearch_export_dialog.h"

#include "fsearch.h"
#include "fsearch_database.h"
#include "fsearch_database_work.h"
#include "fsearch_export.h"
#include "fsearch_file_list.h"
#include "fsearch_list_view.h"
#include "fsearch_ui_utils.h"

#include <glib/gi18n.h>

static void
on_export_finished(FsearchDatabase *db, guint id, const char *error_message, gpointer user_data) {
    GtkWidget *win = user_data;
    if (id != gtk_application_window_get_id(GTK_APPLICATION_WINDOW(win))) {
        return;
    }
    g_signal_handlers_disconnect_by_func(db, on_export_finished, win);
    if (error_message) {
        ui_utils_run_gtk_dialog_async(win,
                                      GTK_MESSAGE_ERROR,
                                      GTK_BUTTONS_OK,
                                      _("The results could not be exported"),
                                      error_message,
                                      G_CALLBACK(gtk_widget_destroy),
                                      NULL,
                                      NULL);
    }
}

// The columns as they are shown in the window
static GArray *
get_visible_columns(FsearchApplicationWindow *win) {
    GArray *columns = g_array_new(FALSE, FALSE, sizeof(FsearchDatabaseIndexProperty));
    FsearchListView *view = fsearch_application_window_get_listview(win);
    for (const GList *c = fsearch_list_view_get_columns(view); c; c = c->next) {
        const FsearchListViewColumn *column = c->data;
        if (column->visible) {
            const FsearchDatabaseIndexProperty property = column->type;
            g_array_append_val(columns, property);
        }
    }
    return columns;
}

static void
export_to_file(FsearchApplicationWindow *win, GFile *file, FsearchExportFormat format) {
    g_autoptr(GArray) columns = format == FSEARCH_EXPORT_FORMAT_CSV ? get_visible_columns(win)
                                                                    : fsearch_export_parse_columns("full-path", NULL);
    g_autoptr(FsearchDatabase) db = fsearch_application_get_db(FSEARCH_APPLICATION_DEFAULT);
    g_autoptr(FsearchDatabaseWork) work =
        fsearch_database_work_new_export(gtk_application_window_get_id(GTK_APPLICATION_WINDOW(win)), file, format, columns);
    g_signal_connect_object(db, "export-finished", G_CALLBACK(on_export_finished), win, 0);
    fsearch_database_queue_work(db, work);
}

static void
on_response(GtkNativeDialog *dialog, int response, gpointer user_data) {
    FsearchApplicationWindow *win = user_data;
    if (response == GTK_RESPONSE_ACCEPT) {
        g_autoptr(GFile) file = gtk_file_chooser_get_file(GTK_FILE_CHOOSER(dialog));
        // The extension decides, so that it always fits to the content
        g_autofree char *name = file ? g_file_get_basename(file) : NULL;
        g_autofree char *name_lower = name ? g_ascii_strdown(name, -1) : NULL;
        if (name_lower) {
            export_to_file(win,
                           file,
                           g_str_has_suffix(name_lower, ".csv")          ? FSEARCH_EXPORT_FORMAT_CSV
                           : fsearch_file_list_is_file_list(name_lower) ? FSEARCH_EXPORT_FORMAT_FILE_LIST
                                                                        : FSEARCH_EXPORT_FORMAT_TXT);
        }
    }
    g_object_unref(dialog);
}

void
fsearch_export_dialog_show(FsearchApplicationWindow *win) {
    GtkFileChooserNative *dialog = gtk_file_chooser_native_new(_("Export Results"),
                                                               GTK_WINDOW(win),
                                                               GTK_FILE_CHOOSER_ACTION_SAVE,
                                                               _("_Export"),
                                                               _("_Cancel"));
    GtkFileChooser *chooser = GTK_FILE_CHOOSER(dialog);
    GtkFileFilter *filter = gtk_file_filter_new();
    gtk_file_filter_set_name(filter, _("Table with the visible columns (*.csv), file list (*.efu), or only the paths (*.txt)"));
    gtk_file_filter_add_pattern(filter, "*.csv");
    gtk_file_filter_add_pattern(filter, "*.efu");
    gtk_file_filter_add_pattern(filter, "*.txt");
    gtk_file_chooser_add_filter(chooser, filter);
    gtk_file_chooser_set_do_overwrite_confirmation(chooser, TRUE);
    gtk_file_chooser_set_current_name(chooser, "results.csv");
    gtk_native_dialog_set_modal(GTK_NATIVE_DIALOG(dialog), TRUE);
    g_signal_connect_object(dialog, "response", G_CALLBACK(on_response), win, 0);
    gtk_native_dialog_show(GTK_NATIVE_DIALOG(dialog));
}
