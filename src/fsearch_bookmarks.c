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

#define G_LOG_DOMAIN "fsearch-bookmarks"

#include "fsearch_bookmarks.h"

#include <gio/gio.h>
#include <glib/gstdio.h>

#define START_GROUP "Start"
#define LAST_SEARCH_GROUP "Last Search"
#define BOOKMARK_GROUP_FORMAT "Bookmark %u"

struct FsearchBookmarks {
    char *path;
    GPtrArray *bookmarks;
    FsearchBookmarksStart start;
    // Points to one of the bookmarks, or is NULL
    const FsearchBookmark *start_bookmark;
    FsearchBookmark *last_search;
};

static const struct {
    const char *name;
    FsearchQueryFlags flag;
} FLAGS[] = {
    {"match-case", QUERY_FLAG_MATCH_CASE},
    {"regex", QUERY_FLAG_REGEX},
    {"search-in-path", QUERY_FLAG_SEARCH_IN_PATH},
    {"match-whole-word", QUERY_FLAG_WHOLE_WORD},
    {"ignore-accents", QUERY_FLAG_IGNORE_ACCENTS},
};

static const char *START_NAMES[] = {
    [FSEARCH_BOOKMARKS_START_EMPTY] = "empty",
    [FSEARCH_BOOKMARKS_START_LAST_SEARCH] = "last-search",
    [FSEARCH_BOOKMARKS_START_BOOKMARK] = "bookmark",
};

FsearchBookmark *
fsearch_bookmark_new(const char *name, const char *query) {
    FsearchBookmark *bookmark = g_new0(FsearchBookmark, 1);
    bookmark->name = g_strdup(name ? name : "");
    bookmark->query = g_strdup(query ? query : "");
    return bookmark;
}

FsearchBookmark *
fsearch_bookmark_copy(const FsearchBookmark *bookmark) {
    g_return_val_if_fail(bookmark, NULL);
    FsearchBookmark *copy = fsearch_bookmark_new(bookmark->name, bookmark->query);
    copy->filter = g_strdup(bookmark->filter);
    copy->has_flags = bookmark->has_flags;
    copy->flags = bookmark->flags & FSEARCH_BOOKMARK_QUERY_FLAGS;
    copy->sort_by = g_strdup(bookmark->sort_by);
    copy->sort_descending = bookmark->sort_descending;
    return copy;
}

void
fsearch_bookmark_free(FsearchBookmark *bookmark) {
    if (!bookmark) {
        return;
    }
    g_free(bookmark->name);
    g_free(bookmark->query);
    g_free(bookmark->filter);
    g_free(bookmark->sort_by);
    g_free(bookmark);
}

static FsearchBookmark *
load_bookmark(GKeyFile *key_file, const char *group) {
    if (!g_key_file_has_group(key_file, group)) {
        return NULL;
    }
    g_autofree char *name = g_key_file_get_string(key_file, group, "Name", NULL);
    g_autofree char *query = g_key_file_get_string(key_file, group, "Search", NULL);
    FsearchBookmark *bookmark = fsearch_bookmark_new(name, query);
    bookmark->filter = g_key_file_get_string(key_file, group, "Filter", NULL);
    g_auto(GStrv) options = g_key_file_get_string_list(key_file, group, "Options", NULL, NULL);
    if (options) {
        bookmark->has_flags = true;
        for (uint32_t i = 0; i < G_N_ELEMENTS(FLAGS); ++i) {
            if (g_strv_contains((const char *const *)options, FLAGS[i].name)) {
                bookmark->flags |= FLAGS[i].flag;
            }
        }
    }
    bookmark->sort_by = g_key_file_get_string(key_file, group, "SortBy", NULL);
    bookmark->sort_descending = g_key_file_get_boolean(key_file, group, "SortDescending", NULL);
    return bookmark;
}

