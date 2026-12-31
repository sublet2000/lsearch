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

#include "fsearch_bookmarks.h"

#include <glib/gstdio.h>
#include <unistd.h>

typedef struct {
    char *dir;
    char *path;
} Fixture;

static void
set_up(Fixture *f, gconstpointer user_data) {
    f->dir = g_dir_make_tmp("lsearch-test-bookmarks-XXXXXX", NULL);
    g_assert_nonnull(f->dir);
    f->path = g_build_filename(f->dir, "bookmarks.conf", NULL);
}

static void
tear_down(Fixture *f, gconstpointer user_data) {
    g_autofree char *broken = g_strconcat(f->path, ".broken", NULL);
    g_remove(f->path);
    g_remove(broken);
    g_assert_cmpint(g_rmdir(f->dir), ==, 0);
    g_free(f->path);
    g_free(f->dir);
}

static void
append(FsearchBookmarks *bookmarks, const char *name) {
    g_autoptr(FsearchBookmark) bookmark = fsearch_bookmark_new(name, name);
    fsearch_bookmarks_append(bookmarks, bookmark);
}

static void
assert_names(FsearchBookmarks *bookmarks, const char *expected) {
    g_autoptr(GString) names = g_string_new(NULL);
    for (uint32_t i = 0; i < fsearch_bookmarks_get_num(bookmarks); ++i) {
        g_string_append(names, fsearch_bookmarks_get(bookmarks, i)->name);
    }
    g_assert_cmpstr(names->str, ==, expected);
}

static void
test_save_and_load(Fixture *f, gconstpointer user_data) {
    {
        g_autoptr(FsearchBookmarks) bookmarks = fsearch_bookmarks_new(f->path);
        g_assert_cmpuint(fsearch_bookmarks_get_num(bookmarks), ==, 0);
        g_assert_null(fsearch_bookmarks_get_start_search(bookmarks));
        g_assert_null(fsearch_bookmarks_get(bookmarks, 0));

        g_autoptr(FsearchBookmark) all = fsearch_bookmark_new(" [Ä] = 1\n;", "  size:>1mb \\ regex:^a;b$ # ");
        all->filter = g_strdup("Pictures; Videos");
        all->has_flags = true;
        // Flags which aren't a choice of the user aren't part of a bookmark
        all->flags = QUERY_FLAG_REGEX | QUERY_FLAG_IGNORE_ACCENTS | QUERY_FLAG_FILES_ONLY;
        all->sort_by = g_strdup("size");
        all->sort_descending = true;
        fsearch_bookmarks_append(bookmarks, all);

        g_autoptr(FsearchBookmark) no_flags = fsearch_bookmark_new("no flags", "");
        no_flags->has_flags = true;
        fsearch_bookmarks_append(bookmarks, no_flags);

        append(bookmarks, "simple");
    }
    g_autoptr(FsearchBookmarks) bookmarks = fsearch_bookmarks_new(f->path);
    g_assert_cmpuint(fsearch_bookmarks_get_num(bookmarks), ==, 3);
    const FsearchBookmark *all = fsearch_bookmarks_get(bookmarks, 0);
    g_assert_cmpstr(all->name, ==, " [Ä] = 1\n;");
    g_assert_cmpstr(all->query, ==, "  size:>1mb \\ regex:^a;b$ # ");
    g_assert_cmpstr(all->filter, ==, "Pictures; Videos");
    g_assert_true(all->has_flags);
    g_assert_cmpint(all->flags, ==, QUERY_FLAG_REGEX | QUERY_FLAG_IGNORE_ACCENTS);
    g_assert_cmpstr(all->sort_by, ==, "size");
    g_assert_true(all->sort_descending);

    const FsearchBookmark *no_flags = fsearch_bookmarks_get(bookmarks, 1);
    g_assert_true(no_flags->has_flags);
    g_assert_cmpint(no_flags->flags, ==, 0);

    const FsearchBookmark *simple = fsearch_bookmarks_get(bookmarks, 2);
    g_assert_null(simple->filter);
    g_assert_false(simple->has_flags);
    g_assert_null(simple->sort_by);
}

