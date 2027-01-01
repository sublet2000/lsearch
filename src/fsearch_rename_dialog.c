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

#include "fsearch_rename_dialog.h"

#include "fsearch.h"
#include "fsearch_array.h"
#include "fsearch_database.h"
#include "fsearch_database_work.h"
#include "fsearch_rename.h"
#include "fsearch_ui_utils.h"

#include <glib/gi18n.h>
#include <string.h>

#define PREVIEW_DELAY_MS 150
#define MAX_ERRORS_SHOWN 10

enum {
    COLUMN_OLD_NAME,
    COLUMN_NEW_NAME,
    COLUMN_STATUS,
    NUM_COLUMNS,
};

typedef struct {
    GtkWidget *dialog;
    FsearchApplicationWindow *win;
    GPtrArray *items;

    // One item
    GtkWidget *name_entry;

    // Several items
    GtkWidget *stack;
    GtkWidget *find_entry;
    GtkWidget *replace_entry;
    GtkWidget *regex_button;
    GtkWidget *match_case_button;
    GtkWidget *keep_extension_button;
    GtkWidget *text_view;
    GtkWidget *tree_view;

    GtkWidget *status_label;

    guint preview_id;
    bool running;
} RenameDialog;

static void
rename_dialog_free(RenameDialog *self) {
    g_clear_handle_id(&self->preview_id, g_source_remove);
    g_clear_pointer(&self->items, g_ptr_array_unref);
    g_clear_object(&self->win);
    g_free(self);
}

static const char *
get_status_text(FsearchRenameStatus status) {
    switch (status) {
    case FSEARCH_RENAME_STATUS_OK:
        return "";
    case FSEARCH_RENAME_STATUS_UNCHANGED:
        return _("Unchanged");
    case FSEARCH_RENAME_STATUS_EMPTY:
        return _("The name is empty");
    case FSEARCH_RENAME_STATUS_INVALID:
        return _("This name isn't allowed");
    case FSEARCH_RENAME_STATUS_TOO_LONG:
        return _("The name is too long");
    case FSEARCH_RENAME_STATUS_DUPLICATE:
        return _("Several items would get this name");
    case FSEARCH_RENAME_STATUS_EXISTS:
        return _("This name already exists");
    case FSEARCH_RENAME_STATUS_MISSING:
        return _("The item doesn't exist anymore");
    }
    return "";
}

static bool
is_problem(FsearchRenameStatus status) {
    return status != FSEARCH_RENAME_STATUS_OK && status != FSEARCH_RENAME_STATUS_UNCHANGED;
}

static void
update_tree_view(RenameDialog *self) {
    GtkTreeView *view = GTK_TREE_VIEW(self->tree_view);
    g_autoptr(GtkListStore) store = gtk_list_store_new(NUM_COLUMNS, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING);
    int32_t first_problem = -1;
    for (uint32_t i = 0; i < self->items->len; ++i) {
        const FsearchRenameItem *item = g_ptr_array_index(self->items, i);
        g_autofree char *old_name = fsearch_rename_item_get_text(item->old_name);
        g_autofree char *new_name = fsearch_rename_item_get_text(item->new_name);
        gtk_list_store_insert_with_values(store,
                                          NULL,
                                          -1,
                                          COLUMN_OLD_NAME,
                                          old_name,
                                          COLUMN_NEW_NAME,
                                          new_name,
                                          COLUMN_STATUS,
                                          get_status_text(item->status),
                                          -1);
        if (first_problem < 0 && is_problem(item->status)) {
            first_problem = (int32_t)i;
        }
    }

    // Stay where the user has scrolled to, unless there's something to fix
    g_autoptr(GtkTreePath) path = NULL;
    if (first_problem >= 0) {
        path = gtk_tree_path_new_from_indices(first_problem, -1);
    }
    else {
        gtk_tree_view_get_visible_range(view, &path, NULL);
    }
    gtk_tree_view_set_model(view, GTK_TREE_MODEL(store));
    if (path) {
        gtk_tree_view_scroll_to_cell(view, path, NULL, TRUE, 0.0f, 0.0f);
    }
}

