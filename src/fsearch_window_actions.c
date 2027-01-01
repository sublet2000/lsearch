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

#include "fsearch_window_actions.h"

#include "fsearch.h"
#include "fsearch_array.h"
#include "fsearch_clipboard.h"
#include "fsearch_column.h"
#include "fsearch_config.h"
#include "fsearch_database.h"
#include "fsearch_database_entry.h"
#include "fsearch_database_work.h"
#include "fsearch_advanced_search_dialog.h"
#include "fsearch_appearance.h"
#include "fsearch_bookmarks_ui.h"
#include "fsearch_export_dialog.h"
#include "fsearch_file_list_dialog.h"
#include "fsearch_filter_editor.h"
#include "fsearch_history_ui.h"
#include "fsearch_menu_bar.h"
#include "fsearch_shortcuts_ui.h"
#include "fsearch_rename_dialog.h"
#include "fsearch_file_utils.h"
#include "fsearch_list_view.h"
#include "fsearch_preview.h"
#include "fsearch_statusbar.h"
#include "fsearch_string_utils.h"
#include "fsearch_ui_utils.h"
#include "fsearch_window.h"

#include <gio/gio.h>
#include <glib.h>
#include <gtk/gtk.h>
#include <stdbool.h>

#ifdef HAVE_CONFIG_H
#include <config.h>
#endif

#ifndef __MACH__
#include <gio/gdesktopappinfo.h>
#endif

#include <gdk/gdk.h>
#include <glib/gi18n.h>
#include <libintl.h>
#include <stdint.h>

#ifdef GDK_WINDOWING_X11
#include <gdk/gdkx.h>
#endif

static void
action_set_active_int(GActionGroup *group, const gchar *action_name, int32_t value) {
    g_assert(G_IS_ACTION_GROUP(group));
    g_assert(G_IS_ACTION_MAP(group));

    GAction *action = g_action_map_lookup_action(G_ACTION_MAP(group), action_name);

    if (action) {
        g_simple_action_set_state(G_SIMPLE_ACTION(action), g_variant_new_int32(value));
    }
}

static void
action_set_active_bool(GActionGroup *group, const gchar *action_name, bool value) {
    g_assert(G_IS_ACTION_GROUP(group));
    g_assert(G_IS_ACTION_MAP(group));

    GAction *action = g_action_map_lookup_action(G_ACTION_MAP(group), action_name);

    if (action) {
        g_simple_action_set_state(G_SIMPLE_ACTION(action), g_variant_new_boolean(value));
    }
}

static void
action_set_enabled(GActionGroup *group, const gchar *action_name, bool value) {
    g_assert(G_IS_ACTION_GROUP(group));
    g_assert(G_IS_ACTION_MAP(group));

    GAction *action = g_action_map_lookup_action(G_ACTION_MAP(group), action_name);

    if (action) {
        g_simple_action_set_enabled(G_SIMPLE_ACTION(action), value);
    }
}

typedef void (*FsearchConfirmedFunc)(gpointer user_data);

typedef struct {
    FsearchConfirmedFunc confirmed;
    gpointer data;
    GDestroyNotify data_free;
} FsearchConfirmContext;

static void
confirm_context_free(FsearchConfirmContext *ctx) {
    if (ctx->data_free) {
        ctx->data_free(ctx->data);
    }
    g_free(ctx);
}

static void
on_confirm_response(GtkDialog *dialog, gint response, gpointer user_data) {
    FsearchConfirmContext *ctx = user_data;

    if (response == GTK_RESPONSE_OK || response == GTK_RESPONSE_YES) {
        ctx->confirmed(ctx->data);
    }
    // Destroying the dialog releases ctx, so it must happen after confirmed ran.
    gtk_widget_destroy(GTK_WIDGET(dialog));
}

static void
confirm_action_async(GtkWidget *parent,
                     GtkButtonsType buttons,
                     const char *title,
                     const char *question,
                     bool needs_confirmation,
                     FsearchConfirmedFunc confirmed,
                     gpointer data,
                     GDestroyNotify data_free) {
    if (!needs_confirmation) {
        confirmed(data);
        if (data_free) {
            data_free(data);
        }
        return;
    }

    FsearchConfirmContext *ctx = g_new0(FsearchConfirmContext, 1);
    ctx->confirmed = confirmed;
    ctx->data = data;
    ctx->data_free = data_free;

    // The dialog takes ownership of ctx and releases it when it's finalized.
    ui_utils_run_gtk_dialog_async(parent,
                                  GTK_MESSAGE_WARNING,
                                  buttons,
                                  title,
                                  question,
                                  G_CALLBACK(on_confirm_response),
                                  ctx,
                                  (GDestroyNotify)confirm_context_free);
}

static void
confirm_file_open_action(GtkWidget *parent,
                         int num_files,
                         FsearchConfirmedFunc confirmed,
                         gpointer data,
                         GDestroyNotify data_free) {
    g_autofree char *question = g_strdup_printf(ngettext("Do you really want to open %'d file?",
                                                         "Do you really want to open %'d files?",
                                                         num_files),
                                                num_files);

    confirm_action_async(parent, GTK_BUTTONS_YES_NO, _("Opening Files…"), question, num_files >= 10, confirmed, data, data_free);
}

static void
prepend_path_uri_to_array(FsearchDatabaseEntry *entry, gpointer user_data) {
    GPtrArray **file_array = (GPtrArray **)user_data;
    g_autoptr(GString) path_full = db_entry_get_path_full(entry);
    g_return_if_fail(path_full);

    char *file_uri = g_filename_to_uri(path_full->str, NULL, NULL);
    if (file_uri) {
        g_ptr_array_add(*file_array, file_uri);
    }
}

static void
prepend_string_to_list(GList **string_list,
                       FsearchDatabaseEntry *entry,
                       GString *(*get_string_func)(FsearchDatabaseEntry *)) {
    if (!entry || !string_list || !get_string_func) {
        return;
    }

    GString *string = get_string_func(entry);
    if (!string) {
        return;
    }
    *string_list = g_list_prepend(*string_list, g_string_free(g_steal_pointer(&string), FALSE));
}

static void
append_line(GString *str, const char *text) {
    if (str->len > 0) {
        g_string_append_c(str, '\n');
    }
    g_string_append(str, text);
}

static void
append_line_to_string(GString *buffer, FsearchDatabaseEntry *entry, GString *(*get_string_func)(FsearchDatabaseEntry *)) {
    if (!entry || !buffer || !get_string_func) {
        return;
    }

    g_autoptr(GString) string = get_string_func(entry);
    if (!string) {
        return;
    }
    append_line(buffer, string->str);
}

static void
prepend_full_path_to_list(FsearchDatabaseEntry *entry, gpointer user_data) {
    prepend_string_to_list(user_data, entry, db_entry_get_path_full);
}

static void
append_path_line(GString *buffer, FsearchDatabaseEntry *entry, GString *(*get_path_func)(FsearchDatabaseEntry *)) {
    g_autoptr(GString) path = entry ? get_path_func(entry) : NULL;
    if (!path) {
        return;
    }
    if (fsearch_application_get_config(FSEARCH_APPLICATION_DEFAULT)->double_quote_copy) {
        g_string_prepend_c(path, '"');
        g_string_append_c(path, '"');
    }
    append_line(buffer, path->str);
}

static void
append_full_path_to_string(FsearchDatabaseEntry *entry, gpointer user_data) {
    append_path_line(user_data, entry, db_entry_get_path_full);
}

// The folder in which something is. A folder from the options has no path in the index, because it isn't in another one
// there.
static GString *
get_parent_path(FsearchDatabaseEntry *entry) {
    g_autoptr(GString) path = db_entry_get_path(entry);
    if (path && path->len == 0) {
        g_autoptr(GString) path_full = db_entry_get_path_full(entry);
        g_autofree char *parent = g_path_get_dirname(path_full->str);
        g_string_assign(path, parent);
    }
    return g_steal_pointer(&path);
}

static void
append_path_to_string(FsearchDatabaseEntry *entry, gpointer user_data) {
    append_path_line(user_data, entry, get_parent_path);
}

