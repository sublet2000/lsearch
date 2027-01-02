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

#include "fsearch_drag.h"

#include "fsearch_database_entry.h"
#include "fsearch_database_index_properties.h"

#define PATHS_KEY "lsearch-dragged-paths"

enum { TARGET_URIS, TARGET_TEXT };

static void
add_path(FsearchDatabaseEntry *entry, gpointer user_data) {
    GString *path = db_entry_get_path_full(entry);
    if (path) {
        g_ptr_array_add(user_data, g_string_free(path, FALSE));
    }
}

static void
on_drag_begin(GtkWidget *widget, GdkDragContext *context, gpointer user_data) {
    // Remember the paths now, the results can change until something is dropped
    GPtrArray *paths = g_ptr_array_new_with_free_func(g_free);
    fsearch_application_window_selection_for_each(user_data, add_path, paths);
    g_object_set_data_full(G_OBJECT(widget), PATHS_KEY, paths, (GDestroyNotify)g_ptr_array_unref);

    gtk_drag_set_icon_name(context, paths->len == 1 ? "text-x-generic" : "edit-copy", 0, 0);
}

static void
on_drag_data_get(GtkWidget *widget,
                 GdkDragContext *context,
                 GtkSelectionData *data,
                 guint target,
                 guint time,
                 gpointer user_data) {
    const GPtrArray *paths = g_object_get_data(G_OBJECT(widget), PATHS_KEY);
    if (!paths || paths->len == 0) {
        return;
    }
    if (target == TARGET_URIS) {
        g_auto(GStrv) uris = g_new0(char *, paths->len + 1);
        for (uint32_t i = 0; i < paths->len; ++i) {
            uris[i] = g_filename_to_uri(g_ptr_array_index(paths, i), NULL, NULL);
        }
        gtk_selection_data_set_uris(data, uris);
    }
    else {
        g_autoptr(GString) text = g_string_new(NULL);
        for (uint32_t i = 0; i < paths->len; ++i) {
            g_autofree char *path = g_filename_display_name(g_ptr_array_index(paths, i));
            g_string_append_printf(text, "%s%s", i > 0 ? "\n" : "", path);
        }
        gtk_selection_data_set_text(data, text->str, (int)text->len);
    }
}

static void
on_drag_end(GtkWidget *widget, GdkDragContext *context, gpointer user_data) {
    g_object_set_data(G_OBJECT(widget), PATHS_KEY, NULL);
}

void
fsearch_drag_setup(FsearchListView *view, FsearchApplicationWindow *win) {
    g_autoptr(GtkTargetList) targets = gtk_target_list_new(NULL, 0);
    // Not gtk_target_list_add_uri_targets(): in a Flatpak it also offers the files through the file transfer portal, where
    // they can be read only once, but Dolphin reads them twice and then gets nothing. The app can access all files, so the
    // paths are the real ones.
    gtk_target_list_add(targets, gdk_atom_intern_static_string("text/uri-list"), 0, TARGET_URIS);
    gtk_target_list_add_text_targets(targets, TARGET_TEXT);
    // The receiver moves the files on its own, as with every file manager
    fsearch_list_view_enable_row_drag(view,
                                      DATABASE_INDEX_PROPERTY_NAME,
                                      targets,
                                      GDK_ACTION_COPY | GDK_ACTION_MOVE | GDK_ACTION_LINK | GDK_ACTION_ASK);
    g_signal_connect_object(view, "drag-begin", G_CALLBACK(on_drag_begin), win, 0);
    g_signal_connect_object(view, "drag-data-get", G_CALLBACK(on_drag_data_get), win, 0);
    g_signal_connect_object(view, "drag-end", G_CALLBACK(on_drag_end), win, 0);
}