static char *
get_text_view_text(RenameDialog *self) {
    GtkTextBuffer *buffer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(self->text_view));
    GtkTextIter start, end;
    gtk_text_buffer_get_bounds(buffer, &start, &end);
    return gtk_text_buffer_get_text(buffer, &start, &end, TRUE);
}

static void
fill_text_view(RenameDialog *self) {
    g_autoptr(GString) text = g_string_new(NULL);
    for (uint32_t i = 0; i < self->items->len; ++i) {
        const FsearchRenameItem *item = g_ptr_array_index(self->items, i);
        g_autofree char *name = fsearch_rename_item_get_text(item->new_name);
        if (i > 0) {
            g_string_append_c(text, '\n');
        }
        g_string_append(text, name);
    }
    gtk_text_buffer_set_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(self->text_view)), text->str, (gint)text->len);
}

// Every line is the new name of one item
static bool
set_names_from_text(RenameDialog *self, char **error_message) {
    g_autofree char *text = get_text_view_text(self);
    g_auto(GStrv) lines = g_strsplit(text, "\n", -1);
    guint num_lines = g_strv_length(lines);
    if (num_lines == self->items->len + 1 && lines[num_lines - 1][0] == '\0') {
        // The text ends with a line break
        num_lines--;
    }
    if (num_lines != self->items->len) {
        *error_message = g_strdup_printf(_("Each item needs its own line (items: %u, lines: %u)"),
                                         self->items->len,
                                         num_lines);
        return false;
    }
    for (uint32_t i = 0; i < self->items->len; ++i) {
        fsearch_rename_item_set_new_text(g_ptr_array_index(self->items, i), lines[i]);
    }
    return true;
}

static bool
replace_names(RenameDialog *self, char **error_message) {
    const FsearchRenameReplaceOptions options = {
        .find = gtk_entry_get_text(GTK_ENTRY(self->find_entry)),
        .replace = gtk_entry_get_text(GTK_ENTRY(self->replace_entry)),
        .regex = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(self->regex_button)),
        .match_case = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(self->match_case_button)),
        .keep_extension = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(self->keep_extension_button)),
    };
    g_autoptr(GError) error = NULL;
    if (fsearch_rename_items_replace(self->items, &options, &error)) {
        return true;
    }
    *error_message = g_strdup(error->message);
    return false;
}

static bool
is_text_mode(RenameDialog *self) {
    return g_strcmp0(gtk_stack_get_visible_child_name(GTK_STACK(self->stack)), "text") == 0;
}

static void
update_preview(RenameDialog *self) {
    g_clear_handle_id(&self->preview_id, g_source_remove);

    g_autofree char *message = NULL;
    int32_t num_items = -1;
    if (self->name_entry) {
        FsearchRenameItem *item = g_ptr_array_index(self->items, 0);
        fsearch_rename_item_set_new_text(item, gtk_entry_get_text(GTK_ENTRY(self->name_entry)));
        num_items = fsearch_rename_items_check(self->items);
        message = g_strdup(is_problem(item->status) ? get_status_text(item->status) : "");
    }
    else {
        const bool names_set = is_text_mode(self) ? set_names_from_text(self, &message) : replace_names(self, &message);
        if (names_set) {
            num_items = fsearch_rename_items_check(self->items);
            if (num_items >= 0) {
                message = g_strdup_printf(ngettext("%'d item will be renamed", "%'d items will be renamed", num_items),
                                          num_items);
            }
            else {
                uint32_t num_problems = 0;
                for (uint32_t i = 0; i < self->items->len; ++i) {
                    num_problems += is_problem(((FsearchRenameItem *)g_ptr_array_index(self->items, i))->status);
                }
                message = g_strdup_printf(ngettext("%'u name can't be used", "%'u names can't be used", num_problems),
                                          num_problems);
            }
            update_tree_view(self);
        }
    }

    gtk_label_set_text(GTK_LABEL(self->status_label), message);
    GtkStyleContext *style = gtk_widget_get_style_context(self->status_label);
    if (num_items < 0) {
        gtk_style_context_add_class(style, GTK_STYLE_CLASS_ERROR);
    }
    else {
        gtk_style_context_remove_class(style, GTK_STYLE_CLASS_ERROR);
    }
    gtk_dialog_set_response_sensitive(GTK_DIALOG(self->dialog), GTK_RESPONSE_OK, num_items > 0);
}

