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

#include "fsearch_rename.h"

#include <gio/gio.h>
#include <glib/gstdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

typedef struct {
    char *dir;
} Fixture;

static char *
get_path(Fixture *f, const char *name) {
    return g_build_filename(f->dir, name, NULL);
}

// Every file contains the name it was created with
static void
create(Fixture *f, const char *name) {
    g_autofree char *path = get_path(f, name);
    g_autofree char *folder = g_path_get_dirname(path);
    g_assert_cmpint(g_mkdir_with_parents(folder, 0700), ==, 0);
    g_assert_true(g_file_set_contents(path, name, -1, NULL));
}

static void
assert_content(Fixture *f, const char *name, const char *expected) {
    g_autofree char *path = get_path(f, name);
    g_autofree char *content = NULL;
    g_file_get_contents(path, &content, NULL, NULL);
    if (g_strcmp0(content, expected) != 0) {
        g_error("%s: expected \"%s\", got \"%s\"", name, expected, content);
    }
}

static uint32_t
count_files(Fixture *f) {
    uint32_t num = 0;
    g_autoptr(GDir) dir = g_dir_open(f->dir, 0, NULL);
    while (g_dir_read_name(dir)) {
        num++;
    }
    return num;
}

static void
set_up(Fixture *f, gconstpointer user_data) {
    f->dir = g_dir_make_tmp("lsearch-test-rename-XXXXXX", NULL);
    g_assert_nonnull(f->dir);
}

static void
remove_recursively(const char *path) {
    if (g_file_test(path, G_FILE_TEST_IS_DIR) && !g_file_test(path, G_FILE_TEST_IS_SYMLINK)) {
        g_autoptr(GDir) dir = g_dir_open(path, 0, NULL);
        const char *name = NULL;
        while ((name = g_dir_read_name(dir))) {
            g_autofree char *child = g_build_filename(path, name, NULL);
            remove_recursively(child);
        }
    }
    g_assert_cmpint(g_remove(path), ==, 0);
}

static void
tear_down(Fixture *f, gconstpointer user_data) {
    remove_recursively(f->dir);
    g_clear_pointer(&f->dir, g_free);
}

// Pairs of old paths (relative to the folder of the test) and new names, ends with NULL
static GPtrArray *
get_items(Fixture *f, const char *first, ...) {
    g_autoptr(GPtrArray) paths = g_ptr_array_new_with_free_func(g_free);
    g_autoptr(GPtrArray) names = g_ptr_array_new();
    va_list args;
    va_start(args, first);
    for (const char *path = first; path; path = va_arg(args, const char *)) {
        g_ptr_array_add(paths, get_path(f, path));
        g_ptr_array_add(names, va_arg(args, char *));
    }
    va_end(args);
    GPtrArray *items = fsearch_rename_items_new(paths);
    for (uint32_t i = 0; i < items->len; ++i) {
        fsearch_rename_item_set_new_name(g_ptr_array_index(items, i), g_ptr_array_index(names, i));
    }
    return items;
}

static FsearchRenameStatus
get_status(GPtrArray *items, uint32_t idx) {
    return ((FsearchRenameItem *)g_ptr_array_index(items, idx))->status;
}

static void
test_simple(Fixture *f, gconstpointer user_data) {
    create(f, "a");
    create(f, "b");
    g_autoptr(GPtrArray) items = get_items(f, "a", "a2", "b", "b", NULL);
    g_assert_cmpint(fsearch_rename_items_check(items), ==, 1);
    g_assert_cmpint(get_status(items, 1), ==, FSEARCH_RENAME_STATUS_UNCHANGED);
    g_assert_true(fsearch_rename_items_run(items));
    assert_content(f, "a2", "a");
    assert_content(f, "b", "b");
    g_assert_cmpuint(count_files(f), ==, 2);
}

