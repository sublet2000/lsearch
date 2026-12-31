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

#include "fsearch_database_entry.h"
#include "fsearch_file_list.h"

#include <glib/gstdio.h>

typedef struct {
    char *dir;
    char *list;
    DynamicArray *folders;
    DynamicArray *files;
} Fixture;

static const FsearchDatabaseIndexPropertyFlags flags = DATABASE_INDEX_PROPERTY_FLAG_SIZE
                                                     | DATABASE_INDEX_PROPERTY_FLAG_MODIFICATION_TIME
                                                     | DATABASE_INDEX_PROPERTY_FLAG_CREATION_TIME;

static void
fixture_clear(Fixture *f) {
    for (uint32_t i = 0; i < darray_get_num_items(f->files); ++i) {
        db_entry_free_no_unparent(darray_get_item(f->files, i));
    }
    for (uint32_t i = 0; i < darray_get_num_items(f->folders); ++i) {
        db_entry_free_no_unparent(darray_get_item(f->folders, i));
    }
    g_clear_pointer(&f->files, darray_unref);
    g_clear_pointer(&f->folders, darray_unref);
}

static void
set_up(Fixture *f, gconstpointer data) {
    f->dir = g_dir_make_tmp("lsearch-test-XXXXXX", NULL);
    f->list = g_build_filename(f->dir, "Disk 1.efu", NULL);
    f->folders = darray_new(1);
    f->files = darray_new(1);
}

static void
tear_down(Fixture *f, gconstpointer data) {
    fixture_clear(f);
    g_unlink(f->list);
    g_rmdir(f->dir);
    g_free(f->list);
    g_free(f->dir);
}

static bool
load(Fixture *f, const char *contents, gssize len) {
    fixture_clear(f);
    f->folders = darray_new(1);
    f->files = darray_new(1);
    g_assert_true(g_file_set_contents(f->list, contents, len, NULL));
    g_autoptr(GError) error = NULL;
    const bool res = fsearch_file_list_load(f->list, f->folders, f->files, flags, NULL, &error);
    g_assert_true(res == (error == NULL));
    return res;
}

// `paths`: one per line, without the root of the list
static void
assert_paths(DynamicArray *entries, uint32_t start, const char *paths) {
    g_autoptr(GString) actual = g_string_new(NULL);
    for (uint32_t i = start; i < darray_get_num_items(entries); ++i) {
        FsearchDatabaseEntry *entry = darray_get_item(entries, i);
        g_assert_nonnull(db_entry_get_file_list(entry));
        db_entry_append_full_path(entry, actual);
        g_string_append_c(actual, '\n');
    }
    g_assert_cmpstr(actual->str, ==, paths);
}

static void
test_everything(Fixture *f, gconstpointer data) {
    // As written by Everything
    g_assert_true(load(f,
                       "\xEF\xBB\xBF"
                       "Filename,Size,Date Modified,Date Created,Attributes\r\n"
                       "\"C:\\Music\\Live\\b \"\"two\"\", x.mp3\",2000,126287030460000000,125911584000000000,32\r\n"
                       "\"C:\\Music\\a.mp3\",1000,,,32\r\n"
                       "\"C:\\Music\\Empty\",,126287030460000000,,16\r\n",
                       -1));
    assert_paths(f->folders, 1, "C:/Music\nC:/Music/Live\nC:/Music/Empty\n");
    assert_paths(f->files, 0, "C:/Music/Live/b \"two\", x.mp3\nC:/Music/a.mp3\n");

    FsearchDatabaseEntry *root = darray_get_item(f->folders, 0);
    g_assert_null(db_entry_get_parent(root));
    g_assert_cmpstr(db_entry_get_name_raw(root), ==, f->list);
    g_assert_cmpint(db_entry_get_size(root), ==, 3000);
    g_autoptr(GString) root_path = db_entry_get_path_full(root);
    g_assert_cmpstr(root_path->str, ==, f->list);

    FsearchDatabaseEntry *top = darray_get_item(f->folders, 1);
    g_autoptr(GString) top_path = db_entry_get_path(top);
    g_assert_cmpstr(top_path->str, ==, "");

    FsearchDatabaseEntry *file = darray_get_item(f->files, 0);
    g_assert_cmpstr(db_entry_get_name_raw(file), ==, "b \"two\", x.mp3");
    g_assert_cmpint(db_entry_get_size(file), ==, 2000);
    // 2001-03-10 09:44:06 and 2000-01-01 00:00:00 UTC
    g_assert_cmpint(db_entry_get_mtime(file), ==, 984229446);
    int64_t creation_time = 0;
    db_entry_get_number(file, DATABASE_INDEX_PROPERTY_CREATION_TIME, &creation_time);
    g_assert_cmpint(creation_time, ==, 946684800);
    g_assert_cmpint(db_entry_get_mtime(darray_get_item(f->files, 1)), ==, 0);
    g_autoptr(GString) path = db_entry_get_path(file);
    g_assert_cmpstr(path->str, ==, "C:/Music/Live");
}