static gboolean
on_preview_timeout(gpointer user_data) {
    RenameDialog *self = user_data;
    self->preview_id = 0;
    update_preview(self);
    return G_SOURCE_REMOVE;
}

static void
queue_preview(RenameDialog *self) {
    // What's shown doesn't fit to the input until the preview is updated
    gtk_dialog_set_response_sensitive(GTK_DIALOG(self->dialog), GTK_RESPONSE_OK, FALSE);
    g_clear_handle_id(&self->preview_id, g_source_remove);
    self->preview_id = g_timeout_add(PREVIEW_DELAY_MS, on_preview_timeout, self);
}

static void
on_mode_changed(RenameDialog *self) {
    if (is_text_mode(self)) {
        // Go on with the names from the other page
        fill_text_view(self);
    }
    update_preview(self);
}

static void
show_errors(RenameDialog *self) {
    g_autoptr(GString) text = g_string_new(NULL);
    uint32_t num_errors = 0;
    for (uint32_t i = 0; i < self->items->len; ++i) {
        const FsearchRenameItem *item = g_ptr_array_index(self->items, i);
        const char *error = item->error ? item->error : is_problem(item->status) ? get_status_text(item->status) : NULL;
        if (!error) {
            continue;
        }
        if (num_errors < MAX_ERRORS_SHOWN) {
            g_autofree char *name = fsearch_rename_item_get_text(item->old_name);
            g_string_append_printf(text, "%s%s: %s", num_errors ? "\n" : "", name, error);
        }
        num_errors++;
    }
    if (num_errors > MAX_ERRORS_SHOWN) {
        g_string_append_c(text, '\n');
        const uint32_t num_more = num_errors - MAX_ERRORS_SHOWN;
        g_string_append_printf(text, ngettext("and %'u more", "and %'u more", num_more), num_more);
    }
    g_autofree char *title = g_strdup_printf(ngettext("%'u item could not be renamed",
                                                      "%'u items could not be renamed",
                                                      num_errors),
                                             num_errors);
    ui_utils_run_gtk_dialog_async(GTK_WIDGET(self->win),
                                  GTK_MESSAGE_ERROR,
                                  GTK_BUTTONS_OK,
                                  title,
                                  text->str,
                                  G_CALLBACK(gtk_widget_destroy),
                                  NULL,
                                  NULL);
}

static void
notify_database(RenameDialog *self) {
    g_autoptr(DynamicArray) old_paths = darray_new_full(self->items->len, g_free);
    g_autoptr(DynamicArray) new_paths = darray_new_full(self->items->len, g_free);
    for (uint32_t i = 0; i < self->items->len; ++i) {
        const FsearchRenameItem *item = g_ptr_array_index(self->items, i);
        if (item->done) {
            darray_add_item(old_paths, g_build_filename(item->folder, item->old_name, NULL));
            darray_add_item(new_paths, g_build_filename(item->folder, item->new_name, NULL));
        }
    }
    if (darray_get_num_items(old_paths) == 0) {
        return;
    }
    g_autoptr(FsearchDatabase) db = fsearch_application_get_db(FSEARCH_APPLICATION_DEFAULT);
    g_autoptr(FsearchDatabaseWork) work = fsearch_database_work_new_notify_items_renamed(old_paths, new_paths);
    fsearch_database_queue_work(db, work);
}

static void
rename_thread(GTask *task, gpointer source, gpointer task_data, GCancellable *cancellable) {
    RenameDialog *self = task_data;
    g_task_return_boolean(task, fsearch_rename_items_run(self->items));
}

static void
on_rename_finished(GObject *source, GAsyncResult *result, gpointer user_data) {
    RenameDialog *self = user_data;
    notify_database(self);
    // The window can be closed in the meantime
    if (self->dialog) {
        if (!g_task_propagate_boolean(G_TASK(result), NULL)) {
            show_errors(self);
        }
        gtk_widget_destroy(self->dialog);
    }
    rename_dialog_free(self);
}

