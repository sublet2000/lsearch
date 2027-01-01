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

#include "fsearch_shortcuts.h"

#include <glib/gstdio.h>

static const FsearchShortcut *
get_shortcut(const char *id) {
    uint32_t num_shortcuts = 0;
    const FsearchShortcut *shortcuts = fsearch_shortcuts_get_all(&num_shortcuts);
    for (uint32_t i = 0; i < num_shortcuts; ++i) {
        if (g_strcmp0(shortcuts[i].id, id) == 0) {
            return &shortcuts[i];
        }
    }
    g_error("No shortcut %s", id);
}

static void
test_defaults(void) {
    uint32_t num_shortcuts = 0;
    const FsearchShortcut *shortcuts = fsearch_shortcuts_get_all(&num_shortcuts);
    g_autoptr(GHashTable) ids = g_hash_table_new(g_str_hash, g_str_equal);
    g_autoptr(GHashTable) accels = g_hash_table_new(g_str_hash, g_str_equal);
    for (uint32_t i = 0; i < num_shortcuts; ++i) {
        g_assert_true(g_hash_table_add(ids, (gpointer)shortcuts[i].id));
        if (*shortcuts[i].default_accel) {
            g_assert_true(g_hash_table_add(accels, (gpointer)shortcuts[i].default_accel));
        }
        if (shortcuts[i].other_accels) {
            g_auto(GStrv) others = g_strsplit(shortcuts[i].other_accels, " ", -1);
            for (uint32_t o = 0; others[o]; ++o) {
                g_assert_true(g_hash_table_add(accels, (gpointer)g_intern_string(others[o])));
            }
        }
    }
}

static void
test_save_and_load(void) {
    g_autofree char *dir = g_dir_make_tmp("lsearch-test-shortcuts-XXXXXX", NULL);
    g_autofree char *path = g_build_filename(dir, "shortcuts.conf", NULL);
    {
        g_autoptr(FsearchShortcuts) shortcuts = fsearch_shortcuts_load(path);
        g_assert_cmpstr(fsearch_shortcuts_get_accel(shortcuts, get_shortcut("rename")), ==, "F2");
        fsearch_shortcuts_set_accel(shortcuts, get_shortcut("rename"), "F6");
        fsearch_shortcuts_set_accel(shortcuts, get_shortcut("export"), "");
        fsearch_shortcuts_set_accel(shortcuts, get_shortcut("history"), "F7");
        fsearch_shortcuts_set_accel(shortcuts, get_shortcut("history"), NULL);
        g_ptr_array_add(shortcuts->commands, fsearch_command_new("Edit", "vim \"{file}\"", "F4"));
        g_ptr_array_add(shortcuts->commands, fsearch_command_new("Zip", "zip a.zip", NULL));
        g_autoptr(FsearchShortcuts) copy = fsearch_shortcuts_copy(shortcuts);
        g_autoptr(GError) error = NULL;
        g_assert_true(fsearch_shortcuts_save(copy, path, &error));
        g_assert_no_error(error);
    }
    g_autoptr(FsearchShortcuts) shortcuts = fsearch_shortcuts_load(path);
    g_assert_cmpstr(fsearch_shortcuts_get_accel(shortcuts, get_shortcut("rename")), ==, "F6");
    g_assert_cmpstr(fsearch_shortcuts_get_accel(shortcuts, get_shortcut("export")), ==, "");
    g_assert_cmpstr(fsearch_shortcuts_get_accel(shortcuts, get_shortcut("history")), ==, "<Control>h");
    // Those with the default can follow it in a newer version
    g_assert_cmpuint(g_hash_table_size(shortcuts->accels), ==, 2);
    g_assert_cmpuint(shortcuts->commands->len, ==, 2);
    const FsearchCommand *command = g_ptr_array_index(shortcuts->commands, 0);
    g_assert_cmpstr(command->name, ==, "Edit");
    g_assert_cmpstr(command->command, ==, "vim \"{file}\"");
    g_assert_cmpstr(command->accel, ==, "F4");

    g_remove(path);
    g_rmdir(dir);
}

