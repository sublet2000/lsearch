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

#include "fsearch_bookmarks_ui.h"

#include "fsearch_bookmarks.h"
#include "fsearch_column.h"
#include "fsearch_config.h"

#include <glib/gi18n.h>
#include <limits.h>

#define MAX_LABEL_LENGTH 60

static FsearchBookmarks *bookmarks = NULL;
static GMenu *bookmarks_menu = NULL;

static const struct {
    FsearchQueryFlags flag;
    const char *name;
} FLAG_NAMES[] = {
    {QUERY_FLAG_SEARCH_IN_PATH, N_("Search in Path")},
    {QUERY_FLAG_MATCH_CASE, N_("Match Case")},
    {QUERY_FLAG_WHOLE_WORD, N_("Match Whole Word")},
    {QUERY_FLAG_IGNORE_ACCENTS, N_("Ignore Diacritics")},
    {QUERY_FLAG_REGEX, N_("RegEx")},
};

static char *
shorten(const char *text) {
    if (g_utf8_strlen(text, -1) <= MAX_LABEL_LENGTH) {
        return g_strdup(text);
    }
    g_autofree char *start = g_utf8_substring(text, 0, MAX_LABEL_LENGTH - 1);
    return g_strconcat(start, "…", NULL);
}

static void
update_menu(void) {
    g_menu_remove_all(bookmarks_menu);
    for (uint32_t i = 0; i < fsearch_bookmarks_get_num(bookmarks); ++i) {
        g_autofree char *name = shorten(fsearch_bookmarks_get(bookmarks, i)->name);
        // A single underscore would be taken for a mnemonic
        g_auto(GStrv) parts = g_strsplit(name, "_", -1);
        g_autofree char *label = g_strjoinv("__", parts);
        g_autoptr(GMenuItem) item = g_menu_item_new(label, NULL);
        g_menu_item_set_action_and_target(item, "win.open_bookmark", "u", i);
        g_menu_append_item(bookmarks_menu, item);
    }
}

void
fsearch_bookmarks_ui_init(GMenu *menu) {
    g_return_if_fail(!bookmarks);

    char config_dir[PATH_MAX] = "";
    config_build_dir(config_dir, sizeof(config_dir));
    g_autofree char *path = g_build_filename(config_dir, "bookmarks.conf", NULL);
    bookmarks = fsearch_bookmarks_new(path);
    bookmarks_menu = menu ? g_object_ref(menu) : g_menu_new();
    update_menu();
}

void
fsearch_bookmarks_ui_free(void) {
    g_clear_pointer(&bookmarks, fsearch_bookmarks_free);
    g_clear_object(&bookmarks_menu);
}

static GtkWidget *
add_model_button(GtkContainer *box, const char *text, const char *action, GVariant *target) {
    GtkWidget *button = gtk_model_button_new();
    g_object_set(button, "text", text, NULL);
    gtk_actionable_set_action_target_value(GTK_ACTIONABLE(button), target);
    gtk_actionable_set_action_name(GTK_ACTIONABLE(button), action);
    gtk_container_add(box, button);
    return button;
}

void
fsearch_bookmarks_ui_fill_popover_page(GtkContainer *page) {
    g_return_if_fail(bookmarks);

    gtk_container_foreach(page, (GtkCallback)gtk_widget_destroy, NULL);

    GtkWidget *back_button = gtk_model_button_new();
    g_object_set(back_button, "text", _("Bookmarks"), "menu-name", "main", "inverted", TRUE, "centered", TRUE, NULL);
    gtk_container_add(page, back_button);

    add_model_button(page, _("Add to Bookmarks…"), "win.add_bookmark", NULL);
    add_model_button(page, _("Organize Bookmarks…"), "win.organize_bookmarks", NULL);
    const uint32_t num_bookmarks = fsearch_bookmarks_get_num(bookmarks);
    if (num_bookmarks > 0) {
        gtk_container_add(page, gtk_separator_new(GTK_ORIENTATION_HORIZONTAL));
        GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
        for (uint32_t i = 0; i < num_bookmarks; ++i) {
            g_autofree char *name = shorten(fsearch_bookmarks_get(bookmarks, i)->name);
            add_model_button(GTK_CONTAINER(box), name, "win.open_bookmark", g_variant_new_uint32(i));
        }
        GtkWidget *scrolled = gtk_scrolled_window_new(NULL, NULL);
        gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scrolled), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
        gtk_scrolled_window_set_propagate_natural_height(GTK_SCROLLED_WINDOW(scrolled), TRUE);
        gtk_scrolled_window_set_max_content_height(GTK_SCROLLED_WINDOW(scrolled), 400);
        gtk_container_add(GTK_CONTAINER(scrolled), box);
        gtk_container_add(page, scrolled);
    }
    gtk_widget_show_all(GTK_WIDGET(page));
}

