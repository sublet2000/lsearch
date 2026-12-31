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

#define G_LOG_DOMAIN "fsearch-shortcuts"

#include "fsearch_shortcuts.h"

#include <gio/gio.h>
#include <glib/gi18n.h>
#include <glib/gstdio.h>
#include <string.h>

#define SHORTCUTS_GROUP "Shortcuts"
#define COMMAND_GROUP_FORMAT "Command %u"

// In the order they are shown
static const FsearchShortcut SHORTCUTS[] = {
    {"new-window", "app.new_window(false)", N_("New window"), "<Control>n", false},
    {"close-window", "win.close_window", N_("Close window"), "<Control>w", false},
    {"quit", "app.quit", N_("Quit"), "<Control>q", false},
    {"focus-search", "win.focus_search", N_("Go to the search"), "<Control>f", false},
    {"match-case", "win.match_case", N_("Match case"), "<Control>i", false},
    {"match-whole-word", "win.match_whole_word", N_("Match whole word"), "<Control>b", false},
    {"ignore-accents", "win.ignore_accents", N_("Ignore accents"), "<Control>m", false},
    {"regex", "win.search_mode", N_("Search with regular expressions"), "<Control>r", false},
    {"search-in-path", "win.search_in_path", N_("Search in path"), "<Control>u", false},
    {"history", "win.show_history", N_("History"), "<Control>h", false},
    {"add-bookmark", "win.add_bookmark", N_("Add bookmark"), "<Control>d", false},
    {"organize-bookmarks", "win.organize_bookmarks", N_("Organize bookmarks"), "<Shift><Control>b", false},
    {"open", "win.open", N_("Open"), "Return", true},
    {"open-folder", "win.open_folder", N_("Open folder"), "<Control>Return", true},
    {"preview", "win.preview", N_("Preview"), "space", true},
    {"preview-pane", "win.show_preview_pane", N_("Show preview pane"), "<Alt>p", false},
    // Shift with a digit would be a different character, which depends on the keyboard layout
    {"details", "win.thumbnail_size(0)", N_("Details"), "<Control>1", false},
    {"medium-thumbnails", "win.thumbnail_size(64)", N_("Medium thumbnails"), "<Control>2", false},
    {"large-thumbnails", "win.thumbnail_size(128)", N_("Large thumbnails"), "<Control>3", false},
    {"extra-large-thumbnails", "win.thumbnail_size(256)", N_("Extra large thumbnails"), "<Control>4", false},
    {"copy", "win.copy_clipboard", N_("Copy"), "<Control>c", true},
    {"cut", "win.cut_clipboard", N_("Cut"), "<Control>x", true},
    {"copy-path", "win.copy_as_text_path_and_name_clipboard", N_("Copy path and name as text"), "<Shift><Control>c", true},
    {"copy-name", "win.copy_as_text_name_clipboard", N_("Copy name as text"), "", true},
    {"copy-folder", "win.copy_as_text_path_clipboard", N_("Copy path as text"), "", true},
    {"rename", "win.rename", N_("Rename"), "F2", false},
    {"trash", "win.move_to_trash", N_("Move to trash"), "Delete", true},
    {"properties", "win.file_properties", N_("Properties"), "", false},
    {"select-all", "win.select_all", N_("Select all"), "<Control>a", false},
    {"deselect-all", "win.deselect_all", N_("Deselect all"), "", false},
    {"invert-selection", "win.invert_selection", N_("Invert selection"), "", false},
    {"export", "win.export", N_("Export results"), "<Control>s", false},
    {"fit-columns", "win.size_columns_to_fit", N_("Size all columns to fit"), "<Control>KP_Add", false},
    {"update-database", "app.update_database", N_("Update database"), "<Shift><Control>r", false},
    {"preferences", "app.preferences(uint32 0)", N_("Preferences"), "<Control>p", false},
    {"help", "app.help", N_("Help"), "F1", false},
};

const FsearchShortcut *
fsearch_shortcuts_get_all(uint32_t *num_shortcuts) {
    g_return_val_if_fail(num_shortcuts, NULL);
    *num_shortcuts = G_N_ELEMENTS(SHORTCUTS);
    return SHORTCUTS;
}

// region Commands