static void
save_bookmark(GKeyFile *key_file, const char *group, const FsearchBookmark *bookmark) {
    g_key_file_set_string(key_file, group, "Name", bookmark->name);
    g_key_file_set_string(key_file, group, "Search", bookmark->query);
    if (bookmark->filter) {
        g_key_file_set_string(key_file, group, "Filter", bookmark->filter);
    }
    if (bookmark->has_flags) {
        const char *options[G_N_ELEMENTS(FLAGS)] = {};
        gsize num_options = 0;
        for (uint32_t i = 0; i < G_N_ELEMENTS(FLAGS); ++i) {
            if (bookmark->flags & FLAGS[i].flag) {
                options[num_options++] = FLAGS[i].name;
            }
        }
        g_key_file_set_string_list(key_file, group, "Options", options, num_options);
    }
    if (bookmark->sort_by) {
        g_key_file_set_string(key_file, group, "SortBy", bookmark->sort_by);
        g_key_file_set_boolean(key_file, group, "SortDescending", bookmark->sort_descending);
    }
}

static void
load(FsearchBookmarks *self) {
    g_autoptr(GKeyFile) key_file = g_key_file_new();
    g_autoptr(GError) error = NULL;
    if (!g_key_file_load_from_file(key_file, self->path, G_KEY_FILE_NONE, &error)) {
        if (!g_error_matches(error, G_FILE_ERROR, G_FILE_ERROR_NOENT)) {
            // The next change would overwrite it, so keep what can't be read
            g_autofree char *backup_path = g_strconcat(self->path, ".broken", NULL);
            g_warning("Failed to read %s: %s. It's kept as %s.", self->path, error->message, backup_path);
            g_rename(self->path, backup_path);
        }
        return;
    }

    for (uint32_t i = 1;; ++i) {
        g_autofree char *group = g_strdup_printf(BOOKMARK_GROUP_FORMAT, i);
        FsearchBookmark *bookmark = load_bookmark(key_file, group);
        if (!bookmark) {
            break;
        }
        g_ptr_array_add(self->bookmarks, bookmark);
    }

    self->last_search = load_bookmark(key_file, LAST_SEARCH_GROUP);

    g_autofree char *start = g_key_file_get_string(key_file, START_GROUP, "Search", NULL);
    for (uint32_t i = 0; i < G_N_ELEMENTS(START_NAMES); ++i) {
        if (g_strcmp0(start, START_NAMES[i]) == 0) {
            self->start = i;
        }
    }
    if (self->start == FSEARCH_BOOKMARKS_START_BOOKMARK) {
        const int idx = g_key_file_get_integer(key_file, START_GROUP, "Bookmark", NULL) - 1;
        self->start_bookmark = idx >= 0 ? fsearch_bookmarks_get(self, idx) : NULL;
        if (!self->start_bookmark) {
            self->start = FSEARCH_BOOKMARKS_START_EMPTY;
        }
    }
}

static void
save(FsearchBookmarks *self) {
    g_autoptr(GKeyFile) key_file = g_key_file_new();

    g_key_file_set_string(key_file, START_GROUP, "Search", START_NAMES[self->start]);
    guint start_idx = 0;
    if (self->start_bookmark && g_ptr_array_find(self->bookmarks, self->start_bookmark, &start_idx)) {
        g_key_file_set_integer(key_file, START_GROUP, "Bookmark", (int)start_idx + 1);
    }
    if (self->last_search) {
        save_bookmark(key_file, LAST_SEARCH_GROUP, self->last_search);
    }
    for (uint32_t i = 0; i < self->bookmarks->len; ++i) {
        g_autofree char *group = g_strdup_printf(BOOKMARK_GROUP_FORMAT, i + 1);
        save_bookmark(key_file, group, g_ptr_array_index(self->bookmarks, i));
    }

    g_autoptr(GError) error = NULL;
    if (!g_key_file_save_to_file(key_file, self->path, &error)) {
        g_warning("Failed to save the bookmarks: %s", error->message);
    }
}

FsearchBookmarks *
fsearch_bookmarks_new(const char *path) {
    g_return_val_if_fail(path, NULL);

    FsearchBookmarks *self = g_new0(FsearchBookmarks, 1);
    self->path = g_strdup(path);
    self->bookmarks = g_ptr_array_new_with_free_func((GDestroyNotify)fsearch_bookmark_free);
    load(self);
    return self;
}

void
fsearch_bookmarks_free(FsearchBookmarks *self) {
    if (!self) {
        return;
    }
    g_clear_pointer(&self->last_search, fsearch_bookmark_free);
    g_clear_pointer(&self->bookmarks, g_ptr_array_unref);
    g_free(self->path);
    g_free(self);
}

uint32_t
fsearch_bookmarks_get_num(FsearchBookmarks *self) {
    g_return_val_if_fail(self, 0);
    return self->bookmarks->len;
}