static void
on_destroy(GtkWidget *dialog, gpointer user_data) {
    RenameDialog *self = user_data;
    self->dialog = NULL;
    g_clear_handle_id(&self->preview_id, g_source_remove);
    if (!self->running) {
        // on_rename_finished() cleans up otherwise
        rename_dialog_free(self);
    }
}

static gboolean
on_delete_event(GtkWidget *dialog, GdkEvent *event, gpointer user_data) {
    // Renaming can't be stopped halfway
    const RenameDialog *self = user_data;
    return self->running;
}

static void
on_response(GtkDialog *dialog, int response, gpointer user_data) {
    RenameDialog *self = user_data;
    if (self->running) {
        return;
    }
    if (response != GTK_RESPONSE_OK) {
        gtk_widget_destroy(GTK_WIDGET(dialog));
        return;
    }
    self->running = true;
    gtk_widget_set_sensitive(GTK_WIDGET(dialog), FALSE);
    g_autoptr(GTask) task = g_task_new(NULL, NULL, on_rename_finished, self);
    g_task_set_task_data(task, self, NULL);
    g_task_run_in_thread(task, rename_thread);
}

static GtkWidget *
add_check_button(RenameDialog *self, GtkWidget *box, const char *label) {
    GtkWidget *button = gtk_check_button_new_with_mnemonic(label);
    gtk_container_add(GTK_CONTAINER(box), button);
    g_signal_connect_swapped(button, "toggled", G_CALLBACK(queue_preview), self);
    return button;
}

static GtkWidget *
add_labeled_entry(RenameDialog *self, GtkWidget *grid, int row, const char *text) {
    GtkWidget *label = gtk_label_new_with_mnemonic(text);
    gtk_label_set_xalign(GTK_LABEL(label), 0.0f);
    GtkWidget *entry = gtk_entry_new();
    gtk_widget_set_hexpand(entry, TRUE);
    gtk_entry_set_activates_default(GTK_ENTRY(entry), TRUE);
    gtk_label_set_mnemonic_widget(GTK_LABEL(label), entry);
    gtk_grid_attach(GTK_GRID(grid), label, 0, row, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), entry, 1, row, 1, 1);
    g_signal_connect_swapped(entry, "changed", G_CALLBACK(queue_preview), self);
    return entry;
}

static GtkWidget *
create_replace_page(RenameDialog *self) {
    GtkWidget *grid = gtk_grid_new();
    gtk_grid_set_row_spacing(GTK_GRID(grid), 6);
    gtk_grid_set_column_spacing(GTK_GRID(grid), 12);
    self->find_entry = add_labeled_entry(self, grid, 0, _("_Find"));
    self->replace_entry = add_labeled_entry(self, grid, 1, _("Replace _with"));

    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    self->match_case_button = add_check_button(self, box, _("Match _case"));
    self->regex_button = add_check_button(self, box, _("Regular _expression"));
    gtk_widget_set_tooltip_text(self->regex_button,
                                _("The replacement can contain groups of the expression: \\1 is the first one"));
    self->keep_extension_button = add_check_button(self, box, _("_Leave extensions alone"));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(self->keep_extension_button), TRUE);
    gtk_grid_attach(GTK_GRID(grid), box, 1, 2, 1, 1);
    return grid;
}

static GtkWidget *
create_scrolled_window(GtkWidget *child, int height) {
    GtkWidget *scrolled = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(scrolled), GTK_SHADOW_IN);
    gtk_scrolled_window_set_min_content_height(GTK_SCROLLED_WINDOW(scrolled), height);
    gtk_container_add(GTK_CONTAINER(scrolled), child);
    return scrolled;
}