static void
append_name_to_string(FsearchDatabaseEntry *entry, gpointer user_data) {
    append_line_to_string(user_data, entry, db_entry_get_name_for_display);
}

typedef struct {
    FsearchApplicationWindow *self;
    GList *file_list;
    guint num_selected_rows;
    bool delete;
} FsearchDeleteContext;

static void
delete_context_free(gpointer data) {
    FsearchDeleteContext *ctx = data;
    g_list_free_full(g_steal_pointer(&ctx->file_list), (GDestroyNotify)g_free);
    g_clear_object(&ctx->self);
    g_free(ctx);
}

static bool
is_in_one_of(GHashTable *paths, const char *path) {
    g_autofree char *parent = g_path_get_dirname(path);
    // It ends with "/" or "."
    while (strlen(parent) > 1) {
        if (g_hash_table_contains(paths, parent)) {
            return true;
        }
        char *next = g_path_get_dirname(parent);
        g_free(parent);
        parent = next;
    }
    return false;
}

static void
delete_selection_confirmed(gpointer data) {
    FsearchDeleteContext *ctx = data;
    FsearchApplicationWindow *self = ctx->self;
    GList *file_list = ctx->file_list;
    const guint num_selected_rows = ctx->num_selected_rows;
    const bool delete = ctx->delete;

    g_autoptr(GString) error_message = g_string_new(NULL);

    g_autoptr(DynamicArray) items = darray_new_full(num_selected_rows, g_free);
    g_autoptr(GHashTable) paths = g_hash_table_new(g_str_hash, g_str_equal);
    for (GList *f = file_list; f != NULL; f = f->next) {
        g_hash_table_add(paths, f->data);
    }
    for (GList *f = file_list; f != NULL; f = f->next) {
        char *path = f->data;
        if (is_in_one_of(paths, path)) {
            // It's gone together with its folder
            continue;
        }
        bool res = false;
        if (delete) {
            res = fsearch_file_utils_remove(path, error_message);
        }
        else {
            res = fsearch_file_utils_trash(path, error_message);
        }
        if (res) {
            darray_add_item(items, g_strdup(path));
        }
    }
    g_autoptr(FsearchDatabase) db = fsearch_application_get_db(FSEARCH_APPLICATION_DEFAULT);
    g_autoptr(FsearchDatabaseWork) work = fsearch_database_work_new_notify_items_removed(items);
    fsearch_database_queue_work(db, work);

    if (error_message->len > 0) {
        ui_utils_run_gtk_dialog_async(GTK_WIDGET(self),
                                      GTK_MESSAGE_WARNING,
                                      GTK_BUTTONS_OK,
                                      _("Something went wrong."),
                                      error_message->str,
                                      G_CALLBACK(gtk_widget_destroy),
                                      NULL,
                                      NULL);
    }
    // ctx (and file_list) is released by delete_context_free()
}

static void
find_folder(FsearchDatabaseEntry *entry, gpointer user_data) {
    *(bool *)user_data |= db_entry_is_folder(entry);
}

static void
fsearch_delete_selection(GSimpleAction *action, GVariant *variant, bool delete, gpointer user_data) {
    FsearchApplicationWindow *self = user_data;

    FsearchDeleteContext *ctx = g_new0(FsearchDeleteContext, 1);
    ctx->self = g_object_ref(self);
    ctx->delete = delete;
    ctx->num_selected_rows = fsearch_application_window_get_num_selected(self);
    fsearch_application_window_selection_for_each(self, prepend_full_path_to_list, &ctx->file_list);
    bool has_folders = false;
    fsearch_application_window_selection_for_each(self, find_folder, &has_folders);

    const char *format = delete ? ngettext("Do you really want to permanently delete %'d file?",
                                           "Do you really want to permanently delete %'d files?",
                                           ctx->num_selected_rows)
                                : ngettext("Do you really want to remove %'d file?",
                                           "Do you really want to remove %'d files?",
                                           ctx->num_selected_rows);
    g_autofree char *count = g_strdup_printf(format, ctx->num_selected_rows);
    const char *note = delete && has_folders ? _("Folders are deleted with everything in them.") : NULL;
    g_autofree char *question = g_strjoin("\n", count, note, NULL);

    confirm_action_async(GTK_WIDGET(self),
                         GTK_BUTTONS_OK_CANCEL,
                         delete ? _("Deleting files…") : _("Moving files to trash…"),
                         question,
                         delete || ctx->num_selected_rows > 20,
                         delete_selection_confirmed,
                         ctx,
                         delete_context_free);
}

typedef struct {
    GDBusConnection *connection;
    GPtrArray *file_array;
} FsearchFilePropertiesContext;

static void
file_properties_context_free(gpointer data) {
    FsearchFilePropertiesContext *ctx = data;
    g_clear_pointer(&ctx->file_array, g_ptr_array_unref);
    g_clear_object(&ctx->connection);
    g_free(ctx);
}

static void
file_properties_confirmed(gpointer data) {
    FsearchFilePropertiesContext *ctx = data;
    GDBusConnection *connection = ctx->connection;
    if (!connection) {
        return;
    }
    g_autoptr(GPtrArray) file_array = g_steal_pointer(&ctx->file_array);

    // ensure we have a NULL terminated array
    g_ptr_array_add(file_array, NULL);

    g_auto(GStrv) file_uris = (GStrv)g_ptr_array_free(g_steal_pointer(&file_array), FALSE);
    if (!file_uris) {
        return;
    }
    g_autoptr(GError) error = NULL;
    g_autoptr(GVariant) res = g_dbus_connection_call_sync(connection,
                                                          "org.freedesktop.FileManager1",
                                                          "/org/freedesktop/FileManager1",
                                                          "org.freedesktop.FileManager1",
                                                          "ShowItemProperties",
                                                          g_variant_new("(^ass)", file_uris, ""),
                                                          NULL,
                                                          G_DBUS_CALL_FLAGS_NONE,
                                                          -1,
                                                          NULL,
                                                          &error);
    if (error) {
        g_debug("[file_properties] %s", error->message);
    }
}

static void
fsearch_window_action_file_properties(GSimpleAction *action, GVariant *variant, gpointer user_data) {
    FsearchApplicationWindow *self = user_data;
    GDBusConnection *connection = g_application_get_dbus_connection(G_APPLICATION(FSEARCH_APPLICATION_DEFAULT));
    if (!connection) {
        g_debug("[file_properties] failed to get bus connection");
    }

    const guint num_selected_rows = fsearch_application_window_get_num_selected(self);

    FsearchFilePropertiesContext *ctx = g_new0(FsearchFilePropertiesContext, 1);
    ctx->connection = connection ? g_object_ref(connection) : NULL;
    ctx->file_array = g_ptr_array_new_full(num_selected_rows, g_free);
    fsearch_application_window_selection_for_each(self, prepend_path_uri_to_array, &ctx->file_array);

    g_autofree char *question = g_strdup_printf(ngettext("Do you really want to open %'d file property window?",
                                                         "Do you really want to open %'d file property windows?",
                                                         num_selected_rows),
                                                num_selected_rows);

    confirm_action_async(GTK_WIDGET(self),
                         GTK_BUTTONS_OK_CANCEL,
                         _("Opening file properties…"),
                         question,
                         num_selected_rows > 20,
                         file_properties_confirmed,
                         ctx,
                         file_properties_context_free);
}

static bool
open_folders_with_file_manager(GList *full_paths, GString *error_message) {
    GDBusConnection *connection = g_application_get_dbus_connection(G_APPLICATION(FSEARCH_APPLICATION_DEFAULT));
    // There's no file manager without a connection
    g_return_val_if_fail(connection, false);

    g_autoptr(GPtrArray) file_uris = g_ptr_array_new_with_free_func(g_free);
    for (GList *p = full_paths; p; p = p->next) {
        char *file_uri = g_filename_to_uri(p->data, NULL, NULL);
        if (file_uri) {
            g_ptr_array_add(file_uris, file_uri);
        }
    }
    g_ptr_array_add(file_uris, NULL);

    g_autoptr(GError) error = NULL;
    g_autoptr(GVariant) res = g_dbus_connection_call_sync(connection,
                                                          "org.freedesktop.FileManager1",
                                                          "/org/freedesktop/FileManager1",
                                                          "org.freedesktop.FileManager1",
                                                          "ShowItems",
                                                          g_variant_new("(^ass)", file_uris->pdata, ""),
                                                          NULL,
                                                          G_DBUS_CALL_FLAGS_NONE,
                                                          -1,
                                                          NULL,
                                                          &error);
    if (!res) {
        g_string_append(error_message, error->message);
    }
    return res != NULL;
}