// region editor

typedef struct {
    GtkWidget *dialog;
    GtkWidget *name_entry;
    GtkWidget *query_entry;
    GtkWidget *filter_button;
    GtkWidget *flags_button;
    GtkWidget *sort_button;

    FsearchBookmark *bookmark;
    // The bookmark to replace, or -1 for a new one
    int32_t idx;

    void (*changed_func)(gpointer);
    gpointer changed_func_data;
} BookmarkEditor;

static void
editor_free(gpointer data, GClosure *closure) {
    BookmarkEditor *editor = data;
    g_clear_pointer(&editor->bookmark, fsearch_bookmark_free);
    g_free(editor);
}

static bool
is_checked(GtkWidget *check_button) {
    return check_button && gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(check_button));
}

static void
on_editor_response(GtkDialog *dialog, int response, gpointer user_data) {
    BookmarkEditor *editor = user_data;
    if (response == GTK_RESPONSE_OK) {
        g_autoptr(FsearchBookmark) bookmark =
            fsearch_bookmark_new(gtk_entry_get_text(GTK_ENTRY(editor->name_entry)),
                                 gtk_entry_get_text(GTK_ENTRY(editor->query_entry)));
        if (is_checked(editor->filter_button)) {
            bookmark->filter = g_strdup(editor->bookmark->filter);
        }
        if (is_checked(editor->flags_button)) {
            bookmark->has_flags = true;
            bookmark->flags = editor->bookmark->flags;
        }
        if (is_checked(editor->sort_button)) {
            bookmark->sort_by = g_strdup(editor->bookmark->sort_by);
            bookmark->sort_descending = editor->bookmark->sort_descending;
        }
        if (editor->idx >= 0) {
            fsearch_bookmarks_replace(bookmarks, editor->idx, bookmark);
        }
        else {
            fsearch_bookmarks_append(bookmarks, bookmark);
        }
        update_menu();
        if (editor->changed_func) {
            editor->changed_func(editor->changed_func_data);
        }
    }
    gtk_widget_destroy(GTK_WIDGET(dialog));
}

static void
on_editor_name_changed(GtkEntry *entry, gpointer user_data) {
    g_autofree char *name = g_strstrip(g_strdup(gtk_entry_get_text(entry)));
    gtk_dialog_set_response_sensitive(GTK_DIALOG(user_data), GTK_RESPONSE_OK, name[0] != '\0');
}

static GtkWidget *
add_entry(GtkWidget *grid, int row, const char *label_text, const char *text) {
    GtkWidget *label = gtk_label_new_with_mnemonic(label_text);
    gtk_label_set_xalign(GTK_LABEL(label), 0.0f);
    GtkWidget *entry = gtk_entry_new();
    gtk_entry_set_text(GTK_ENTRY(entry), text);
    gtk_entry_set_width_chars(GTK_ENTRY(entry), 40);
    gtk_entry_set_activates_default(GTK_ENTRY(entry), TRUE);
    gtk_widget_set_hexpand(entry, TRUE);
    gtk_label_set_mnemonic_widget(GTK_LABEL(label), entry);
    gtk_grid_attach(GTK_GRID(grid), label, 0, row, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), entry, 1, row, 1, 1);
    return entry;
}