static GtkWidget *
create_text_page(RenameDialog *self) {
    self->text_view = gtk_text_view_new();
    gtk_text_view_set_left_margin(GTK_TEXT_VIEW(self->text_view), 6);
    gtk_text_view_set_right_margin(GTK_TEXT_VIEW(self->text_view), 6);
    // Tab still leads to the buttons
    gtk_text_view_set_accepts_tab(GTK_TEXT_VIEW(self->text_view), FALSE);
    g_signal_connect_swapped(gtk_text_view_get_buffer(GTK_TEXT_VIEW(self->text_view)),
                             "changed",
                             G_CALLBACK(queue_preview),
                             self);
    return create_scrolled_window(self->text_view, 180);
}

static void
add_tree_view_column(GtkWidget *tree_view, const char *title, int column_id, int width) {
    GtkCellRenderer *renderer = gtk_cell_renderer_text_new();
    g_object_set(renderer, "ellipsize", PANGO_ELLIPSIZE_MIDDLE, NULL);
    GtkTreeViewColumn *column = gtk_tree_view_column_new_with_attributes(title, renderer, "text", column_id, NULL);
    gtk_tree_view_column_set_sizing(column, GTK_TREE_VIEW_COLUMN_FIXED);
    gtk_tree_view_column_set_fixed_width(column, width);
    gtk_tree_view_column_set_resizable(column, TRUE);
    gtk_tree_view_append_column(GTK_TREE_VIEW(tree_view), column);
}

static GtkWidget *
create_preview(RenameDialog *self) {
    self->tree_view = gtk_tree_view_new();
    add_tree_view_column(self->tree_view, _("Old Name"), COLUMN_OLD_NAME, 250);
    add_tree_view_column(self->tree_view, _("New Name"), COLUMN_NEW_NAME, 250);
    add_tree_view_column(self->tree_view, _("Status"), COLUMN_STATUS, 200);
    gtk_tree_view_set_fixed_height_mode(GTK_TREE_VIEW(self->tree_view), TRUE);
    gtk_tree_view_set_enable_search(GTK_TREE_VIEW(self->tree_view), FALSE);
    return create_scrolled_window(self->tree_view, 200);
}

static void
create_content_for_many(RenameDialog *self, GtkWidget *box) {
    self->stack = gtk_stack_new();
    gtk_stack_set_vhomogeneous(GTK_STACK(self->stack), FALSE);
    gtk_stack_add_titled(GTK_STACK(self->stack), create_replace_page(self), "replace", _("Find and Replace"));
    gtk_stack_add_titled(GTK_STACK(self->stack), create_text_page(self), "text", _("Edit as Text"));

    GtkWidget *switcher = gtk_stack_switcher_new();
    gtk_stack_switcher_set_stack(GTK_STACK_SWITCHER(switcher), GTK_STACK(self->stack));
    gtk_widget_set_halign(switcher, GTK_ALIGN_CENTER);

    gtk_box_pack_start(GTK_BOX(box), switcher, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), self->stack, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), create_preview(self), TRUE, TRUE, 0);
    gtk_window_set_default_size(GTK_WINDOW(self->dialog), 740, 540);
}

static void
create_content_for_one(RenameDialog *self, GtkWidget *box) {
    const FsearchRenameItem *item = g_ptr_array_index(self->items, 0);
    g_autofree char *name = fsearch_rename_item_get_text(item->old_name);
    self->name_entry = gtk_entry_new();
    gtk_entry_set_text(GTK_ENTRY(self->name_entry), name);
    gtk_entry_set_width_chars(GTK_ENTRY(self->name_entry), 50);
    gtk_entry_set_activates_default(GTK_ENTRY(self->name_entry), TRUE);
    g_signal_connect_swapped(self->name_entry, "changed", G_CALLBACK(update_preview), self);
    gtk_box_pack_start(GTK_BOX(box), self->name_entry, FALSE, FALSE, 0);
}