static void
fsearch_window_action_move_to_trash(GSimpleAction *action, GVariant *variant, gpointer user_data) {
    fsearch_delete_selection(action, variant, false, user_data);
}

static void
fsearch_window_action_delete(GSimpleAction *action, GVariant *variant, gpointer user_data) {
    fsearch_delete_selection(action, variant, true, user_data);
}

static void
fsearch_window_action_invert_selection(GSimpleAction *action, GVariant *variant, gpointer user_data) {
    FsearchApplicationWindow *self = user_data;
    fsearch_application_window_invert_selection(self);
}

static void
fsearch_window_action_deselect_all(GSimpleAction *action, GVariant *variant, gpointer user_data) {
    FsearchApplicationWindow *self = user_data;
    fsearch_application_window_unselect_all(self);
}

static void
fsearch_window_action_select_all(GSimpleAction *action, GVariant *variant, gpointer user_data) {
    FsearchApplicationWindow *self = user_data;
    GtkEntry *entry = fsearch_application_window_get_search_entry(self);
    if (entry && gtk_widget_is_focus(GTK_WIDGET(entry))) {
        gtk_editable_select_region(GTK_EDITABLE(entry), 0, -1);
    }
    else {
        fsearch_application_window_select_all(self);
    }
}

static void
fsearch_window_action_cut_or_copy(GSimpleAction *action, GVariant *variant, bool copy, gpointer user_data) {
    FsearchApplicationWindow *self = user_data;
    GList *file_list = NULL;
    fsearch_application_window_selection_for_each(self, prepend_full_path_to_list, &file_list);
    file_list = g_list_reverse(file_list);
    clipboard_copy_file_list(file_list, copy);
}

static void
fsearch_window_action_cut(GSimpleAction *action, GVariant *variant, gpointer user_data) {
    fsearch_window_action_cut_or_copy(action, variant, false, user_data);
}

static void
fsearch_window_action_copy(GSimpleAction *action, GVariant *variant, gpointer user_data) {
    fsearch_window_action_cut_or_copy(action, variant, true, user_data);
}

static void
copy_selection_as_text(FsearchApplicationWindow *win, FsearchDatabaseForeachFunc text_copy_func) {
    g_autoptr(GString) file_list_buffer = g_string_sized_new(8192);
    fsearch_application_window_selection_for_each(win, text_copy_func, file_list_buffer);

    GtkClipboard *clip = gtk_clipboard_get(GDK_SELECTION_CLIPBOARD);
    gtk_clipboard_set_text(clip, file_list_buffer->str, (gint)file_list_buffer->len);
}

static void
fsearch_window_action_copy_full_path(GSimpleAction *action, GVariant *variant, gpointer user_data) {
    FsearchApplicationWindow *win = user_data;
    copy_selection_as_text(win, append_full_path_to_string);
}

static void
fsearch_window_action_copy_path(GSimpleAction *action, GVariant *variant, gpointer user_data) {
    FsearchApplicationWindow *win = user_data;
    copy_selection_as_text(win, append_path_to_string);
}

static void
fsearch_window_action_copy_name(GSimpleAction *action, GVariant *variant, gpointer user_data) {
    FsearchApplicationWindow *win = user_data;
    copy_selection_as_text(win, append_name_to_string);
}

static void
collect_selected_entry_parent_path(FsearchDatabaseEntry *entry, gpointer user_data) {
    GList **paths = user_data;
    GString *parent_path = get_parent_path(entry);
    g_return_if_fail(parent_path);

    *paths = g_list_append(*paths, g_string_free(parent_path, FALSE));
}

static void
collect_selected_entry_path(FsearchDatabaseEntry *entry, gpointer user_data) {
    GList **paths = user_data;
    GString *path = db_entry_get_path_full(entry);
    g_return_if_fail(path);

    *paths = g_list_append(*paths, g_string_free(path, FALSE));
}

static void
append_path_to_list(FsearchDatabaseEntry *entry, gpointer data) {
    GString *path_full = db_entry_get_path_full(entry);
    g_return_if_fail(path_full);

    GList **list = data;
    *list = g_list_append(*list, g_string_free(path_full, FALSE));
}

static void
append_file_to_list(FsearchDatabaseEntry *entry, gpointer data) {
    g_autoptr(GString) path_full = db_entry_get_path_full(entry);
    g_return_if_fail(path_full);

    GList **list = data;
    *list = g_list_append(*list, g_file_new_for_path(path_full->str));
}

static void
action_after_open(bool action_mouse) {
    FsearchConfig *config = fsearch_application_get_config(FSEARCH_APPLICATION_DEFAULT);

    if ((config->action_after_file_open_keyboard && !action_mouse)
        || (config->action_after_file_open_mouse && action_mouse)) {
        if (config->action_after_file_open == ACTION_AFTER_OPEN_CLOSE) {
            g_application_quit(G_APPLICATION(FSEARCH_APPLICATION_DEFAULT));
        }
        else if (config->action_after_file_open == ACTION_AFTER_OPEN_MINIMIZE) {
            gtk_window_iconify(gtk_application_get_active_window(GTK_APPLICATION(FSEARCH_APPLICATION_DEFAULT)));
        }
    }
}

typedef struct {
    FsearchApplicationWindow *win;
    GAppInfo *app_info;
} FsearchLaunchContext;

static void
launch_context_free(gpointer data) {
    FsearchLaunchContext *ctx = data;
    g_clear_object(&ctx->app_info);
    g_clear_object(&ctx->win);
    g_free(ctx);
}

static void
launch_selection_confirmed(gpointer data) {
    FsearchLaunchContext *ctx = data;
    FsearchApplicationWindow *win = ctx->win;
    GAppInfo *app_info = ctx->app_info;

    GdkDisplay *display = gtk_widget_get_display(GTK_WIDGET(win));
    g_autoptr(GdkAppLaunchContext) launch_context = gdk_display_get_app_launch_context(display);
    if (!launch_context) {
        return;
    }

    GList *file_list = NULL;
    fsearch_application_window_selection_for_each(win, append_file_to_list, &file_list);
    if (file_list) {
        fsearch_history_ui_add_search(win);
        g_autoptr(GError) error = NULL;
        if (g_app_info_launch(app_info, file_list, G_APP_LAUNCH_CONTEXT(launch_context), &error)) {
            g_autoptr(GPtrArray) paths = g_ptr_array_new_with_free_func(g_free);
            for (GList *f = file_list; f; f = f->next) {
                g_ptr_array_add(paths, g_file_get_path(f->data));
            }
            fsearch_history_ui_add_runs(paths);
        }
        else {
            ui_utils_run_gtk_dialog_async(GTK_WIDGET(win),
                                          GTK_MESSAGE_WARNING,
                                          GTK_BUTTONS_OK,
                                          _("Something went wrong."),
                                          error->message,
                                          G_CALLBACK(gtk_widget_destroy),
                                          NULL,
                                          NULL);
        }
        g_list_free_full(g_steal_pointer(&file_list), g_object_unref);
    }
}

static void
launch_selection_for_app_info(FsearchApplicationWindow *win, GAppInfo *app_info) {
    g_return_if_fail(win);
    g_return_if_fail(app_info);

    FsearchLaunchContext *ctx = g_new0(FsearchLaunchContext, 1);
    ctx->win = g_object_ref(win);
    ctx->app_info = g_object_ref(app_info);

    const guint selected_rows = fsearch_application_window_get_num_selected(win);
    confirm_file_open_action(GTK_WIDGET(win), (gint)selected_rows, launch_selection_confirmed, ctx, launch_context_free);
}