static GtkWidget *
add_check_button(GtkWidget *grid, int row, const char *text) {
    GtkWidget *button = gtk_check_button_new_with_label(text);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(button), TRUE);
    gtk_grid_attach(GTK_GRID(grid), button, 1, row, 1, 1);
    return button;
}

static char *
get_flags_text(FsearchQueryFlags flags) {
    g_autoptr(GString) names = g_string_new(NULL);
    for (uint32_t i = 0; i < G_N_ELEMENTS(FLAG_NAMES); ++i) {
        if (flags & FLAG_NAMES[i].flag) {
            g_string_append_printf(names, "%s%s", names->len > 0 ? ", " : "", _(FLAG_NAMES[i].name));
        }
    }
    return g_strdup_printf(_("Search options: %s"), names->len > 0 ? names->str : _("none"));
}

// Takes over the bookmark
static void
show_editor(GtkWindow *parent, FsearchBookmark *bookmark, int32_t idx, void (*changed_func)(gpointer), gpointer data) {
    BookmarkEditor *editor = g_new0(BookmarkEditor, 1);
    editor->bookmark = bookmark;
    editor->idx = idx;
    editor->changed_func = changed_func;
    editor->changed_func_data = data;
    editor->dialog = gtk_dialog_new_with_buttons(idx >= 0 ? _("Edit Bookmark") : _("Add to Bookmarks"),
                                                 parent,
                                                 GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT
                                                     | GTK_DIALOG_USE_HEADER_BAR,
                                                 _("_Cancel"),
                                                 GTK_RESPONSE_CANCEL,
                                                 idx >= 0 ? _("_OK") : _("_Add"),
                                                 GTK_RESPONSE_OK,
                                                 NULL);
    gtk_dialog_set_default_response(GTK_DIALOG(editor->dialog), GTK_RESPONSE_OK);

    GtkWidget *grid = gtk_grid_new();
    gtk_grid_set_row_spacing(GTK_GRID(grid), 6);
    gtk_grid_set_column_spacing(GTK_GRID(grid), 12);
    gtk_container_set_border_width(GTK_CONTAINER(grid), 12);
    editor->name_entry = add_entry(grid, 0, _("_Name"), bookmark->name);
    editor->query_entry = add_entry(grid, 1, _("_Search"), bookmark->query);

    if (bookmark->filter) {
        g_autofree char *text = g_strdup_printf(_("Filter: %s"), bookmark->filter);
        editor->filter_button = add_check_button(grid, 2, text);
    }
    if (bookmark->has_flags) {
        g_autofree char *text = get_flags_text(bookmark->flags);
        editor->flags_button = add_check_button(grid, 3, text);
    }
    const FsearchColumn *column = bookmark->sort_by ? fsearch_column_get_for_id(bookmark->sort_by) : NULL;
    if (column) {
        g_autofree char *text = g_strdup_printf(bookmark->sort_descending ? _("Sorted by: %s, descending")
                                                                          : _("Sorted by: %s"),
                                                _(column->title));
        editor->sort_button = add_check_button(grid, 4, text);
    }

    gtk_container_add(GTK_CONTAINER(gtk_dialog_get_content_area(GTK_DIALOG(editor->dialog))), grid);
    g_signal_connect(editor->name_entry, "changed", G_CALLBACK(on_editor_name_changed), editor->dialog);
    g_signal_connect_data(editor->dialog, "response", G_CALLBACK(on_editor_response), editor, editor_free, 0);
    on_editor_name_changed(GTK_ENTRY(editor->name_entry), editor->dialog);
    gtk_widget_show_all(editor->dialog);
}

// endregion