static void
test_problems(Fixture *f, gconstpointer user_data) {
    create(f, "a");
    create(f, "b");
    create(f, "other");
    g_autofree char *dangling = get_path(f, "dangling");
    g_assert_cmpint(symlink("nowhere", dangling), ==, 0);
    g_autofree char *hard_link = get_path(f, "hard_link");
    g_autofree char *b = get_path(f, "b");
    g_assert_cmpint(link(b, hard_link), ==, 0);
    g_autofree char *long_name = g_strnfill(256, 'x');
    g_autofree char *longest_name = g_strnfill(255, 'x');

    const struct {
        const char *new_name;
        FsearchRenameStatus status;
    } tests[] = {
        {"a", FSEARCH_RENAME_STATUS_UNCHANGED},
        {"A", FSEARCH_RENAME_STATUS_OK},
        {" ", FSEARCH_RENAME_STATUS_OK},
        {"...", FSEARCH_RENAME_STATUS_OK},
        {longest_name, FSEARCH_RENAME_STATUS_OK},
        {long_name, FSEARCH_RENAME_STATUS_TOO_LONG},
        {"", FSEARCH_RENAME_STATUS_EMPTY},
        {".", FSEARCH_RENAME_STATUS_INVALID},
        {"..", FSEARCH_RENAME_STATUS_INVALID},
        {"../a", FSEARCH_RENAME_STATUS_INVALID},
        {"other", FSEARCH_RENAME_STATUS_EXISTS},
        {"dangling", FSEARCH_RENAME_STATUS_EXISTS},
    };
    for (uint32_t i = 0; i < G_N_ELEMENTS(tests); ++i) {
        g_test_message("new name: %s", tests[i].new_name);
        g_autoptr(GPtrArray) items = get_items(f, "a", tests[i].new_name, NULL);
        const int32_t num = fsearch_rename_items_check(items);
        g_assert_cmpint(get_status(items, 0), ==, tests[i].status);
        g_assert_cmpint(num,
                        ==,
                        tests[i].status == FSEARCH_RENAME_STATUS_OK          ? 1
                        : tests[i].status == FSEARCH_RENAME_STATUS_UNCHANGED ? 0
                                                                             : -1);
        if (num < 0) {
            g_assert_false(fsearch_rename_items_run(items));
            assert_content(f, "a", "a");
        }
    }

    // Two links to the same file are still two files
    g_autoptr(GPtrArray) links = get_items(f, "b", "hard_link", NULL);
    g_assert_cmpint(fsearch_rename_items_check(links), ==, -1);
    g_assert_cmpint(get_status(links, 0), ==, FSEARCH_RENAME_STATUS_EXISTS);

    g_autoptr(GPtrArray) duplicates = get_items(f, "a", "c", "b", "c", NULL);
    g_assert_cmpint(fsearch_rename_items_check(duplicates), ==, -1);
    g_assert_cmpint(get_status(duplicates, 0), ==, FSEARCH_RENAME_STATUS_DUPLICATE);
    g_assert_cmpint(get_status(duplicates, 1), ==, FSEARCH_RENAME_STATUS_DUPLICATE);

    // Even if one of them has had the name before
    g_autoptr(GPtrArray) taken = get_items(f, "a", "a", "b", "a", NULL);
    g_assert_cmpint(fsearch_rename_items_check(taken), ==, -1);
    g_assert_cmpint(get_status(taken, 1), ==, FSEARCH_RENAME_STATUS_DUPLICATE);

    g_autoptr(GPtrArray) missing = get_items(f, "missing", "c", "a", "d", NULL);
    g_assert_cmpint(fsearch_rename_items_check(missing), ==, -1);
    g_assert_cmpint(get_status(missing, 0), ==, FSEARCH_RENAME_STATUS_MISSING);
    g_assert_false(fsearch_rename_items_run(missing));

    assert_content(f, "a", "a");
    assert_content(f, "b", "b");
    assert_content(f, "other", "other");
    g_assert_cmpuint(count_files(f), ==, 5);
}

static void
test_each_other(Fixture *f, gconstpointer user_data) {
    for (uint32_t i = 1; i <= 9; ++i) {
        g_autofree char *name = g_strdup_printf("%u", i);
        create(f, name);
    }
    g_autoptr(GPtrArray) items = get_items(f,
                                           // a chain
                                           "1", "2", "2", "3", "3", "10",
                                           // a swap
                                           "4", "5", "5", "4",
                                           // a circle
                                           "6", "7", "7", "8", "8", "6", NULL);
    g_assert_cmpint(fsearch_rename_items_check(items), ==, 8);
    g_assert_true(fsearch_rename_items_run(items));
    assert_content(f, "2", "1");
    assert_content(f, "3", "2");
    assert_content(f, "10", "3");
    assert_content(f, "4", "5");
    assert_content(f, "5", "4");
    assert_content(f, "7", "6");
    assert_content(f, "8", "7");
    assert_content(f, "6", "8");
    assert_content(f, "9", "9");
    g_assert_cmpuint(count_files(f), ==, 9);
}

static void
test_folders(Fixture *f, gconstpointer user_data) {
    create(f, "x/y/file");
    create(f, "x/file");
    g_autoptr(GPtrArray) items =
        get_items(f, "x", "x2", "x/y", "y2", "x/y/file", "file2", "x/file", "file", NULL);
    g_assert_cmpint(fsearch_rename_items_check(items), ==, 3);
    g_assert_true(fsearch_rename_items_run(items));
    assert_content(f, "x2/y2/file2", "x/y/file");
    assert_content(f, "x2/file", "x/file");
}