FsearchCommand *
fsearch_command_new(const char *name, const char *command, const char *accel) {
    FsearchCommand *self = g_new0(FsearchCommand, 1);
    self->name = g_strdup(name ? name : "");
    self->command = g_strdup(command ? command : "");
    self->accel = g_strdup(accel ? accel : "");
    return self;
}

void
fsearch_command_free(FsearchCommand *command) {
    if (command) {
        g_free(command->name);
        g_free(command->command);
        g_free(command->accel);
        g_free(command);
    }
}

// Replaces everything in one go. Otherwise the name of a file could contain the next placeholder.
static char *
replace_placeholders(const char *text, const char *path) {
    g_autofree char *folder = g_path_get_dirname(path);
    g_autofree char *name = g_path_get_basename(path);
    const struct {
        const char *placeholder;
        const char *value;
    } replacements[] = {{"{file}", path}, {"{folder}", folder}, {"{name}", name}};

    GString *result = g_string_new(NULL);
    while (*text) {
        bool replaced = false;
        for (uint32_t i = 0; i < G_N_ELEMENTS(replacements) && !replaced; ++i) {
            if (g_str_has_prefix(text, replacements[i].placeholder)) {
                g_string_append(result, replacements[i].value);
                text += strlen(replacements[i].placeholder);
                replaced = true;
            }
        }
        if (!replaced) {
            g_string_append_c(result, *text++);
        }
    }
    return g_string_free(result, FALSE);
}

static GStrv
build_arguments(GStrv arguments, const char *path, GPtrArray *all_paths) {
    GPtrArray *result = g_ptr_array_new();
    for (uint32_t i = 0; arguments[i]; ++i) {
        if (strcmp(arguments[i], "{files}") == 0) {
            for (uint32_t p = 0; p < all_paths->len; ++p) {
                g_ptr_array_add(result, g_strdup(g_ptr_array_index(all_paths, p)));
            }
        }
        else {
            g_ptr_array_add(result, path ? replace_placeholders(arguments[i], path) : g_strdup(arguments[i]));
        }
    }
    g_ptr_array_add(result, NULL);
    return (GStrv)g_ptr_array_free(result, FALSE);
}

GPtrArray *
fsearch_command_build(const char *command, GPtrArray *paths, GError **error) {
    g_return_val_if_fail(command, NULL);
    g_return_val_if_fail(paths, NULL);

    g_auto(GStrv) arguments = NULL;
    if (!g_shell_parse_argv(command, NULL, &arguments, error)) {
        return NULL;
    }

    bool for_each_file = false;
    bool for_all_files = false;
    for (uint32_t i = 0; arguments[i]; ++i) {
        for_each_file |= strstr(arguments[i], "{file}") || strstr(arguments[i], "{folder}")
                      || strstr(arguments[i], "{name}");
        for_all_files |= strcmp(arguments[i], "{files}") == 0;
    }
    if (!for_each_file && !for_all_files) {
        const guint num_arguments = g_strv_length(arguments);
        arguments = g_renew(char *, arguments, num_arguments + 2);
        arguments[num_arguments] = g_strdup("{files}");
        arguments[num_arguments + 1] = NULL;
    }

    GPtrArray *result = g_ptr_array_new_with_free_func((GDestroyNotify)g_strfreev);
    if (for_each_file) {
        for (uint32_t i = 0; i < paths->len; ++i) {
            g_ptr_array_add(result, build_arguments(arguments, g_ptr_array_index(paths, i), paths));
        }
    }
    else if (paths->len > 0) {
        g_ptr_array_add(result, build_arguments(arguments, NULL, paths));
    }
    return result;
}

// endregion

FsearchShortcuts *
fsearch_shortcuts_new(void) {
    FsearchShortcuts *self = g_new0(FsearchShortcuts, 1);
    self->accels = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL, g_free);
    self->commands = g_ptr_array_new_with_free_func((GDestroyNotify)fsearch_command_free);
    return self;
}

void
fsearch_shortcuts_free(FsearchShortcuts *self) {
    if (self) {
        g_hash_table_unref(self->accels);
        g_ptr_array_unref(self->commands);
        g_free(self);
    }
}