void
fsearch_bookmarks_ui_add(FsearchApplicationWindow *win) {
    g_return_if_fail(bookmarks);
    FsearchBookmark *bookmark = fsearch_application_window_get_search(win);
    g_free(bookmark->name);
    bookmark->name = bookmark->query[0] != '\0' ? g_strdup(bookmark->query)
                   : bookmark->filter           ? g_strdup(bookmark->filter)
                                                : g_strdup("");
    show_editor(GTK_WINDOW(win), bookmark, -1, NULL, NULL);
}

void
fsearch_bookmarks_ui_open(FsearchApplicationWindow *win, uint32_t idx) {
    g_return_if_fail(bookmarks);
    const FsearchBookmark *bookmark = fsearch_bookmarks_get(bookmarks, idx);
    if (bookmark) {
        fsearch_application_window_set_search(win, bookmark);
    }
}

// region organizer

enum {
    COLUMN_NAME,
    COLUMN_QUERY,
    NUM_COLUMNS,
};

typedef struct {
    FsearchApplicationWindow *win;
    GtkWidget *dialog;
    GtkWidget *tree_view;
    GtkWidget *open_button;
    GtkWidget *edit_button;
    GtkWidget *remove_button;
    GtkWidget *up_button;
    GtkWidget *down_button;
    GtkWidget *start_combobox;
    bool updating;
} BookmarkOrganizer;

static int32_t
organizer_get_selected(BookmarkOrganizer *self) {
    GtkTreeModel *model = NULL;
    GtkTreeIter iter;
    if (!gtk_tree_selection_get_selected(gtk_tree_view_get_selection(GTK_TREE_VIEW(self->tree_view)), &model, &iter)) {
        return -1;
    }
    g_autoptr(GtkTreePath) path = gtk_tree_model_get_path(model, &iter);
    return gtk_tree_path_get_indices(path)[0];
}

static void
organizer_update_buttons(BookmarkOrganizer *self) {
    const int32_t idx = organizer_get_selected(self);
    gtk_widget_set_sensitive(self->open_button, idx >= 0);
    gtk_widget_set_sensitive(self->edit_button, idx >= 0);
    gtk_widget_set_sensitive(self->remove_button, idx >= 0);
    gtk_widget_set_sensitive(self->up_button, idx > 0);
    gtk_widget_set_sensitive(self->down_button, idx >= 0 && idx + 1 < (int32_t)fsearch_bookmarks_get_num(bookmarks));
}

static void
organizer_update(BookmarkOrganizer *self, int32_t selected) {
    self->updating = true;

    g_autoptr(GtkListStore) store = gtk_list_store_new(NUM_COLUMNS, G_TYPE_STRING, G_TYPE_STRING);
    GtkComboBoxText *combobox = GTK_COMBO_BOX_TEXT(self->start_combobox);
    gtk_combo_box_text_remove_all(combobox);
    gtk_combo_box_text_append_text(combobox, _("An empty search"));
    gtk_combo_box_text_append_text(combobox, _("The last search"));

    const int32_t num_bookmarks = (int32_t)fsearch_bookmarks_get_num(bookmarks);
    for (int32_t i = 0; i < num_bookmarks; ++i) {
        const FsearchBookmark *bookmark = fsearch_bookmarks_get(bookmarks, i);
        gtk_list_store_insert_with_values(store,
                                          NULL,
                                          -1,
                                          COLUMN_NAME,
                                          bookmark->name,
                                          COLUMN_QUERY,
                                          bookmark->query,
                                          -1);
        g_autofree char *name = shorten(bookmark->name);
        g_autofree char *text = g_strdup_printf(_("Bookmark: %s"), name);
        gtk_combo_box_text_append_text(combobox, text);
    }
    gtk_tree_view_set_model(GTK_TREE_VIEW(self->tree_view), GTK_TREE_MODEL(store));

    uint32_t start_idx = 0;
    const FsearchBookmarksStart start = fsearch_bookmarks_get_start(bookmarks, &start_idx);
    gtk_combo_box_set_active(GTK_COMBO_BOX(combobox),
                             start == FSEARCH_BOOKMARKS_START_BOOKMARK ? (int)start_idx + FSEARCH_BOOKMARKS_START_BOOKMARK
                                                                       : (int)start);

    selected = MIN(selected, num_bookmarks - 1);
    if (selected >= 0) {
        g_autoptr(GtkTreePath) path = gtk_tree_path_new_from_indices(selected, -1);
        gtk_tree_view_set_cursor(GTK_TREE_VIEW(self->tree_view), path, NULL, FALSE);
    }
    self->updating = false;
    organizer_update_buttons(self);
}

