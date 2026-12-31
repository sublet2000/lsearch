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

#include "fsearch_history.h"

#include <glib/gstdio.h>

typedef struct {
    char *dir;
    char *path;
} Fixture;

static void
set_up(Fixture *f, gconstpointer user_data) {
    f->dir = g_dir_make_tmp("lsearch-test-history-XXXXXX", NULL);
    g_assert_nonnull(f->dir);
    // The folder is created when something is saved
    f->path = g_build_filename(f->dir, "state", "history", NULL);
}

static void
tear_down(Fixture *f, gconstpointer user_data) {
    g_autofree char *state_dir = g_path_get_dirname(f->path);
    g_remove(f->path);
    g_rmdir(state_dir);
    g_assert_cmpint(g_rmdir(f->dir), ==, 0);
    g_free(f->path);
    g_free(f->dir);
}

static void
add(FsearchHistory *history, const char *text, int64_t time) {
    g_autoptr(GPtrArray) texts = g_ptr_array_new();
    g_ptr_array_add(texts, (gpointer)text);
    fsearch_history_add(history, texts, time);
}

// `expected`: count@time=text, separated by |
static void
assert_items(FsearchHistory *history, const char *expected) {
    g_autoptr(GPtrArray) items = fsearch_history_get_items(history);
    g_autoptr(GString) actual = g_string_new(NULL);
    for (uint32_t i = 0; i < items->len; ++i) {
        const FsearchHistoryItem *item = g_ptr_array_index(items, i);
        g_string_append_printf(actual,
                               "%s%u@%" G_GINT64_FORMAT "=%s",
                               i > 0 ? "|" : "",
                               item->count,
                               (gint64)item->last_time,
                               item->text);
    }
    g_assert_cmpstr(actual->str, ==, expected);
}

static void
test_add(Fixture *f, gconstpointer user_data) {
    {
        g_autoptr(FsearchHistory) history = fsearch_history_new(f->path, 10);
        assert_items(history, "");
        add(history, "a", 5);
        add(history, "b", 6);
        assert_items(history, "1@6=b|1@5=a");
        add(history, "a", 7);
        add(history, "", 8);
        assert_items(history, "2@7=a|1@6=b");
    }
    GStatBuf info = {};
    g_assert_cmpint(g_stat(f->path, &info), ==, 0);
    g_assert_cmpint(info.st_mode & 0777, ==, 0600);

    g_autoptr(FsearchHistory) loaded = fsearch_history_new(f->path, 10);
    assert_items(loaded, "2@7=a|1@6=b");
}

static void
test_limit(Fixture *f, gconstpointer user_data) {
    g_autoptr(FsearchHistory) history = fsearch_history_new(f->path, 2);
    add(history, "a", 1);
    add(history, "b", 2);
    add(history, "a", 3);
    add(history, "c", 4);
    assert_items(history, "1@4=c|2@3=a");
}

static void
test_any_bytes(Fixture *f, gconstpointer user_data) {
    const char *text = "/tmp/line\nbreak \\ \"q\" \xff \xc3\xbc ";
    {
        g_autoptr(FsearchHistory) history = fsearch_history_new(f->path, 10);
        add(history, text, 1);
    }
    g_autoptr(FsearchHistory) loaded = fsearch_history_new(f->path, 10);
    g_autoptr(GPtrArray) items = fsearch_history_get_items(loaded);
    g_assert_cmpuint(items->len, ==, 1);
    g_assert_cmpstr(((FsearchHistoryItem *)g_ptr_array_index(items, 0))->text, ==, text);
}

static void
test_remove(Fixture *f, gconstpointer user_data) {
    g_autoptr(FsearchHistory) history = fsearch_history_new(f->path, 10);
    add(history, "a", 1);
    add(history, "b", 2);
    fsearch_history_remove(history, "a");
    fsearch_history_remove(history, "missing");
    assert_items(history, "1@2=b");
    fsearch_history_clear(history);
    assert_items(history, "");
    g_assert_false(g_file_test(f->path, G_FILE_TEST_EXISTS));
}

static void
test_broken_lines(Fixture *f, gconstpointer user_data) {
    g_autofree char *state_dir = g_path_get_dirname(f->path);
    g_assert_cmpint(g_mkdir(state_dir, 0700), ==, 0);
    g_assert_true(g_file_set_contents(f->path, "\nnonsense\n3\n3 4\n3 4 \n0 4 never\n2 9 fine\n1 x y\n1 3 last", -1, NULL));
    g_autoptr(FsearchHistory) history = fsearch_history_new(f->path, 10);
    assert_items(history, "2@9=fine|1@3=last");
}

int
main(int argc, char **argv) {
    g_test_init(&argc, &argv, NULL);
    g_test_add("/FSearch/history/add", Fixture, NULL, set_up, test_add, tear_down);
    g_test_add("/FSearch/history/limit", Fixture, NULL, set_up, test_limit, tear_down);
    g_test_add("/FSearch/history/any_bytes", Fixture, NULL, set_up, test_any_bytes, tear_down);
    g_test_add("/FSearch/history/remove", Fixture, NULL, set_up, test_remove, tear_down);
    g_test_add("/FSearch/history/broken_lines", Fixture, NULL, set_up, test_broken_lines, tear_down);
    return g_test_run();
}