static void
test_change(Fixture *f, gconstpointer user_data) {
    {
        g_autoptr(FsearchBookmarks) bookmarks = fsearch_bookmarks_new(f->path);
        append(bookmarks, "a");
        append(bookmarks, "b");
        append(bookmarks, "c");
        append(bookmarks, "d");
        fsearch_bookmarks_move(bookmarks, 0, 2);
        assert_names(bookmarks, "bcad");
        fsearch_bookmarks_move(bookmarks, 3, 0);
        assert_names(bookmarks, "dbca");
        fsearch_bookmarks_remove(bookmarks, 1);
        assert_names(bookmarks, "dca");
        // Replacing a bookmark with itself is fine too
        fsearch_bookmarks_replace(bookmarks, 0, fsearch_bookmarks_get(bookmarks, 0));
        g_autoptr(FsearchBookmark) new = fsearch_bookmark_new("e", "e");
        fsearch_bookmarks_replace(bookmarks, 1, new);
        assert_names(bookmarks, "dea");
    }
    g_autoptr(FsearchBookmarks) bookmarks = fsearch_bookmarks_new(f->path);
    assert_names(bookmarks, "dea");
}

static void
test_start(Fixture *f, gconstpointer user_data) {
    g_autoptr(FsearchBookmark) last_search = fsearch_bookmark_new("", "last");
    uint32_t idx = 0;
    {
        g_autoptr(FsearchBookmarks) bookmarks = fsearch_bookmarks_new(f->path);
        append(bookmarks, "a");
        append(bookmarks, "b");
        // Not needed, so it must not be kept
        fsearch_bookmarks_set_last_search(bookmarks, last_search);
        fsearch_bookmarks_set_start(bookmarks, FSEARCH_BOOKMARKS_START_LAST_SEARCH, 0);
        g_assert_null(fsearch_bookmarks_get_start_search(bookmarks));
        fsearch_bookmarks_set_last_search(bookmarks, last_search);
        g_assert_cmpstr(fsearch_bookmarks_get_start_search(bookmarks)->query, ==, "last");
    }
    {
        g_autoptr(FsearchBookmarks) bookmarks = fsearch_bookmarks_new(f->path);
        g_assert_cmpint(fsearch_bookmarks_get_start(bookmarks, NULL), ==, FSEARCH_BOOKMARKS_START_LAST_SEARCH);
        g_assert_cmpstr(fsearch_bookmarks_get_start_search(bookmarks)->query, ==, "last");

        fsearch_bookmarks_set_start(bookmarks, FSEARCH_BOOKMARKS_START_BOOKMARK, 1);
        // It has to stay the same one
        fsearch_bookmarks_move(bookmarks, 1, 0);
        g_autoptr(FsearchBookmark) new = fsearch_bookmark_new("c", "c");
        fsearch_bookmarks_replace(bookmarks, 0, new);
    }
    {
        g_autoptr(FsearchBookmarks) bookmarks = fsearch_bookmarks_new(f->path);
        g_assert_cmpint(fsearch_bookmarks_get_start(bookmarks, &idx), ==, FSEARCH_BOOKMARKS_START_BOOKMARK);
        g_assert_cmpuint(idx, ==, 0);
        g_assert_cmpstr(fsearch_bookmarks_get_start_search(bookmarks)->query, ==, "c");
        fsearch_bookmarks_remove(bookmarks, 0);
    }
    g_autoptr(FsearchBookmarks) bookmarks = fsearch_bookmarks_new(f->path);
    g_assert_cmpint(fsearch_bookmarks_get_start(bookmarks, NULL), ==, FSEARCH_BOOKMARKS_START_EMPTY);
    g_assert_null(fsearch_bookmarks_get_start_search(bookmarks));
}

static void
test_broken_file(Fixture *f, gconstpointer user_data) {
    g_assert_true(g_file_set_contents(f->path, "not a bookmark", -1, NULL));
    g_test_expect_message("fsearch-bookmarks", G_LOG_LEVEL_WARNING, "Failed to read*");
    g_autoptr(FsearchBookmarks) bookmarks = fsearch_bookmarks_new(f->path);
    g_test_assert_expected_messages();
    append(bookmarks, "a");

    g_autofree char *broken = g_strconcat(f->path, ".broken", NULL);
    g_autofree char *content = NULL;
    g_assert_true(g_file_get_contents(broken, &content, NULL, NULL));
    g_assert_cmpstr(content, ==, "not a bookmark");
}

int
main(int argc, char *argv[]) {
    g_test_init(&argc, &argv, NULL);
    g_test_add("/FSearch/bookmarks/save_and_load", Fixture, NULL, set_up, test_save_and_load, tear_down);
    g_test_add("/FSearch/bookmarks/change", Fixture, NULL, set_up, test_change, tear_down);
    g_test_add("/FSearch/bookmarks/start", Fixture, NULL, set_up, test_start, tear_down);
    g_test_add("/FSearch/bookmarks/broken_file", Fixture, NULL, set_up, test_broken_file, tear_down);
    return g_test_run();
}