FsearchShortcuts *
fsearch_shortcuts_copy(FsearchShortcuts *self) {
    g_return_val_if_fail(self, NULL);
    FsearchShortcuts *copy = fsearch_shortcuts_new();
    for (uint32_t i = 0; i < G_N_ELEMENTS(SHORTCUTS); ++i) {
        fsearch_shortcuts_set_accel(copy, &SHORTCUTS[i], fsearch_shortcuts_get_accel(self, &SHORTCUTS[i]));
    }
    for (uint32_t i = 0; i < self->commands->len; ++i) {
        const FsearchCommand *command = g_ptr_array_index(self->commands, i);
        g_ptr_array_add(copy->commands, fsearch_command_new(command->name, command->command, command->accel));
    }
    return copy;
}

FsearchShortcuts *
fsearch_shortcuts_load(const char *path) {
    g_return_val_if_fail(path, NULL);

    FsearchShortcuts *self = fsearch_shortcuts_new();
    g_autoptr(GKeyFile) key_file = g_key_file_new();
    g_autoptr(GError) error = NULL;
    if (!g_key_file_load_from_file(key_file, path, G_KEY_FILE_NONE, &error)) {
        if (!g_error_matches(error, G_FILE_ERROR, G_FILE_ERROR_NOENT)) {
            // The next change would overwrite it, so keep what can't be read
            g_autofree char *backup_path = g_strconcat(path, ".broken", NULL);
            g_warning("Failed to read %s: %s. It's kept as %s.", path, error->message, backup_path);
            g_rename(path, backup_path);
        }
        return self;
    }

    for (uint32_t i = 0; i < G_N_ELEMENTS(SHORTCUTS); ++i) {
        g_autofree char *accel = g_key_file_get_string(key_file, SHORTCUTS_GROUP, SHORTCUTS[i].id, NULL);
        fsearch_shortcuts_set_accel(self, &SHORTCUTS[i], accel);
    }
    for (uint32_t i = 1;; ++i) {
        g_autofree char *group = g_strdup_printf(COMMAND_GROUP_FORMAT, i);
        if (!g_key_file_has_group(key_file, group)) {
            break;
        }
        g_autofree char *name = g_key_file_get_string(key_file, group, "Name", NULL);
        g_autofree char *command = g_key_file_get_string(key_file, group, "Command", NULL);
        g_autofree char *accel = g_key_file_get_string(key_file, group, "Shortcut", NULL);
        g_ptr_array_add(self->commands, fsearch_command_new(name, command, accel));
    }
    return self;
}

bool
fsearch_shortcuts_save(FsearchShortcuts *self, const char *path, GError **error) {
    g_return_val_if_fail(self, false);
    g_return_val_if_fail(path, false);

    g_autoptr(GKeyFile) key_file = g_key_file_new();
    for (uint32_t i = 0; i < G_N_ELEMENTS(SHORTCUTS); ++i) {
        const char *accel = g_hash_table_lookup(self->accels, &SHORTCUTS[i]);
        if (accel) {
            g_key_file_set_string(key_file, SHORTCUTS_GROUP, SHORTCUTS[i].id, accel);
        }
    }
    for (uint32_t i = 0; i < self->commands->len; ++i) {
        const FsearchCommand *command = g_ptr_array_index(self->commands, i);
        g_autofree char *group = g_strdup_printf(COMMAND_GROUP_FORMAT, i + 1);
        g_key_file_set_string(key_file, group, "Name", command->name);
        g_key_file_set_string(key_file, group, "Command", command->command);
        if (*command->accel) {
            g_key_file_set_string(key_file, group, "Shortcut", command->accel);
        }
    }
    return g_key_file_save_to_file(key_file, path, error);
}

const char *
fsearch_shortcuts_get_accel(FsearchShortcuts *self, const FsearchShortcut *shortcut) {
    g_return_val_if_fail(self, "");
    g_return_val_if_fail(shortcut, "");
    const char *accel = g_hash_table_lookup(self->accels, shortcut);
    return accel ? accel : shortcut->default_accel;
}

void
fsearch_shortcuts_set_accel(FsearchShortcuts *self, const FsearchShortcut *shortcut, const char *accel) {
    g_return_if_fail(self);
    g_return_if_fail(shortcut);
    if (!accel || strcmp(accel, shortcut->default_accel) == 0) {
        g_hash_table_remove(self->accels, shortcut);
    }
    else {
        g_hash_table_insert(self->accels, (gpointer)shortcut, g_strdup(accel));
    }
}