static void
fsearch_window_action_open_with(GSimpleAction *action, GVariant *variant, gpointer user_data) {
    FsearchApplicationWindow *self = user_data;

    const char *app_id = g_variant_get_string(variant, NULL);
    if (!app_id) {
        return;
    }
#ifdef __MACH__
    g_autoptr(GAppInfo) app_info = NULL;
#else
    g_autoptr(GDesktopAppInfo) app_info = g_desktop_app_info_new(app_id);
#endif

    if (!app_info) {
        return;
    }
    launch_selection_for_app_info(self, G_APP_INFO(app_info));
}

typedef struct FsearchOpenPathContext {
    guint win_id;
    gboolean triggered_with_mouse;
    gboolean show_dialog_failed_opening;
    // The files for the run history, NULL when only their folders are opened
    GPtrArray *opened_paths;
} FsearchOpenPathContext;

static void
open_path_list_callback(gboolean result, const char *error_message, gpointer user_data) {
    g_autofree FsearchOpenPathContext *ctx = user_data;
    if (result) {
        // open succeeded
        if (ctx->opened_paths) {
            fsearch_history_ui_add_runs(ctx->opened_paths);
        }
        action_after_open(ctx->triggered_with_mouse);
    }
    else if (error_message) {
        // open failed
        if (ctx->show_dialog_failed_opening) {
            GtkWindow *win = gtk_application_get_window_by_id(GTK_APPLICATION(FSEARCH_APPLICATION_DEFAULT), ctx->win_id);
            if (win) {
                ui_utils_run_gtk_dialog_async(GTK_WIDGET(win),
                                              GTK_MESSAGE_WARNING,
                                              GTK_BUTTONS_OK,
                                              _("Something went wrong."),
                                              error_message,
                                              G_CALLBACK(gtk_widget_destroy),
                                              NULL,
                                              NULL);
            }
        }
    }
    g_clear_pointer(&ctx->opened_paths, g_ptr_array_unref);
}

static bool
has_folder_open_cmd(FsearchConfig *config) {
    return config->folder_open_cmd && !fsearch_string_is_empty(config->folder_open_cmd);
}

typedef enum {
    OPEN_MODE_FILES,
    OPEN_MODE_PARENT_CMD,
    OPEN_MODE_PARENT_BUS,
    OPEN_MODE_PARENT_PATHS,
} FsearchOpenMode;

typedef struct {
    FsearchApplicationWindow *win;
    bool open_parent_folder;
    bool triggered_with_mouse;
} FsearchOpenGenericContext;

static void
open_generic_context_free(gpointer data) {
    FsearchOpenGenericContext *ctx = data;
    g_clear_object(&ctx->win);
    g_free(ctx);
}

static FsearchOpenMode
get_open_mode(bool open_parent_folder) {
    if (!open_parent_folder) {
        return OPEN_MODE_FILES;
    }
    FsearchConfig *config = fsearch_application_get_config(FSEARCH_APPLICATION_DEFAULT);
    if (has_folder_open_cmd(config)) {
        return OPEN_MODE_PARENT_CMD;
    }
    if (fsearch_application_has_file_manager_on_bus(FSEARCH_APPLICATION_DEFAULT)) {
        return OPEN_MODE_PARENT_BUS;
    }
    return OPEN_MODE_PARENT_PATHS;
}

static void
open_paths(FsearchApplicationWindow *win, GList *paths, FsearchOpenMode mode, bool triggered_with_mouse) {
    g_autoptr(GString) error_message = g_string_sized_new(8192);
    FsearchConfig *config = fsearch_application_get_config(FSEARCH_APPLICATION_DEFAULT);

    fsearch_history_ui_add_search(win);
    if (mode == OPEN_MODE_PARENT_CMD || mode == OPEN_MODE_PARENT_BUS) {
        if (mode == OPEN_MODE_PARENT_CMD) {
            fsearch_file_utils_open_path_list_with_command(paths, config->folder_open_cmd, error_message);
        }
        else {
            open_folders_with_file_manager(paths, error_message);
        }

        if (error_message->len == 0) {
            // open succeeded
            action_after_open(triggered_with_mouse);
        }
        else {
            // open failed
            if (config->show_dialog_failed_opening) {
                ui_utils_run_gtk_dialog_async(GTK_WIDGET(win),
                                              GTK_MESSAGE_WARNING,
                                              GTK_BUTTONS_OK,
                                              _("Something went wrong."),
                                              error_message->str,
                                              G_CALLBACK(gtk_widget_destroy),
                                              NULL,
                                              NULL);
            }
        }
    }
    else {
        GdkDisplay *display = gtk_widget_get_display(GTK_WIDGET(win));
        g_autoptr(GdkAppLaunchContext) launch_context = gdk_display_get_app_launch_context(display);

        FsearchOpenPathContext *open_ctx = g_new0(FsearchOpenPathContext, 1);
        open_ctx->win_id = gtk_application_window_get_id(GTK_APPLICATION_WINDOW(win));
        open_ctx->triggered_with_mouse = triggered_with_mouse;
        open_ctx->show_dialog_failed_opening = config->show_dialog_failed_opening;
        if (mode == OPEN_MODE_FILES) {
            open_ctx->opened_paths = g_ptr_array_new_with_free_func(g_free);
            for (GList *p = paths; p; p = p->next) {
                g_ptr_array_add(open_ctx->opened_paths, g_strdup(p->data));
            }
        }

        fsearch_file_utils_open_path_list(paths,
                                          config->launch_desktop_files,
                                          G_APP_LAUNCH_CONTEXT(launch_context),
                                          open_path_list_callback,
                                          open_ctx);
    }

    g_list_free_full(paths, g_free);
}

static void
open_generic_confirmed(gpointer data) {
    FsearchOpenGenericContext *ctx = data;
    FsearchApplicationWindow *win = ctx->win;
    const bool open_parent_folder = ctx->open_parent_folder;
    const bool triggered_with_mouse = ctx->triggered_with_mouse;

    const FsearchOpenMode mode = get_open_mode(open_parent_folder);

    GList *paths = NULL;
    fsearch_application_window_selection_for_each(win,
                                                  mode == OPEN_MODE_PARENT_PATHS ? collect_selected_entry_parent_path
                                                                                 : collect_selected_entry_path,
                                                  &paths);

    open_paths(win, paths, mode, triggered_with_mouse);
}

void
fsearch_window_action_open_generic(FsearchApplicationWindow *win, bool open_parent_folder, bool triggered_with_mouse) {
    FsearchOpenGenericContext *ctx = g_new0(FsearchOpenGenericContext, 1);
    ctx->win = g_object_ref(win);
    ctx->open_parent_folder = open_parent_folder;
    ctx->triggered_with_mouse = triggered_with_mouse;

    const guint selected_rows = fsearch_application_window_get_num_selected(win);
    confirm_file_open_action(GTK_WIDGET(win), (gint)selected_rows, open_generic_confirmed, ctx, open_generic_context_free);
}

void
fsearch_window_action_open_row(FsearchApplicationWindow *win, uint32_t row_idx, bool open_parent_folder) {
    g_autoptr(FsearchDatabaseEntryInfo) info = fsearch_application_window_get_entry_info_for_row(win, row_idx);
    if (!info) {
        g_debug("[open_row] no info for row %u yet, ignoring activation", row_idx);
        return;
    }

    const FsearchOpenMode mode = get_open_mode(open_parent_folder);
    GString *path = fsearch_database_entry_info_get_path_full(info);
    if (!path) {
        return;
    }

    open_paths(win,
               g_list_append(NULL, mode == OPEN_MODE_PARENT_PATHS ? g_path_get_dirname(path->str) : g_strdup(path->str)),
               mode,
               true);
}

static void
fsearch_window_action_close_window(GSimpleAction *action, GVariant *variant, gpointer user_data) {
    FsearchApplicationWindow *self = user_data;
    g_assert(FSEARCH_IS_APPLICATION_WINDOW(self));

    fsearch_application_window_prepare_shutdown(self);
    gtk_widget_destroy(GTK_WIDGET(self));
}

static void
fsearch_window_action_toggle_app_menu(GSimpleAction *action, GVariant *variant, gpointer user_data) {
    FsearchApplicationWindow *self = user_data;
    fsearch_application_window_toggle_app_menu(self);
}

static void
fsearch_window_action_open(GSimpleAction *action, GVariant *variant, gpointer user_data) {
    FsearchApplicationWindow *self = user_data;
    fsearch_window_action_open_generic(self, false, false);
}

