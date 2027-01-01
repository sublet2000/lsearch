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

// In the order they are shown, the keys are those of Everything if it has the same command
// clang-format off
static const FsearchShortcut SHORTCUTS[] = {
    {"new-window", "app.new_window(false)", N_("New window"), "<Control>n", NULL, false},
    {"close-window", "win.close_window", N_("Close window"), "<Control>w", NULL, false},
    {"quit", "app.quit", N_("Exit"), "<Control>q", NULL, false},
    {"focus-search", "win.focus_search", N_("Go to the search"), "<Control>f", "F3 <Alt>d", false},
    {"match-case", "win.match_case", N_("Match case"), "<Control>i", NULL, false},
    {"match-whole-word", "win.match_whole_word", N_("Match whole word"), "<Control>b", NULL, false},
    {"search-in-path", "win.search_in_path", N_("Match path"), "<Control>u", NULL, false},
    {"ignore-accents", "win.match_diacritics", N_("Match diacritics"), "<Control>m", NULL, false},
    {"regex", "win.search_mode", N_("Search with regular expressions"), "<Control>r", NULL, false},
    {"advanced-search", "win.advanced_search", N_("Advanced search"), "", NULL, false},
    {"add-filter", "win.add_filter", N_("Add to filters"), "", NULL, false},
    {"organize-filters", "app.preferences(uint32 1)", N_("Organize filters"), "<Shift><Control>f", NULL, false},
    {"history", "win.show_history", N_("Show all history"), "<Control>h", "<Shift><Control>h", false},
    {"go-home", "win.go_home", N_("Go to the home search"), "<Alt>Home", NULL, false},
    {"go-back", "win.go_back", N_("Go to the previous search"), "<Alt>Left", "Back", false},
    {"go-forward", "win.go_forward", N_("Go to the next search"), "<Alt>Right", "Forward", false},
    {"add-bookmark", "win.add_bookmark", N_("Add bookmark"), "<Control>d", NULL, false},
    {"organize-bookmarks", "win.organize_bookmarks", N_("Organize bookmarks"), "<Shift><Control>b", NULL, false},
    {"open", "win.open", N_("Open"), "Return", NULL, true},
    {"open-folder", "win.open_folder", N_("Open path"), "<Control>Return", NULL, true},
    {"preview", "win.preview", N_("Preview"), "<Shift>space", NULL, true},
    {"copy", "win.copy_clipboard", N_("Copy"), "<Control>c", "<Control>Insert", true},
    {"cut", "win.cut_clipboard", N_("Cut"), "<Control>x", NULL, true},
    {"copy-path", "win.copy_as_text_path_and_name_clipboard", N_("Copy full name to clipboard"), "<Shift><Control>c", NULL, true},
    {"copy-folder", "win.copy_as_text_path_clipboard", N_("Copy path to clipboard"), "", NULL, true},
    {"copy-name", "win.copy_as_text_name_clipboard", N_("Copy name to clipboard"), "", NULL, true},
    {"rename", "win.rename", N_("Rename"), "F2", NULL, false},
    {"trash", "win.move_to_trash", N_("Delete"), "Delete", NULL, true},
    {"delete-permanently", "win.delete_selection", N_("Delete permanently"), "<Shift>Delete", NULL, true},
    {"properties", "win.file_properties", N_("Properties"), "<Alt>Return", NULL, true},
    {"select-all", "win.select_all", N_("Select all"), "<Control>a", NULL, false},
    {"deselect-all", "win.deselect_all", N_("Deselect all"), "", NULL, false},
    {"invert-selection", "win.invert_selection", N_("Invert selection"), "", NULL, false},
    {"export", "win.export", N_("Export results"), "<Control>s", NULL, false},
    {"filters", "win.show_filter", N_("Show filters"), "", NULL, false},
    {"preview-pane", "win.show_preview_pane", N_("Show preview"), "<Alt>p", NULL, false},
    {"status-bar", "win.show_statusbar", N_("Show status bar"), "", NULL, false},
    {"extra-large-thumbnails", "win.thumbnail_size(256)", N_("Extra large thumbnails"), "<Shift><Control>1", NULL, false},
    {"large-thumbnails", "win.thumbnail_size(128)", N_("Large thumbnails"), "<Shift><Control>2", NULL, false},
    {"medium-thumbnails", "win.thumbnail_size(64)", N_("Medium thumbnails"), "<Shift><Control>3", NULL, false},
    {"details", "win.thumbnail_size(0)", N_("Details"), "<Shift><Control>6", NULL, false},
    {"increase-thumbnails", "win.change_thumbnail_size(1)", N_("Increase thumbnail size"), "<Control><Alt>plus", "<Control><Alt>equal <Control><Alt>KP_Add", false},
    {"decrease-thumbnails", "win.change_thumbnail_size(-1)", N_("Decrease thumbnail size"), "<Control><Alt>minus", "<Control><Alt>KP_Subtract", false},
    {"window-small", "win.window_size(uint32 0)", N_("Small window"), "<Alt>1", NULL, false},
    {"window-medium", "win.window_size(uint32 1)", N_("Medium window"), "<Alt>2", NULL, false},
    {"window-large", "win.window_size(uint32 2)", N_("Large window"), "<Alt>3", NULL, false},
    {"window-auto-fit", "win.window_size(uint32 3)", N_("Fit the window to the results"), "<Alt>4", NULL, false},
    {"zoom-in", "win.zoom(1)", N_("Zoom in"), "<Control>plus", "<Control>equal", false},
    {"zoom-out", "win.zoom(-1)", N_("Zoom out"), "<Control>minus", "<Control>KP_Subtract", false},
    {"zoom-reset", "win.zoom(0)", N_("Reset zoom"), "<Control>0", "<Control>KP_0", false},
    {"sort-name", "win.sort_by('name')", N_("Sort by name"), "<Control>1", NULL, false},
    {"sort-path", "win.sort_by('path')", N_("Sort by path"), "<Control>2", NULL, false},
    {"sort-size", "win.sort_by('size')", N_("Sort by size"), "<Control>3", NULL, false},
    {"sort-extension", "win.sort_by('extension')", N_("Sort by extension"), "<Control>4", NULL, false},
    {"sort-type", "win.sort_by('type')", N_("Sort by type"), "<Control>5", NULL, false},
    {"sort-modified", "win.sort_by('modified')", N_("Sort by date modified"), "<Control>6", NULL, false},
    {"sort-created", "win.sort_by('created')", N_("Sort by date created"), "<Control>7", NULL, false},
    {"sort-permissions", "win.sort_by('permissions')", N_("Sort by permissions"), "<Control>8", NULL, false},
    {"sort-accessed", "win.sort_by('accessed')", N_("Sort by date accessed"), "", NULL, false},
    {"sort-owner", "win.sort_by('owner')", N_("Sort by owner"), "", NULL, false},
    {"sort-runs", "win.sort_by('runs')", N_("Sort by run count"), "", NULL, false},
    {"sort-last-run", "win.sort_by('last-run')", N_("Sort by date run"), "", NULL, false},
    {"fit-columns", "win.size_columns_to_fit", N_("Size all columns to fit"), "<Control>KP_Add", NULL, false},
    {"refresh", "win.refresh", N_("Refresh"), "F5", NULL, false},
    {"fullscreen", "win.fullscreen", N_("Fullscreen"), "F11", NULL, false},
    {"on-top", "win.toggle_on_top", N_("Always on top"), "<Control>t", NULL, false},
    {"update-database", "app.update_database", N_("Update database"), "<Shift><Control>r", NULL, false},
    {"preferences", "app.preferences(uint32 0)", N_("Options"), "<Control>p", NULL, false},
    {"help", "app.help", N_("Help"), "F1", NULL, false},
    {"about", "app.about", N_("About LSearch"), "<Control>F1", NULL, false},
};
// clang-format on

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

