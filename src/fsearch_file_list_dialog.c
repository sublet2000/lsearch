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

#include "fsearch_file_list_dialog.h"

#include "fsearch_file_list.h"
#include "fsearch_ui_utils.h"

#include <glib/gi18n.h>

typedef struct {
    char *folder;
    GFile *file;
} CreateContext;

static void
create_context_free(CreateContext *ctx) {
    g_clear_pointer(&ctx->folder, g_free);
    g_clear_object(&ctx->file);
    g_free(ctx);
}

static void
create_thread(GTask *task, gpointer source, gpointer task_data, GCancellable *cancellable) {
    CreateContext *ctx = task_data;
    GError *error = NULL;
    if (fsearch_file_list_create(ctx->folder, ctx->file, cancellable, &error)) {
        g_task_return_boolean(task, TRUE);
    }
    else {
        g_task_return_error(task, error);
    }
}

static void
on_created(GObject *source, GAsyncResult *result, gpointer user_data) {
    GtkWidget *win = GTK_WIDGET(source);
    g_autoptr(GError) error = NULL;
    const bool success = g_task_propagate_boolean(G_TASK(result), &error);
    if (gtk_widget_in_destruction(win) || !gtk_widget_get_realized(win)) {
        return;
    }
    const char *hint = _("To search it, add it to the folders in the preferences of the database.");
    ui_utils_run_gtk_dialog_async(win,
                                  success ? GTK_MESSAGE_INFO : GTK_MESSAGE_ERROR,
                                  GTK_BUTTONS_OK,
                                  success ? _("The file list has been created") : _("The file list could not be created"),
                                  success ? hint : error->message,
                                  G_CALLBACK(gtk_widget_destroy),
                                  NULL,
                                  NULL);
}

static void
on_file_response(GtkNativeDialog *dialog, int response, gpointer user_data) {
    if (response == GTK_RESPONSE_ACCEPT) {
        g_autofree char *path = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(dialog));
        if (path) {
            CreateContext *ctx = g_new0(CreateContext, 1);
            ctx->folder = g_strdup(g_object_get_data(G_OBJECT(dialog), "folder"));
            // Without the extension it couldn't be indexed
            g_autofree char *list_path = fsearch_file_list_is_file_list(path) ? g_strdup(path)
                                                                              : g_strconcat(path, ".efu", NULL);
            ctx->file = g_file_new_for_path(list_path);
            g_autoptr(GTask) task = g_task_new(user_data, NULL, on_created, NULL);
            g_task_set_task_data(task, ctx, (GDestroyNotify)create_context_free);
            g_task_run_in_thread(task, create_thread);
        }
    }
    g_object_unref(dialog);
}

static void
choose_file(FsearchApplicationWindow *win, const char *folder) {
    GtkFileChooserNative *dialog = gtk_file_chooser_native_new(_("Save File List"),
                                                               GTK_WINDOW(win),
                                                               GTK_FILE_CHOOSER_ACTION_SAVE,
                                                               _("_Save"),
                                                               _("_Cancel"));
    GtkFileChooser *chooser = GTK_FILE_CHOOSER(dialog);
    GtkFileFilter *filter = gtk_file_filter_new();
    gtk_file_filter_set_name(filter, _("File lists (*.efu)"));
    gtk_file_filter_add_pattern(filter, "*.efu");
    gtk_file_chooser_add_filter(chooser, filter);
    gtk_file_chooser_set_do_overwrite_confirmation(chooser, TRUE);

    g_autofree char *folder_name = g_path_get_basename(folder);
    g_autofree char *display_name = g_filename_display_name(g_strcmp0(folder_name, "/") == 0 ? "root" : folder_name);
    g_autofree char *name = g_strconcat(display_name, ".efu", NULL);
    gtk_file_chooser_set_current_name(chooser, name);

    g_object_set_data_full(G_OBJECT(dialog), "folder", g_strdup(folder), g_free);
    gtk_native_dialog_set_modal(GTK_NATIVE_DIALOG(dialog), TRUE);
    g_signal_connect_object(dialog, "response", G_CALLBACK(on_file_response), win, 0);
    gtk_native_dialog_show(GTK_NATIVE_DIALOG(dialog));
}

static void
on_folder_response(GtkNativeDialog *dialog, int response, gpointer user_data) {
    if (response == GTK_RESPONSE_ACCEPT) {
        g_autofree char *folder = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(dialog));
        if (folder) {
            choose_file(user_data, folder);
        }
    }
    g_object_unref(dialog);
}

void
fsearch_file_list_dialog_show(FsearchApplicationWindow *win) {
    GtkFileChooserNative *dialog = gtk_file_chooser_native_new(_("Folder or Disk for the File List"),
                                                               GTK_WINDOW(win),
                                                               GTK_FILE_CHOOSER_ACTION_SELECT_FOLDER,
                                                               _("_Select"),
                                                               _("_Cancel"));
    gtk_native_dialog_set_modal(GTK_NATIVE_DIALOG(dialog), TRUE);
    g_signal_connect_object(dialog, "response", G_CALLBACK(on_folder_response), win, 0);
    gtk_native_dialog_show(GTK_NATIVE_DIALOG(dialog));
}