static void
fsearch_window_action_open_folder(GSimpleAction *action, GVariant *variant, gpointer user_data) {
    FsearchApplicationWindow *self = user_data;
    fsearch_window_action_open_generic(self, true, false);
}

static void
fsearch_window_action_preview(GSimpleAction *action, GVariant *variant, gpointer user_data) {
    FsearchApplicationWindow *self = user_data;
    guint xid = 0;
    GList *file_list = NULL;

    fsearch_application_window_selection_for_each(self, prepend_full_path_to_list, &file_list);
    file_list = g_list_reverse(file_list);
    if (!file_list) {
        return;
    }

    GtkWidget *toplevel = gtk_widget_get_toplevel(GTK_WIDGET(self));
#ifdef GDK_WINDOWING_X11
    GdkWindow *window = gtk_widget_get_window(toplevel);
    if (GDK_IS_X11_WINDOW(window)) {
        xid = gdk_x11_window_get_xid(gtk_widget_get_window(toplevel));
    }
#endif

    g_autofree gchar *first_selected_uri = g_filename_to_uri((char *)file_list->data, NULL, NULL);
    fsearch_preview_call_show_file(first_selected_uri, xid, TRUE);
    g_list_free_full(g_steal_pointer(&file_list), g_free);
}

static void
open_with_portal_confirmed(gpointer data) {
    FsearchApplicationWindow *win = data;

    GList *paths = NULL;
    fsearch_application_window_selection_for_each(win, append_path_to_list, &paths);
    if (!paths) {
        return;
    }
    g_autoptr(GString) error_messages = g_string_new(NULL);
    fsearch_history_ui_add_search(win);
    if (fsearch_file_utils_open_path_list_with_portal_chooser(paths, error_messages)) {
        g_autoptr(GPtrArray) opened_paths = g_ptr_array_new_with_free_func(g_free);
        for (GList *p = paths; p; p = p->next) {
            g_ptr_array_add(opened_paths, g_strdup(p->data));
        }
        fsearch_history_ui_add_runs(opened_paths);
    }
    else {
        ui_utils_run_gtk_dialog_async(GTK_WIDGET(win),
                                      GTK_MESSAGE_WARNING,
                                      GTK_BUTTONS_OK,
                                      _("Something went wrong."),
                                      error_messages->str,
                                      G_CALLBACK(gtk_widget_destroy),
                                      NULL,
                                      NULL);
    }
    g_list_free_full(g_steal_pointer(&paths), g_free);
}

static void
on_fsearch_window_action_open_with_response(GtkDialog *dialog, gint response_id, gpointer user_data) {
    if (response_id != GTK_RESPONSE_OK) {
        gtk_widget_destroy(GTK_WIDGET(dialog));
        return;
    }

    FsearchApplicationWindow *self = user_data;
    g_autoptr(GAppInfo) app_info = gtk_app_chooser_get_app_info(GTK_APP_CHOOSER(dialog));
    gtk_widget_destroy(GTK_WIDGET(dialog));

    launch_selection_for_app_info(self, app_info);
}

static void
fsearch_window_action_open_with_other(GSimpleAction *action, GVariant *variant, gpointer user_data) {
    FsearchApplicationWindow *self = user_data;

    if (fsearch_file_utils_is_sandboxed()) {
        confirm_file_open_action(GTK_WIDGET(self),
                                 (gint)fsearch_application_window_get_num_selected(self),
                                 open_with_portal_confirmed,
                                 g_object_ref(self),
                                 g_object_unref);
        return;
    }

    // The app chooser dialog expects us to provide the content type of the file we want to open.
    // Since we support multiple selections, it's possible that the content type isn't the same for
    // every selected file. So we just provide the content type of the first selected file instead.
    g_autofree char *content_type = NULL;
    GList *file_list = NULL;
    fsearch_application_window_selection_for_each(self, append_path_to_list, &file_list);
    if (file_list) {
        const char *first_selected_path = file_list->data;
        content_type = fsearch_file_utils_get_content_type(first_selected_path, NULL);
        g_list_free_full(g_steal_pointer(&file_list), g_free);
    }

    GtkWidget *app_chooser_dlg = gtk_app_chooser_dialog_new_for_content_type(GTK_WINDOW(self),
                                                                             GTK_DIALOG_MODAL,
                                                                             content_type ? content_type
                                                                                          : "application/octet-stream");
    gtk_widget_show(app_chooser_dlg);

    GtkWidget *widget = gtk_app_chooser_dialog_get_widget(GTK_APP_CHOOSER_DIALOG(app_chooser_dlg));
    g_object_set(widget, "show-fallback", TRUE, "show-other", TRUE, NULL);

    g_signal_connect(app_chooser_dlg, "response", G_CALLBACK(on_fsearch_window_action_open_with_response), self);
}

static void
fsearch_window_action_toggle_focus(GSimpleAction *action, GVariant *variant, gpointer user_data) {
    FsearchApplicationWindow *self = user_data;
    GtkWidget *widget = GTK_WIDGET(fsearch_application_window_get_search_entry(self));
    if (gtk_widget_is_focus(widget)) {
        widget = GTK_WIDGET(fsearch_application_window_get_listview(self));
    }
    gtk_widget_grab_focus(widget);
}

static void
fsearch_window_action_focus_search(GSimpleAction *action, GVariant *variant, gpointer user_data) {
    FsearchApplicationWindow *self = user_data;
    GtkWidget *entry = GTK_WIDGET(fsearch_application_window_get_search_entry(self));
    gtk_widget_grab_focus(entry);
}

static void
fsearch_window_action_show_filter(GSimpleAction *action, GVariant *variant, gpointer user_data) {
    FsearchApplicationWindow *self = user_data;
    g_simple_action_set_state(action, variant);
    FsearchConfig *config = fsearch_application_get_config(FSEARCH_APPLICATION_DEFAULT);
    config->show_filter = g_variant_get_boolean(variant);
    fsearch_application_window_apply_search_revealer_config(self);
}

static void
fsearch_window_action_show_search_button(GSimpleAction *action, GVariant *variant, gpointer user_data) {
    FsearchApplicationWindow *self = user_data;
    g_simple_action_set_state(action, variant);
    FsearchConfig *config = fsearch_application_get_config(FSEARCH_APPLICATION_DEFAULT);
    config->show_search_button = g_variant_get_boolean(variant);
    fsearch_application_window_apply_search_revealer_config(self);
}

static void
fsearch_window_action_show_statusbar(GSimpleAction *action, GVariant *variant, gpointer user_data) {
    FsearchApplicationWindow *self = user_data;
    g_simple_action_set_state(action, variant);
    FsearchConfig *config = fsearch_application_get_config(FSEARCH_APPLICATION_DEFAULT);
    config->show_statusbar = g_variant_get_boolean(variant);
    fsearch_application_window_apply_statusbar_revealer_config(self);
}

static void
fsearch_window_action_set_thumbnail_size(GSimpleAction *action, GVariant *variant, gpointer user_data) {
    FsearchApplicationWindow *self = user_data;
    g_simple_action_set_state(action, variant);
    FsearchConfig *config = fsearch_application_get_config(FSEARCH_APPLICATION_DEFAULT);
    config->thumbnail_size = g_variant_get_int32(variant);
    fsearch_list_view_set_image_size(fsearch_application_window_get_listview(self), config->thumbnail_size);
}

static void
fsearch_window_action_show_preview_pane(GSimpleAction *action, GVariant *variant, gpointer user_data) {
    FsearchApplicationWindow *self = user_data;
    g_simple_action_set_state(action, variant);
    FsearchConfig *config = fsearch_application_get_config(FSEARCH_APPLICATION_DEFAULT);
    config->show_preview_pane = g_variant_get_boolean(variant);
    fsearch_application_window_apply_preview_pane_config(self);
}