const FsearchBookmark *
fsearch_bookmarks_get(FsearchBookmarks *self, uint32_t idx) {
    g_return_val_if_fail(self, NULL);
    return idx < self->bookmarks->len ? g_ptr_array_index(self->bookmarks, idx) : NULL;
}

void
fsearch_bookmarks_append(FsearchBookmarks *self, const FsearchBookmark *bookmark) {
    g_return_if_fail(self);
    g_return_if_fail(bookmark);
    g_ptr_array_add(self->bookmarks, fsearch_bookmark_copy(bookmark));
    save(self);
}

void
fsearch_bookmarks_replace(FsearchBookmarks *self, uint32_t idx, const FsearchBookmark *bookmark) {
    g_return_if_fail(self);
    g_return_if_fail(bookmark);
    g_return_if_fail(idx < self->bookmarks->len);

    g_autoptr(FsearchBookmark) old = g_ptr_array_index(self->bookmarks, idx);
    FsearchBookmark *new = fsearch_bookmark_copy(bookmark);
    g_ptr_array_index(self->bookmarks, idx) = new;
    if (self->start_bookmark == old) {
        self->start_bookmark = new;
    }
    save(self);
}

void
fsearch_bookmarks_remove(FsearchBookmarks *self, uint32_t idx) {
    g_return_if_fail(self);
    g_return_if_fail(idx < self->bookmarks->len);

    if (self->start_bookmark == g_ptr_array_index(self->bookmarks, idx)) {
        self->start_bookmark = NULL;
        self->start = FSEARCH_BOOKMARKS_START_EMPTY;
    }
    g_ptr_array_remove_index(self->bookmarks, idx);
    save(self);
}

void
fsearch_bookmarks_move(FsearchBookmarks *self, uint32_t idx, uint32_t new_idx) {
    g_return_if_fail(self);
    g_return_if_fail(idx < self->bookmarks->len);
    g_return_if_fail(new_idx < self->bookmarks->len);

    g_ptr_array_insert(self->bookmarks, (gint)new_idx, g_ptr_array_steal_index(self->bookmarks, idx));
    save(self);
}

void
fsearch_bookmarks_set_start(FsearchBookmarks *self, FsearchBookmarksStart start, uint32_t idx) {
    g_return_if_fail(self);

    self->start_bookmark = start == FSEARCH_BOOKMARKS_START_BOOKMARK ? fsearch_bookmarks_get(self, idx) : NULL;
    if (start == FSEARCH_BOOKMARKS_START_BOOKMARK && !self->start_bookmark) {
        start = FSEARCH_BOOKMARKS_START_EMPTY;
    }
    self->start = start;
    if (start != FSEARCH_BOOKMARKS_START_LAST_SEARCH) {
        g_clear_pointer(&self->last_search, fsearch_bookmark_free);
    }
    save(self);
}

FsearchBookmarksStart
fsearch_bookmarks_get_start(FsearchBookmarks *self, uint32_t *idx) {
    g_return_val_if_fail(self, FSEARCH_BOOKMARKS_START_EMPTY);

    guint start_idx = 0;
    if (self->start_bookmark) {
        g_ptr_array_find(self->bookmarks, self->start_bookmark, &start_idx);
    }
    if (idx) {
        *idx = start_idx;
    }
    return self->start;
}

const FsearchBookmark *
fsearch_bookmarks_get_start_search(FsearchBookmarks *self) {
    g_return_val_if_fail(self, NULL);
    switch (self->start) {
    case FSEARCH_BOOKMARKS_START_EMPTY:
        return NULL;
    case FSEARCH_BOOKMARKS_START_LAST_SEARCH:
        return self->last_search;
    case FSEARCH_BOOKMARKS_START_BOOKMARK:
        return self->start_bookmark;
    }
    return NULL;
}

void
fsearch_bookmarks_set_last_search(FsearchBookmarks *self, const FsearchBookmark *search) {
    g_return_if_fail(self);
    g_return_if_fail(search);

    if (self->start != FSEARCH_BOOKMARKS_START_LAST_SEARCH) {
        return;
    }
    g_clear_pointer(&self->last_search, fsearch_bookmark_free);
    self->last_search = fsearch_bookmark_copy(search);
    save(self);
}