static void
test_paths(Fixture *f, gconstpointer data) {
    // Other columns, order and line ends. The folder comes after its content, and one row is there twice.
    g_assert_true(load(f,
                       "Attributes,Rating,Filename\n"
                       "0,5,/mnt/usb/sub/x\n"
                       "16,,/mnt/usb/sub/\n"
                       "0,,/mnt/usb//sub/x\n"
                       "0,,\"/mnt/usb/line\nbreak\"\n"
                       "\n"
                       "D,,/mnt/usb/letters",
                       -1));
    assert_paths(f->folders, 1, "/mnt/usb\n/mnt/usb/sub\n/mnt/usb/letters\n");
    assert_paths(f->files, 0, "/mnt/usb/line\nbreak\n/mnt/usb/sub/x\n");
    g_assert_cmpuint(db_entry_folder_get_num_files(darray_get_item(f->folders, 2)), ==, 1);

    // Nothing in common
    g_assert_true(load(f, "Filename\nC:\\a\nD:\\b\\c\n\\\\server\\share\\d\n/e\n", -1));
    assert_paths(f->folders, 1, "C:\nD:\nD:/b\n//server\n//server/share\n/\n");
    g_assert_cmpuint(darray_get_num_items(f->files), ==, 4);

    g_assert_true(load(f, "Filename\n/a\n/b/c\n", -1));
    assert_paths(f->folders, 1, "/\n/b\n");

    // Next to the list
    g_assert_true(load(f, "Filename\nsub/x\n", -1));
    g_autofree char *expected = g_strdup_printf("%s/sub/x\n", f->dir);
    assert_paths(f->files, 0, expected);
}

static void
test_damaged(Fixture *f, gconstpointer data) {
    g_assert_false(load(f, "", 0));
    g_assert_false(load(f, "just text\n", -1));
    g_assert_false(load(f, "\0\0\0\0", 4));
    g_assert_true(load(f, "Filename,Size,Date Modified\n", -1));
    g_assert_cmpuint(darray_get_num_items(f->folders), ==, 1);

    // The numbers are nonsense, the quote isn't closed, a path is too long
    g_autofree char *long_name = g_strnfill(100000, 'x');
    g_autofree char *contents = g_strconcat("Filename,Size,Date Modified\n/", long_name, ",1,1\n",
                                            "/a/b,-5,99999999999999999999999\n/a/c,x,y\n\"/a/d,1,1\n", NULL);
    g_assert_true(load(f, contents, -1));
    g_assert_cmpuint(darray_get_num_items(f->files), ==, 3);
    for (uint32_t i = 0; i < 3; ++i) {
        g_assert_cmpint(db_entry_get_size(darray_get_item(f->files, i)), ==, 0);
        g_assert_cmpint(db_entry_get_mtime(darray_get_item(f->files, i)), ==, 0);
    }

    fixture_clear(f);
    f->folders = darray_new(1);
    f->files = darray_new(1);
    g_autoptr(GCancellable) cancellable = g_cancellable_new();
    g_cancellable_cancel(cancellable);
    g_autoptr(GError) error = NULL;
    g_assert_false(fsearch_file_list_load(f->list, f->folders, f->files, flags, cancellable, &error));
    g_assert_error(error, G_IO_ERROR, G_IO_ERROR_CANCELLED);
    g_assert_cmpuint(darray_get_num_items(f->folders), ==, 0);
}

static void
test_create(Fixture *f, gconstpointer data) {
    g_autofree char *folder = g_build_filename(f->dir, "disk", NULL);
    g_autofree char *sub = g_build_filename(folder, "sub", NULL);
    g_autofree char *file = g_build_filename(sub, ".a \"b\",\n\xff", NULL);
    g_assert_cmpint(g_mkdir_with_parents(sub, 0755), ==, 0);
    g_assert_true(g_file_set_contents(file, "12345", 5, NULL));

    g_autoptr(GFile) list_file = g_file_new_for_path(f->list);
    g_autoptr(GError) error = NULL;
    g_assert_true(fsearch_file_list_create(folder, list_file, NULL, &error));
    g_assert_no_error(error);
    GStatBuf st;
    g_assert_cmpint(g_stat(file, &st), ==, 0);
    g_unlink(file);
    g_rmdir(sub);
    g_rmdir(folder);

    // The disk is gone, the list isn't
    g_assert_true(fsearch_file_list_load(f->list, f->folders, f->files, flags, NULL, &error));
    g_autofree char *folder_paths = g_strdup_printf("%s\n%s\n", folder, sub);
    assert_paths(f->folders, 1, folder_paths);
    g_autofree char *file_paths = g_strdup_printf("%s\n", file);
    assert_paths(f->files, 0, file_paths);
    FsearchDatabaseEntry *entry = darray_get_item(f->files, 0);
    g_assert_cmpint(db_entry_get_size(entry), ==, 5);
    g_assert_cmpint(db_entry_get_mtime(entry), ==, st.st_mtime);

    // An existing list stays if the folder is missing
    g_test_expect_message("fsearch-database-scan", G_LOG_LEVEL_WARNING, "*doesn't exist*");
    g_assert_false(fsearch_file_list_create(folder, list_file, NULL, &error));
    g_test_assert_expected_messages();
    g_assert_nonnull(error);
    g_assert_true(g_file_test(f->list, G_FILE_TEST_EXISTS));
}

static void
test_names(void) {
    g_assert_true(fsearch_file_list_is_file_list("/a/b.efu"));
    g_assert_true(fsearch_file_list_is_file_list("/a/b.EFU"));
    g_assert_false(fsearch_file_list_is_file_list("/a/.efu"));
    g_assert_false(fsearch_file_list_is_file_list("/a.efu/b"));
    g_assert_false(fsearch_file_list_is_file_list("efu"));
    g_assert_false(fsearch_file_list_is_file_list(NULL));
}

int
main(int argc, char *argv[]) {
    g_test_init(&argc, &argv, NULL);
    g_test_add_func("/FSearch/file_list/names", test_names);
    g_test_add("/FSearch/file_list/everything", Fixture, NULL, set_up, test_everything, tear_down);
    g_test_add("/FSearch/file_list/paths", Fixture, NULL, set_up, test_paths, tear_down);
    g_test_add("/FSearch/file_list/damaged", Fixture, NULL, set_up, test_damaged, tear_down);
    g_test_add("/FSearch/file_list/create", Fixture, NULL, set_up, test_create, tear_down);
    return g_test_run();
}