static void
fsearch_window_action_search_in_path(GSimpleAction *action, GVariant *variant, gpointer user_data) {
    FsearchApplicationWindow *self = user_data;
    g_simple_action_set_state(action, variant);
    FsearchConfig *config = fsearch_application_get_config(FSEARCH_APPLICATION_DEFAULT);
    bool search_in_path_old = config->search_in_path;
    config->search_in_path = g_variant_get_boolean(variant);
    FsearchStatusbar *sb = fsearch_application_window_get_statusbar(self);
    fsearch_statusbar_set_revealer_visibility(sb, FSEARCH_STATUSBAR_REVEALER_SEARCH_IN_PATH, config->search_in_path);
    if (search_in_path_old != config->search_in_path) {
        fsearch_application_window_update_query_flags(self);
    }
}

static void
fsearch_window_action_search_mode(GSimpleAction *action, GVariant *variant, gpointer user_data) {
    FsearchApplicationWindow *self = user_data;
    g_simple_action_set_state(action, variant);
    FsearchConfig *config = fsearch_application_get_config(FSEARCH_APPLICATION_DEFAULT);
    bool enable_regex_old = config->enable_regex;
    config->enable_regex = g_variant_get_boolean(variant);
    FsearchStatusbar *sb = fsearch_application_window_get_statusbar(self);
    fsearch_statusbar_set_revealer_visibility(sb, FSEARCH_STATUSBAR_REVEALER_REGEX, config->enable_regex);
    if (enable_regex_old != config->enable_regex) {
        fsearch_application_window_update_query_flags(self);
    }
}

static void
fsearch_window_action_cancel_current_task(GSimpleAction *action, GVariant *variant, gpointer user_data) {
    FsearchApplicationWindow *self = user_data;
    fsearch_application_window_cancel_current_task(self);
}

static void
fsearch_window_action_match_case(GSimpleAction *action, GVariant *variant, gpointer user_data) {
    FsearchApplicationWindow *self = user_data;
    g_simple_action_set_state(action, variant);
    FsearchConfig *config = fsearch_application_get_config(FSEARCH_APPLICATION_DEFAULT);
    bool match_case_old = config->match_case;
    config->match_case = g_variant_get_boolean(variant);
    FsearchStatusbar *sb = fsearch_application_window_get_statusbar(self);
    fsearch_statusbar_set_revealer_visibility(sb, FSEARCH_STATUSBAR_REVEALER_MATCH_CASE, config->match_case);
    if (match_case_old != config->match_case) {
        fsearch_application_window_update_query_flags(self);
    }
}

static void
fsearch_window_action_match_whole_word(GSimpleAction *action, GVariant *variant, gpointer user_data) {
    FsearchApplicationWindow *self = user_data;
    g_simple_action_set_state(action, variant);
    FsearchConfig *config = fsearch_application_get_config(FSEARCH_APPLICATION_DEFAULT);
    bool match_whole_word_old = config->match_whole_word;
    config->match_whole_word = g_variant_get_boolean(variant);
    FsearchStatusbar *sb = fsearch_application_window_get_statusbar(self);
    fsearch_statusbar_set_revealer_visibility(sb, FSEARCH_STATUSBAR_REVEALER_WHOLE_WORD, config->match_whole_word);
    if (match_whole_word_old != config->match_whole_word) {
        fsearch_application_window_update_query_flags(self);
    }
}

static void
fsearch_window_action_match_diacritics(GSimpleAction *action, GVariant *variant, gpointer user_data) {
    FsearchApplicationWindow *self = user_data;
    g_simple_action_set_state(action, variant);
    FsearchConfig *config = fsearch_application_get_config(FSEARCH_APPLICATION_DEFAULT);
    const bool ignore_accents_old = config->ignore_accents;
    config->ignore_accents = !g_variant_get_boolean(variant);
    FsearchStatusbar *sb = fsearch_application_window_get_statusbar(self);
    fsearch_statusbar_set_revealer_visibility(sb, FSEARCH_STATUSBAR_REVEALER_MATCH_DIACRITICS, !config->ignore_accents);
    if (ignore_accents_old != config->ignore_accents) {
        fsearch_application_window_update_query_flags(self);
    }
}

static void
fsearch_window_action_set_filter(GSimpleAction *action, GVariant *variant, gpointer user_data) {
    FsearchApplicationWindow *self = user_data;
    g_simple_action_set_state(action, variant);
    guint active_filter = g_variant_get_int32(variant);
    fsearch_application_window_set_active_filter(self, active_filter);
}

static const FsearchColumn *
get_column_for_action(const char *action_name) {
    // "show_<id>_column"
    g_autofree char *id = NULL;
    if (g_str_has_prefix(action_name, "show_") && g_str_has_suffix(action_name, "_column")) {
        id = g_strndup(action_name + strlen("show_"), strlen(action_name) - strlen("show_") - strlen("_column"));
    }
    return fsearch_column_get_for_id(id);
}

static void
fsearch_window_action_show_column(GSimpleAction *action, GVariant *variant, gpointer user_data) {
    FsearchApplicationWindow *self = user_data;
    const FsearchColumn *column = get_column_for_action(g_action_get_name(G_ACTION(action)));
    g_return_if_fail(column);

    fsearch_column_set_visible(column,
                               fsearch_application_get_config(FSEARCH_APPLICATION_DEFAULT),
                               g_variant_get_boolean(variant));
    fsearch_application_window_update_columns(self);
    g_simple_action_set_state(action, variant);
}

static void
fsearch_window_action_size_columns_to_fit(GSimpleAction *action, GVariant *variant, gpointer user_data) {
    fsearch_application_window_size_columns_to_fit(user_data);
}

static void
fsearch_window_action_reset_columns(GSimpleAction *action, GVariant *variant, gpointer user_data) {
    fsearch_application_window_reset_columns(user_data);
    fsearch_window_actions_update(user_data);
}

static void
fsearch_window_action_export(GSimpleAction *action, GVariant *variant, gpointer user_data) {
    fsearch_export_dialog_show(user_data);
}

static void
fsearch_window_action_create_file_list(GSimpleAction *action, GVariant *variant, gpointer user_data) {
    fsearch_file_list_dialog_show(user_data);
}

static void
fsearch_window_action_add_bookmark(GSimpleAction *action, GVariant *variant, gpointer user_data) {
    fsearch_bookmarks_ui_add(user_data);
}

static void
fsearch_window_action_organize_bookmarks(GSimpleAction *action, GVariant *variant, gpointer user_data) {
    fsearch_bookmarks_ui_organize(user_data);
}

static void
fsearch_window_action_open_bookmark(GSimpleAction *action, GVariant *variant, gpointer user_data) {
    fsearch_bookmarks_ui_open(user_data, g_variant_get_uint32(variant));
}

static void
fsearch_window_action_show_history(GSimpleAction *action, GVariant *variant, gpointer user_data) {
    fsearch_history_ui_show_dialog(user_data);
}

static void
fsearch_window_action_rename(GSimpleAction *action, GVariant *variant, gpointer user_data) {
    fsearch_rename_dialog_show(user_data);
}

static void
fsearch_window_action_run_command(GSimpleAction *action, GVariant *variant, gpointer user_data) {
    fsearch_shortcuts_ui_run_command(user_data, g_variant_get_uint32(variant));
}

static void
fsearch_window_action_change_thumbnail_size(GSimpleAction *action, GVariant *variant, gpointer user_data) {
    // 0 are the columns
    static const int32_t sizes[] = {0, 64, 128, 256};
    const FsearchConfig *config = fsearch_application_get_config(FSEARCH_APPLICATION_DEFAULT);
    int32_t idx = 0;
    while (idx < (int32_t)G_N_ELEMENTS(sizes) - 1 && sizes[idx] < config->thumbnail_size) {
        ++idx;
    }
    idx = CLAMP(idx + g_variant_get_int32(variant), 0, (int32_t)G_N_ELEMENTS(sizes) - 1);
    g_action_group_change_action_state(user_data, "thumbnail_size", g_variant_new_int32(sizes[idx]));
}

static void
fsearch_window_action_sort_by(GSimpleAction *action, GVariant *variant, gpointer user_data) {
    const FsearchConfig *config = fsearch_application_get_config(FSEARCH_APPLICATION_DEFAULT);
    const FsearchColumn *column = fsearch_column_get_for_id(g_variant_get_string(variant, NULL));
    if (column && fsearch_column_is_available(column, config_get_index_flags(config))) {
        fsearch_list_view_sort(fsearch_application_window_get_listview(user_data), column->property);
    }
}