static void
on_bookmark_edited(gpointer user_data) {
    BookmarkOrganizer *self = user_data;
    organizer_update(self, organizer_get_selected(self));
}

static void
on_edit_clicked(BookmarkOrganizer *self) {
    const int32_t idx = organizer_get_selected(self);
    if (idx >= 0) {
        // It's modal, so the bookmark and this dialog stay as they are until it gets closed
        show_editor(GTK_WINDOW(self->dialog),
                    fsearch_bookmark_copy(fsearch_bookmarks_get(bookmarks, idx)),
                    idx,
                    on_bookmark_edited,
                    self);
    }
}

static void
on_remove_clicked(BookmarkOrganizer *self) {
    const int32_t idx = organizer_get_selected(self);
    if (idx >= 0) {
        fsearch_bookmarks_remove(bookmarks, idx);
        update_menu();
        organizer_update(self, idx);
    }
}

static void
move_selected(BookmarkOrganizer *self, int32_t offset) {
    const int32_t idx = organizer_get_selected(self);
    const int32_t new_idx = idx + offset;
    if (idx < 0 || new_idx < 0 || new_idx >= (int32_t)fsearch_bookmarks_get_num(bookmarks)) {
        return;
    }
    fsearch_bookmarks_move(bookmarks, idx, new_idx);
    update_menu();
    organizer_update(self, new_idx);
}

static void
on_up_clicked(BookmarkOrganizer *self) {
    move_selected(self, -1);
}

static void
on_down_clicked(BookmarkOrganizer *self) {
    move_selected(self, 1);
}

static void
on_open_clicked(BookmarkOrganizer *self) {
    const int32_t idx = organizer_get_selected(self);
    if (idx >= 0) {
        fsearch_bookmarks_ui_open(self->win, idx);
        gtk_widget_destroy(self->dialog);
    }
}

static void
on_start_changed(BookmarkOrganizer *self) {
    if (self->updating) {
        return;
    }
    const int active = gtk_combo_box_get_active(GTK_COMBO_BOX(self->start_combobox));
    if (active >= FSEARCH_BOOKMARKS_START_BOOKMARK) {
        fsearch_bookmarks_set_start(bookmarks,
                                    FSEARCH_BOOKMARKS_START_BOOKMARK,
                                    active - FSEARCH_BOOKMARKS_START_BOOKMARK);
    }
    else if (active >= 0) {
        fsearch_bookmarks_set_start(bookmarks, active, 0);
    }
}

static GtkWidget *
add_button(BookmarkOrganizer *self, GtkWidget *box, const char *label, GCallback callback) {
    GtkWidget *button = gtk_button_new_with_mnemonic(label);
    gtk_container_add(GTK_CONTAINER(box), button);
    g_signal_connect_swapped(button, "clicked", callback, self);
    return button;
}

static void
add_column(GtkWidget *tree_view, const char *title, int column_id, int width) {
    GtkCellRenderer *renderer = gtk_cell_renderer_text_new();
    g_object_set(renderer, "ellipsize", PANGO_ELLIPSIZE_END, NULL);
    GtkTreeViewColumn *column = gtk_tree_view_column_new_with_attributes(title, renderer, "text", column_id, NULL);
    gtk_tree_view_column_set_resizable(column, TRUE);
    gtk_tree_view_column_set_sizing(column, GTK_TREE_VIEW_COLUMN_FIXED);
    gtk_tree_view_column_set_fixed_width(column, width);
    gtk_tree_view_append_column(GTK_TREE_VIEW(tree_view), column);
}