static void
test_errors(Fixture *f, gconstpointer user_data) {
    if (getuid() == 0) {
        g_test_skip("root can write everywhere");
        return;
    }
    create(f, "locked/a");
    create(f, "locked/b");
    create(f, "c");
    g_autofree char *locked = get_path(f, "locked");
    g_assert_cmpint(g_chmod(locked, 0500), ==, 0);
    g_autoptr(GPtrArray) items = get_items(f, "locked/a", "b", "locked/b", "a", "c", "d", NULL);
    g_assert_false(fsearch_rename_items_run(items));
    g_assert_cmpint(g_chmod(locked, 0700), ==, 0);
    assert_content(f, "locked/a", "locked/a");
    assert_content(f, "locked/b", "locked/b");
    assert_content(f, "d", "c");
    g_assert_nonnull(((FsearchRenameItem *)g_ptr_array_index(items, 0))->error);
    g_assert_nonnull(((FsearchRenameItem *)g_ptr_array_index(items, 1))->error);
    g_assert_null(((FsearchRenameItem *)g_ptr_array_index(items, 2))->error);
}

static void
test_replace(Fixture *f, gconstpointer user_data) {
    create(f, "folder.d/x");
    const struct {
        const char *old_name;
        const char *new_name;
        FsearchRenameReplaceOptions options;
    } tests[] = {
        {"IMG_1.jpg", "Holiday 1.jpg", {.find = "img_", .replace = "Holiday "}},
        {"IMG_1.jpg", "IMG_1.jpg", {.find = "img_", .replace = "Holiday ", .match_case = true}},
        {"a.b.a", "x.b.x", {.find = "a", .replace = "x"}},
        {"a.b.a", "x.b.a", {.find = "a", .replace = "x", .keep_extension = true}},
        {"a.b", "ab", {.find = ".", .replace = ""}},
        {"a.b", "", {.find = ".", .replace = "", .regex = true}},
        {"a.b", "\\0.b", {.find = "a", .replace = "\\0"}},
        {"Song - Band.ogg", "Band - Song.ogg",
         {.find = "^(.*) - (.*)$", .replace = "\\2 - \\1", .regex = true, .keep_extension = true}},
        {".hidden", ".shown", {.find = "hidden", .replace = "shown", .keep_extension = true}},
        // Folders have no extension
        {"folder.d", "folder.x", {.find = "d$", .replace = "x", .regex = true, .keep_extension = true}},
        {"Ärger", "ärger", {.find = "Ä", .replace = "ä"}},
        {"a\nb", "a b", {.find = "␤", .replace = " "}},
        {"a\nb", "c\nb", {.find = "a", .replace = "c"}},
        {"a", "a", {.find = "", .replace = "c"}},
        // Not UTF-8, and nothing to replace
        {"\xff", "\xff", {.find = "a", .replace = "b"}},
    };
    for (uint32_t i = 0; i < G_N_ELEMENTS(tests); ++i) {
        g_autoptr(GPtrArray) items = get_items(f, tests[i].old_name, "something else", NULL);
        g_autoptr(GError) error = NULL;
        g_assert_true(fsearch_rename_items_replace(items, &tests[i].options, &error));
        g_assert_no_error(error);
        g_assert_cmpstr(((FsearchRenameItem *)g_ptr_array_index(items, 0))->new_name, ==, tests[i].new_name);
    }

    g_autoptr(GPtrArray) items = get_items(f, "a", "b", NULL);
    g_autoptr(GError) error = NULL;
    const FsearchRenameReplaceOptions invalid = {.find = "(", .replace = "", .regex = true};
    g_assert_false(fsearch_rename_items_replace(items, &invalid, &error));
    g_assert_nonnull(error);
}

int
main(int argc, char *argv[]) {
    g_test_init(&argc, &argv, NULL);
    g_test_add("/FSearch/rename/simple", Fixture, NULL, set_up, test_simple, tear_down);
    g_test_add("/FSearch/rename/problems", Fixture, NULL, set_up, test_problems, tear_down);
    g_test_add("/FSearch/rename/each_other", Fixture, NULL, set_up, test_each_other, tear_down);
    g_test_add("/FSearch/rename/folders", Fixture, NULL, set_up, test_folders, tear_down);
    g_test_add("/FSearch/rename/errors", Fixture, NULL, set_up, test_errors, tear_down);
    g_test_add("/FSearch/rename/replace", Fixture, NULL, set_up, test_replace, tear_down);
    return g_test_run();
}