static void
fsearch_window_action_sort_ascending(GSimpleAction *action, GVariant *variant, gpointer user_data) {
    fsearch_list_view_set_sort_direction(fsearch_application_window_get_listview(user_data),
                                         g_variant_get_boolean(variant) ? FSEARCH_SORT_DIRECTION_ASCENDING
                                                                        : FSEARCH_SORT_DIRECTION_DESCENDING);
}

static void
fsearch_window_action_window_size(GSimpleAction *action, GVariant *variant, gpointer user_data) {
    // Those of Everything
    static const struct {
        int width;
        int height;
    } sizes[] = {{512, 398}, {640, 497}, {768, 597}};
    const uint32_t idx = g_variant_get_uint32(variant);
    if (idx < G_N_ELEMENTS(sizes)) {
        gtk_window_unmaximize(user_data);
        gtk_window_resize(user_data, sizes[idx].width, sizes[idx].height);
    }
    else {
        fsearch_application_window_auto_fit(user_data);
    }
}

static void
fsearch_window_action_zoom(GSimpleAction *action, GVariant *variant, gpointer user_data) {
    FsearchConfig *config = fsearch_application_get_config(FSEARCH_APPLICATION_DEFAULT);
    const int32_t step = g_variant_get_int32(variant);
    config->text_zoom = step == 0 ? 0 : CLAMP(config->text_zoom + step, FSEARCH_TEXT_ZOOM_MIN, FSEARCH_TEXT_ZOOM_MAX);
    fsearch_appearance_apply(config);
}

static void
fsearch_window_action_go_back(GSimpleAction *action, GVariant *variant, gpointer user_data) {
    fsearch_application_window_navigate(user_data, -1);
}

static void
fsearch_window_action_go_forward(GSimpleAction *action, GVariant *variant, gpointer user_data) {
    fsearch_application_window_navigate(user_data, 1);
}

static void
fsearch_window_action_go_home(GSimpleAction *action, GVariant *variant, gpointer user_data) {
    fsearch_application_window_navigate(user_data, 0);
}

static void
fsearch_window_action_refresh(GSimpleAction *action, GVariant *variant, gpointer user_data) {
    fsearch_application_window_refresh(user_data);
}

static void
fsearch_window_action_fullscreen(GSimpleAction *action, GVariant *variant, gpointer user_data) {
    GdkWindow *window = gtk_widget_get_window(user_data);
    if (window && (gdk_window_get_state(window) & GDK_WINDOW_STATE_FULLSCREEN)) {
        gtk_window_unfullscreen(user_data);
    }
    else {
        gtk_window_fullscreen(user_data);
    }
}

static void
fsearch_window_action_on_top(GSimpleAction *action, GVariant *variant, gpointer user_data) {
    g_simple_action_set_state(action, variant);
    fsearch_application_get_config(FSEARCH_APPLICATION_DEFAULT)->on_top = g_variant_get_int32(variant);
    fsearch_application_window_apply_on_top(user_data);
}

static void
fsearch_window_action_toggle_on_top(GSimpleAction *action, GVariant *variant, gpointer user_data) {
    const FsearchConfig *config = fsearch_application_get_config(FSEARCH_APPLICATION_DEFAULT);
    g_action_group_change_action_state(user_data,
                                       "on_top",
                                       g_variant_new_int32(config->on_top == CONFIG_ON_TOP_ALWAYS ? CONFIG_ON_TOP_NEVER
                                                                                                  : CONFIG_ON_TOP_ALWAYS));
}

static void
fsearch_window_action_advanced_search(GSimpleAction *action, GVariant *variant, gpointer user_data) {
    fsearch_advanced_search_dialog_show(user_data);
}

static void
on_new_filter_finished(FsearchFilter *old_filter,
                       char *name,
                       char *macro,
                       char *query,
                       FsearchQueryFlags flags,
                       gpointer user_data) {
    if (name) {
        FsearchConfig *config = fsearch_application_get_config(FSEARCH_APPLICATION_DEFAULT);
        g_autoptr(FsearchFilter) filter = fsearch_filter_new(name, macro, query, flags);
        fsearch_filter_manager_append_filter(config->filters, filter);
        config_save(config);
        fsearch_menu_bar_update(config);
        for (GList *w = gtk_application_get_windows(GTK_APPLICATION(FSEARCH_APPLICATION_DEFAULT)); w; w = w->next) {
            if (FSEARCH_IS_APPLICATION_WINDOW(w->data)) {
                fsearch_application_window_update_query_flags(w->data);
            }
        }
    }
    g_free(name);
    g_free(macro);
    g_free(query);
}

static void
fsearch_window_action_add_filter(GSimpleAction *action, GVariant *variant, gpointer user_data) {
    g_autoptr(FsearchBookmark) search = fsearch_application_window_get_search(user_data);
    fsearch_filter_editor_run(_("Add filter"),
                              user_data,
                              fsearch_filter_new("", NULL, search->query, search->flags),
                              on_new_filter_finished,
                              NULL);
}

static void
action_toggle_state_cb(GSimpleAction *saction, GVariant *parameter, gpointer user_data) {
    GAction *action = G_ACTION(saction);

    g_autoptr(GVariant) state = g_action_get_state(action);
    g_action_change_state(action, g_variant_new_boolean(!g_variant_get_boolean(state)));
}

static GActionEntry FsearchWindowActions[] = {
    {"toggle_app_menu", fsearch_window_action_toggle_app_menu},
    {"open", fsearch_window_action_open},
    {"open_with", fsearch_window_action_open_with, "s"},
    {"open_with_other", fsearch_window_action_open_with_other, "s"},
    {"open_folder", fsearch_window_action_open_folder},
    {"preview", fsearch_window_action_preview},
    {"close_window", fsearch_window_action_close_window},
    {"copy_clipboard", fsearch_window_action_copy},
    {"copy_as_text_path_and_name_clipboard", fsearch_window_action_copy_full_path},
    {"copy_as_text_name_clipboard", fsearch_window_action_copy_name},
    {"copy_as_text_path_clipboard", fsearch_window_action_copy_path},
    {"cut_clipboard", fsearch_window_action_cut},
    {"file_properties", fsearch_window_action_file_properties},
    {"move_to_trash", fsearch_window_action_move_to_trash},
    {"delete_selection", fsearch_window_action_delete},
    {"select_all", fsearch_window_action_select_all},
    {"deselect_all", fsearch_window_action_deselect_all},
    {"invert_selection", fsearch_window_action_invert_selection},
    {"toggle_focus", fsearch_window_action_toggle_focus},
    {"focus_search", fsearch_window_action_focus_search},
    {"cancel_task", action_toggle_state_cb, NULL, "true", fsearch_window_action_cancel_current_task},
    // Column popup
    {"show_path_column", action_toggle_state_cb, NULL, "true", fsearch_window_action_show_column},
    {"show_type_column", action_toggle_state_cb, NULL, "true", fsearch_window_action_show_column},
    {"show_extension_column", action_toggle_state_cb, NULL, "true", fsearch_window_action_show_column},
    {"show_size_column", action_toggle_state_cb, NULL, "true", fsearch_window_action_show_column},
    {"show_modified_column", action_toggle_state_cb, NULL, "true", fsearch_window_action_show_column},
    {"show_created_column", action_toggle_state_cb, NULL, "true", fsearch_window_action_show_column},
    {"show_accessed_column", action_toggle_state_cb, NULL, "true", fsearch_window_action_show_column},
    {"show_owner_column", action_toggle_state_cb, NULL, "true", fsearch_window_action_show_column},
    {"show_permissions_column", action_toggle_state_cb, NULL, "true", fsearch_window_action_show_column},
    {"show_runs_column", action_toggle_state_cb, NULL, "true", fsearch_window_action_show_column},
    {"show_last-run_column", action_toggle_state_cb, NULL, "true", fsearch_window_action_show_column},
    {"size_columns_to_fit", fsearch_window_action_size_columns_to_fit},
    {"export", fsearch_window_action_export},
    {"create_file_list", fsearch_window_action_create_file_list},
    {"rename", fsearch_window_action_rename},
    {"run_command", fsearch_window_action_run_command, "u"},
    {"show_history", fsearch_window_action_show_history},
    {"add_bookmark", fsearch_window_action_add_bookmark},
    {"organize_bookmarks", fsearch_window_action_organize_bookmarks},
    {"open_bookmark", fsearch_window_action_open_bookmark, "u"},
    {"reset_columns", fsearch_window_action_reset_columns},
    //{ "update_database",     fsearch_window_action_update_database },
    // View
    {"show_statusbar", action_toggle_state_cb, NULL, "true", fsearch_window_action_show_statusbar},
    {"show_preview_pane", action_toggle_state_cb, NULL, "true", fsearch_window_action_show_preview_pane},
    {"show_filter", action_toggle_state_cb, NULL, "true", fsearch_window_action_show_filter},
    {"show_search_button", action_toggle_state_cb, NULL, "true", fsearch_window_action_show_search_button},
    // Search
    {"search_in_path", action_toggle_state_cb, NULL, "true", fsearch_window_action_search_in_path},
    {"search_mode", action_toggle_state_cb, NULL, "true", fsearch_window_action_search_mode},
    {"match_case", action_toggle_state_cb, NULL, "true", fsearch_window_action_match_case},
    {"match_whole_word", action_toggle_state_cb, NULL, "true", fsearch_window_action_match_whole_word},
    {"match_diacritics", action_toggle_state_cb, NULL, "true", fsearch_window_action_match_diacritics},
    {"filter", NULL, "i", "0", fsearch_window_action_set_filter},
    {"advanced_search", fsearch_window_action_advanced_search},
    {"add_filter", fsearch_window_action_add_filter},
    {"thumbnail_size", NULL, "i", "0", fsearch_window_action_set_thumbnail_size},
    {"change_thumbnail_size", fsearch_window_action_change_thumbnail_size, "i"},
    // The state follows when the results are sorted
    {"sort_by", fsearch_window_action_sort_by, "s", "''", NULL},
    {"sort_ascending", fsearch_window_action_sort_ascending, "b", "true", NULL},
    {"window_size", fsearch_window_action_window_size, "u"},
    {"zoom", fsearch_window_action_zoom, "i"},
    {"go_back", fsearch_window_action_go_back},
    {"go_forward", fsearch_window_action_go_forward},
    {"go_home", fsearch_window_action_go_home},
    {"refresh", fsearch_window_action_refresh},
    {"fullscreen", fsearch_window_action_fullscreen},
    {"on_top", NULL, "i", "0", fsearch_window_action_on_top},
    {"toggle_on_top", fsearch_window_action_toggle_on_top},
};