void
fsearch_bookmarks_ui_organize(FsearchApplicationWindow *win) {
    g_return_if_fail(bookmarks);

    BookmarkOrganizer *self = g_new0(BookmarkOrganizer, 1);
    self->win = win;
    self->dialog = gtk_dialog_new_with_buttons(_("Bookmarks"),
                                               GTK_WINDOW(win),
                                               GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT
                                                   | GTK_DIALOG_USE_HEADER_BAR,
                                               NULL,
                                               NULL);
    gtk_window_set_default_size(GTK_WINDOW(self->dialog), 600, 400);

    self->tree_view = gtk_tree_view_new();
    add_column(self->tree_view, _("Name"), COLUMN_NAME, 200);
    add_column(self->tree_view, _("Search"), COLUMN_QUERY, 250);
    GtkWidget *scrolled = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(scrolled), GTK_SHADOW_IN);
    gtk_container_add(GTK_CONTAINER(scrolled), self->tree_view);

    GtkWidget *buttons = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    self->open_button = add_button(self, buttons, _("_Open"), G_CALLBACK(on_open_clicked));
    gtk_widget_set_can_default(self->open_button, TRUE);
    self->edit_button = add_button(self, buttons, _("_Edit…"), G_CALLBACK(on_edit_clicked));
    self->remove_button = add_button(self, buttons, _("_Remove"), G_CALLBACK(on_remove_clicked));
    self->up_button = add_button(self, buttons, _("Move _Up"), G_CALLBACK(on_up_clicked));
    self->down_button = add_button(self, buttons, _("Move _Down"), G_CALLBACK(on_down_clicked));

    GtkWidget *list_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    gtk_box_pack_start(GTK_BOX(list_box), scrolled, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(list_box), buttons, FALSE, FALSE, 0);

    GtkWidget *start_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    GtkWidget *start_label = gtk_label_new_with_mnemonic(_("New _windows start with"));
    self->start_combobox = gtk_combo_box_text_new();
    gtk_label_set_mnemonic_widget(GTK_LABEL(start_label), self->start_combobox);
    gtk_container_add(GTK_CONTAINER(start_box), start_label);
    gtk_box_pack_start(GTK_BOX(start_box), self->start_combobox, TRUE, TRUE, 0);

    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_container_set_border_width(GTK_CONTAINER(box), 12);
    gtk_box_pack_start(GTK_BOX(box), list_box, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(box), start_box, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(gtk_dialog_get_content_area(GTK_DIALOG(self->dialog))), box, TRUE, TRUE, 0);

    g_signal_connect_swapped(self->tree_view, "row-activated", G_CALLBACK(on_open_clicked), self);
    g_signal_connect_swapped(gtk_tree_view_get_selection(GTK_TREE_VIEW(self->tree_view)),
                             "changed",
                             G_CALLBACK(organizer_update_buttons),
                             self);
    g_signal_connect_swapped(self->start_combobox, "changed", G_CALLBACK(on_start_changed), self);
    // The signals above can still be emitted while the dialog gets destroyed, so this has to be freed after its widgets
    g_object_set_data_full(G_OBJECT(self->dialog), "bookmark-organizer", self, g_free);
    gtk_widget_grab_default(self->open_button);
    organizer_update(self, 0);
    gtk_widget_show_all(self->dialog);
}

// endregion

void
fsearch_bookmarks_ui_start_window(FsearchApplicationWindow *win) {
    g_return_if_fail(bookmarks);
    const FsearchBookmark *search = fsearch_bookmarks_get_start_search(bookmarks);
    if (search) {
        fsearch_application_window_set_search(win, search);
    }
    else {
        fsearch_application_window_go_home(win);
    }
}

void
fsearch_bookmarks_ui_window_closed(FsearchApplicationWindow *win) {
    g_return_if_fail(bookmarks);
    g_autoptr(FsearchBookmark) search = fsearch_application_window_get_search(win);
    fsearch_bookmarks_set_last_search(bookmarks, search);
}