// Only selects what's usually changed: the name without its extension
static void
select_name(RenameDialog *self) {
    const FsearchRenameItem *item = g_ptr_array_index(self->items, 0);
    g_autofree char *path = g_build_filename(item->folder, item->old_name, NULL);
    const char *text = gtk_entry_get_text(GTK_ENTRY(self->name_entry));
    const FsearchConfig *config = fsearch_application_get_config(FSEARCH_APPLICATION_DEFAULT);
    const char *dot = !config->dont_select_extension || g_file_test(path, G_FILE_TEST_IS_DIR) ? NULL : strrchr(text, '.');
    gtk_entry_grab_focus_without_selecting(GTK_ENTRY(self->name_entry));
    gtk_editable_select_region(GTK_EDITABLE(self->name_entry),
                               0,
                               dot && dot != text ? (gint)g_utf8_pointer_to_offset(text, dot) : -1);
}

typedef struct {
    GPtrArray *paths;
    char *root;
} SelectionContext;

static void
collect_path(FsearchDatabaseEntry *entry, gpointer user_data) {
    SelectionContext *ctx = user_data;
    g_autoptr(GString) path = db_entry_get_path_full(entry);
    if (!path) {
        return;
    }
    if (!db_entry_get_parent(entry) && !ctx->root) {
        ctx->root = g_strdup(path->str);
    }
    g_ptr_array_add(ctx->paths, g_strdup(path->str));
}

void
fsearch_rename_dialog_show(FsearchApplicationWindow *win) {
    g_autoptr(GPtrArray) paths = g_ptr_array_new_with_free_func(g_free);
    SelectionContext ctx = {.paths = paths};
    fsearch_application_window_selection_for_each(win, collect_path, &ctx);
    g_autofree char *root = ctx.root;
    if (root) {
        // It would be missing in the index from then on
        g_autofree char *root_display = g_filename_display_name(root);
        g_autofree char *text =
            g_strdup_printf(_("“%s” is one of the folders to index. Change it in the preferences if you rename it."),
                            root_display);
        ui_utils_run_gtk_dialog_async(GTK_WIDGET(win),
                                      GTK_MESSAGE_INFO,
                                      GTK_BUTTONS_OK,
                                      _("This folder can't be renamed here"),
                                      text,
                                      G_CALLBACK(gtk_widget_destroy),
                                      NULL,
                                      NULL);
        return;
    }
    if (paths->len == 0) {
        return;
    }

    RenameDialog *self = g_new0(RenameDialog, 1);
    self->win = g_object_ref(win);
    self->items = fsearch_rename_items_new(paths);
    g_autofree char *title = g_strdup_printf(ngettext("Rename %'u Item", "Rename %'u Items", paths->len), paths->len);
    self->dialog = gtk_dialog_new_with_buttons(paths->len == 1 ? _("Rename") : title,
                                               GTK_WINDOW(win),
                                               GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT
                                                   | GTK_DIALOG_USE_HEADER_BAR,
                                               _("_Cancel"),
                                               GTK_RESPONSE_CANCEL,
                                               _("_Rename"),
                                               GTK_RESPONSE_OK,
                                               NULL);
    gtk_dialog_set_default_response(GTK_DIALOG(self->dialog), GTK_RESPONSE_OK);

    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_container_set_border_width(GTK_CONTAINER(box), 12);
    if (paths->len == 1) {
        create_content_for_one(self, box);
    }
    else {
        create_content_for_many(self, box);
    }
    self->status_label = gtk_label_new(NULL);
    gtk_label_set_xalign(GTK_LABEL(self->status_label), 0.0f);
    gtk_label_set_line_wrap(GTK_LABEL(self->status_label), TRUE);
    gtk_box_pack_end(GTK_BOX(box), self->status_label, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(gtk_dialog_get_content_area(GTK_DIALOG(self->dialog))), box, TRUE, TRUE, 0);

    if (self->stack) {
        g_signal_connect_swapped(self->stack, "notify::visible-child", G_CALLBACK(on_mode_changed), self);
    }
    g_signal_connect(self->dialog, "response", G_CALLBACK(on_response), self);
    g_signal_connect(self->dialog, "delete-event", G_CALLBACK(on_delete_event), self);
    g_signal_connect(self->dialog, "destroy", G_CALLBACK(on_destroy), self);
    gtk_widget_show_all(self->dialog);
    if (self->name_entry) {
        select_name(self);
    }
    else {
        gtk_widget_grab_focus(self->find_entry);
    }
    update_preview(self);
}