void
fsearch_window_actions_update(FsearchApplicationWindow *self) {
    GActionGroup *group = G_ACTION_GROUP(self);

    const gint active_filter = fsearch_application_window_get_active_filter(self);
    const gint num_rows = fsearch_application_window_get_num_rows(self);
    const gint num_rows_selected = fsearch_application_window_get_num_selected(self);

    const bool has_file_manager_on_bus = fsearch_application_has_file_manager_on_bus(FSEARCH_APPLICATION_DEFAULT);

    action_set_enabled(group, "toggle_app_menu", TRUE);
    action_set_enabled(group, "close_window", TRUE);
    action_set_enabled(group, "select_all", num_rows >= 1 ? TRUE : FALSE);
    action_set_enabled(group, "export", num_rows >= 1 ? TRUE : FALSE);
    action_set_enabled(group, "deselect_all", num_rows_selected);
    action_set_enabled(group, "invert_selection", num_rows_selected);
    action_set_enabled(group, "copy_clipboard", num_rows_selected);
    action_set_enabled(group, "copy_as_text_path_and_name_clipboard", num_rows_selected);
    action_set_enabled(group, "copy_as_text_name_clipboard", num_rows_selected);
    action_set_enabled(group, "copy_as_text_path_clipboard", num_rows_selected);
    action_set_enabled(group, "cut_clipboard", num_rows_selected);
    action_set_enabled(group, "delete_selection", num_rows_selected);
    action_set_enabled(group, "file_properties", has_file_manager_on_bus && num_rows_selected >= 1 ? TRUE : FALSE);
    action_set_enabled(group, "move_to_trash", num_rows_selected);
    action_set_enabled(group, "rename", num_rows_selected);
    action_set_enabled(group, "run_command", num_rows_selected);
    action_set_enabled(group, "open", num_rows_selected);
    action_set_enabled(group, "open_with", num_rows_selected >= 1 ? TRUE : FALSE);
    action_set_enabled(group, "open_with_other", num_rows_selected >= 1 ? TRUE : FALSE);
    action_set_enabled(group, "open_folder", num_rows_selected);
    action_set_enabled(group, "focus_search", TRUE);
    action_set_enabled(group, "toggle_focus", TRUE);
    action_set_enabled(group, "update_database", TRUE);
    action_set_enabled(group, "show_statusbar", TRUE);
    action_set_enabled(group, "show_preview_pane", TRUE);
    action_set_enabled(group, "show_filter", TRUE);
    action_set_enabled(group, "show_search_button", TRUE);
    action_set_enabled(group, "show_name_column", FALSE);

    FsearchConfig *config = fsearch_application_get_config(FSEARCH_APPLICATION_DEFAULT);
    action_set_active_bool(group, "show_statusbar", config->show_statusbar);
    action_set_active_bool(group, "show_preview_pane", config->show_preview_pane);
    action_set_active_bool(group, "show_filter", config->show_filter);
    action_set_active_bool(group, "show_search_button", config->show_search_button);
    action_set_active_bool(group, "search_in_path", config->search_in_path);
    action_set_active_bool(group, "search_mode", config->enable_regex);
    action_set_active_bool(group, "match_case", config->match_case);
    action_set_active_bool(group, "match_whole_word", config->match_whole_word);
    action_set_active_bool(group, "match_diacritics", !config->ignore_accents);
    action_set_active_bool(group, "show_name_column", true);

    const FsearchDatabaseIndexPropertyFlags index_flags = config_get_index_flags(config);
    g_autoptr(GPtrArray) columns = fsearch_column_get_all(NULL);
    for (uint32_t i = 0; i < columns->len; ++i) {
        const FsearchColumn *column = g_ptr_array_index(columns, i);
        if (column->property == DATABASE_INDEX_PROPERTY_NAME) {
            continue;
        }
        const bool available = fsearch_column_is_available(column, index_flags);
        g_autofree char *action_name = g_strdup_printf("show_%s_column", column->id);
        action_set_active_bool(group, action_name, available && fsearch_column_get_visible(column, config));
        action_set_enabled(group, action_name, available);
    }
    action_set_active_int(group, "filter", active_filter);
    action_set_active_int(group, "thumbnail_size", config->thumbnail_size);

    FsearchListView *list_view = fsearch_application_window_get_listview(self);
    // There's none yet while the window is being created
    if (list_view) {
        const FsearchColumn *sort_column = fsearch_column_get_for_property(fsearch_list_view_get_sort_order(list_view));
        GAction *sort_action = g_action_map_lookup_action(G_ACTION_MAP(self), "sort_by");
        g_simple_action_set_state(G_SIMPLE_ACTION(sort_action), g_variant_new_string(sort_column ? sort_column->id : ""));
        action_set_active_bool(group,
                               "sort_ascending",
                               fsearch_list_view_get_sort_direction(list_view) == FSEARCH_SORT_DIRECTION_ASCENDING);
    }

#ifdef GDK_WINDOWING_X11
    // A window can't ask for this on Wayland
    const bool can_be_on_top = GDK_IS_X11_DISPLAY(gtk_widget_get_display(GTK_WIDGET(self)));
#else
    const bool can_be_on_top = false;
#endif
    action_set_active_int(group, "on_top", config->on_top);
    action_set_enabled(group, "on_top", can_be_on_top);
    action_set_enabled(group, "toggle_on_top", can_be_on_top);
}

void
fsearch_window_actions_init(FsearchApplicationWindow *self) {
    g_action_map_add_action_entries(G_ACTION_MAP(self), FsearchWindowActions, G_N_ELEMENTS(FsearchWindowActions), self);

    fsearch_window_actions_update(self);
}