static char *
normalize_accel(const char *accel) {
    // The modifiers can have any order
    bool control = false, shift = false, alt = false;
    GString *other = g_string_new(NULL);
    while (*accel == '<') {
        const char *end = strchr(accel, '>');
        if (!end) {
            break;
        }
        g_autofree char *modifier = g_ascii_strdown(accel + 1, end - accel - 1);
        if (g_str_equal(modifier, "control") || g_str_equal(modifier, "primary") || g_str_equal(modifier, "ctrl")) {
            control = true;
        }
        else if (g_str_equal(modifier, "shift")) {
            shift = true;
        }
        else if (g_str_equal(modifier, "alt") || g_str_equal(modifier, "mod1")) {
            alt = true;
        }
        else {
            g_string_append_printf(other, "<%s>", modifier);
        }
        accel = end + 1;
    }
    g_autofree char *key = g_ascii_strdown(accel, -1);
    g_string_append_printf(other, "%s%s%s%s", control ? "<c>" : "", shift ? "<s>" : "", alt ? "<a>" : "", key);
    return g_string_free(other, FALSE);
}

bool
fsearch_shortcuts_is_same_accel(const char *a, const char *b) {
    g_autofree char *normalized_a = normalize_accel(a ? a : "");
    g_autofree char *normalized_b = normalize_accel(b ? b : "");
    return *normalized_a && g_str_equal(normalized_a, normalized_b);
}

// Whether the user has given this key to another action or to a command
static bool
is_used_by_user(FsearchShortcuts *self, const char *accel) {
    GHashTableIter iter;
    gpointer user_accel = NULL;
    g_hash_table_iter_init(&iter, self->accels);
    while (g_hash_table_iter_next(&iter, NULL, &user_accel)) {
        if (fsearch_shortcuts_is_same_accel(user_accel, accel)) {
            return true;
        }
    }
    for (uint32_t i = 0; i < self->commands->len; ++i) {
        const FsearchCommand *command = g_ptr_array_index(self->commands, i);
        if (fsearch_shortcuts_is_same_accel(command->accel, accel)) {
            return true;
        }
    }
    return false;
}

// A new version can bring new defaults, but what the user has chosen stays
static void
remove_used_defaults(FsearchShortcuts *self) {
    for (uint32_t i = 0; i < G_N_ELEMENTS(SHORTCUTS); ++i) {
        const FsearchShortcut *shortcut = &SHORTCUTS[i];
        if (!g_hash_table_contains(self->accels, shortcut) && is_used_by_user(self, shortcut->default_accel)) {
            fsearch_shortcuts_set_accel(self, shortcut, "");
        }
    }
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
    remove_used_defaults(self);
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

GStrv
fsearch_shortcuts_get_all_accels(FsearchShortcuts *self, const FsearchShortcut *shortcut) {
    g_return_val_if_fail(self, NULL);
    g_return_val_if_fail(shortcut, NULL);

    GPtrArray *accels = g_ptr_array_new();
    const char *accel = fsearch_shortcuts_get_accel(self, shortcut);
    if (*accel) {
        g_ptr_array_add(accels, g_strdup(accel));
    }
    if (shortcut->other_accels && !g_hash_table_contains(self->accels, shortcut)) {
        g_auto(GStrv) others = g_strsplit(shortcut->other_accels, " ", -1);
        for (uint32_t i = 0; others[i]; ++i) {
            if (!is_used_by_user(self, others[i])) {
                g_ptr_array_add(accels, g_strdup(others[i]));
            }
        }
    }
    g_ptr_array_add(accels, NULL);
    return (GStrv)g_ptr_array_free(accels, FALSE);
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