static void
test_user_wins(void) {
    g_assert_true(fsearch_shortcuts_is_same_accel("<Primary><Shift>A", "<Shift><Control>a"));
    g_assert_false(fsearch_shortcuts_is_same_accel("<Control>a", "<Alt>a"));
    g_assert_false(fsearch_shortcuts_is_same_accel("", ""));

    g_autofree char *dir = g_dir_make_tmp("lsearch-test-shortcuts-XXXXXX", NULL);
    g_autofree char *path = g_build_filename(dir, "shortcuts.conf", NULL);
    g_assert_true(g_file_set_contents(path,
                                      "[Shortcuts]\nrename=<Primary>1\n"
                                      "[Command 1]\nName=a\nCommand=b\nShortcut=F3\n",
                                      -1,
                                      NULL));
    g_autoptr(FsearchShortcuts) shortcuts = fsearch_shortcuts_load(path);
    g_assert_cmpstr(fsearch_shortcuts_get_accel(shortcuts, get_shortcut("rename")), ==, "<Primary>1");
    g_assert_cmpstr(fsearch_shortcuts_get_accel(shortcuts, get_shortcut("sort-name")), ==, "");
    g_auto(GStrv) focus = fsearch_shortcuts_get_all_accels(shortcuts, get_shortcut("focus-search"));
    g_autofree char *focus_text = g_strjoinv(" ", focus);
    g_assert_cmpstr(focus_text, ==, "<Control>f <Alt>d");

    fsearch_shortcuts_set_accel(shortcuts, get_shortcut("focus-search"), "F7");
    g_auto(GStrv) changed = fsearch_shortcuts_get_all_accels(shortcuts, get_shortcut("focus-search"));
    g_assert_cmpuint(g_strv_length(changed), ==, 1);

    g_remove(path);
    g_rmdir(dir);
}

// `expected`: arguments separated by |, commands by newlines
static void
assert_command(const char *command, const char *expected) {
    g_autoptr(GPtrArray) paths = g_ptr_array_new();
    g_ptr_array_add(paths, "/a/x y");
    g_ptr_array_add(paths, "/b/'{name}\"$(z)");
    g_autoptr(GError) error = NULL;
    g_autoptr(GPtrArray) commands = fsearch_command_build(command, paths, &error);
    g_assert_no_error(error);
    g_autoptr(GString) actual = g_string_new(NULL);
    for (uint32_t i = 0; i < commands->len; ++i) {
        g_autofree char *line = g_strjoinv("|", g_ptr_array_index(commands, i));
        g_string_append_printf(actual, "%s\n", line);
    }
    g_assert_cmpstr(actual->str, ==, expected);
}

static void
test_commands(void) {
    assert_command("edit", "edit|/a/x y|/b/'{name}\"$(z)\n");
    assert_command("zip -r 'new file.zip' {files} -q", "zip|-r|new file.zip|/a/x y|/b/'{name}\"$(z)|-q\n");
    assert_command("cp {file} \"{folder}/copy of {name}\"",
                   "cp|/a/x y|/a/copy of x y\ncp|/b/'{name}\"$(z)|/b/copy of '{name}\"$(z)\n");
    // Unknown ones and those of a shell are left alone
    assert_command("run {other} $HOME ~ {file}{", "run|{other}|$HOME|~|/a/x y{\nrun|{other}|$HOME|~|/b/'{name}\"$(z){\n");

    g_autoptr(GPtrArray) no_paths = g_ptr_array_new();
    g_autoptr(GPtrArray) nothing = fsearch_command_build("edit", no_paths, NULL);
    g_assert_cmpuint(nothing->len, ==, 0);
    g_autoptr(GError) error = NULL;
    g_assert_null(fsearch_command_build("edit 'x", no_paths, &error));
    g_assert_nonnull(error);
}

int
main(int argc, char **argv) {
    g_test_init(&argc, &argv, NULL);
    g_test_add_func("/FSearch/shortcuts/defaults", test_defaults);
    g_test_add_func("/FSearch/shortcuts/save_and_load", test_save_and_load);
    g_test_add_func("/FSearch/shortcuts/user_wins", test_user_wins);
    g_test_add_func("/FSearch/shortcuts/commands", test_commands);
    return g_test_run();
}
