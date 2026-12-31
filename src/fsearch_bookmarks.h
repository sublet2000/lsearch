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

#pragma once

#include "fsearch_query_flags.h"

#include <glib.h>
#include <stdbool.h>
#include <stdint.h>

G_BEGIN_DECLS

// The search options which belong to a bookmark
#define FSEARCH_BOOKMARK_QUERY_FLAGS                                                                                   \
    (QUERY_FLAG_MATCH_CASE | QUERY_FLAG_REGEX | QUERY_FLAG_SEARCH_IN_PATH | QUERY_FLAG_WHOLE_WORD                       \
     | QUERY_FLAG_IGNORE_ACCENTS)

typedef struct {
    char *name;
    char *query;

    // Everything below is left as it is in the window when it isn't set
    char *filter;
    bool has_flags;
    FsearchQueryFlags flags;
    // Name of a column, see fsearch_column_get_for_id()
    char *sort_by;
    bool sort_descending;
} FsearchBookmark;

FsearchBookmark *
fsearch_bookmark_new(const char *name, const char *query);

FsearchBookmark *
fsearch_bookmark_copy(const FsearchBookmark *bookmark);

void
fsearch_bookmark_free(FsearchBookmark *bookmark);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(FsearchBookmark, fsearch_bookmark_free)

// What a new window starts with
typedef enum {
    FSEARCH_BOOKMARKS_START_EMPTY,
    FSEARCH_BOOKMARKS_START_LAST_SEARCH,
    FSEARCH_BOOKMARKS_START_BOOKMARK,
} FsearchBookmarksStart;

typedef struct FsearchBookmarks FsearchBookmarks;

// Reads the bookmarks from a file. It's fine if it doesn't exist yet. Every change below is saved right away.
FsearchBookmarks *
fsearch_bookmarks_new(const char *path);

void
fsearch_bookmarks_free(FsearchBookmarks *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(FsearchBookmarks, fsearch_bookmarks_free)

uint32_t
fsearch_bookmarks_get_num(FsearchBookmarks *self);

// NULL if there's no such bookmark
const FsearchBookmark *
fsearch_bookmarks_get(FsearchBookmarks *self, uint32_t idx);

void
fsearch_bookmarks_append(FsearchBookmarks *self, const FsearchBookmark *bookmark);

void
fsearch_bookmarks_replace(FsearchBookmarks *self, uint32_t idx, const FsearchBookmark *bookmark);

void
fsearch_bookmarks_remove(FsearchBookmarks *self, uint32_t idx);

void
fsearch_bookmarks_move(FsearchBookmarks *self, uint32_t idx, uint32_t new_idx);

// `idx` is the bookmark to start with, it's only used with FSEARCH_BOOKMARKS_START_BOOKMARK
void
fsearch_bookmarks_set_start(FsearchBookmarks *self, FsearchBookmarksStart start, uint32_t idx);

FsearchBookmarksStart
fsearch_bookmarks_get_start(FsearchBookmarks *self, uint32_t *idx);

// NULL if a new window starts empty
const FsearchBookmark *
fsearch_bookmarks_get_start_search(FsearchBookmarks *self);

// It's only kept if it's needed for FSEARCH_BOOKMARKS_START_LAST_SEARCH
void
fsearch_bookmarks_set_last_search(FsearchBookmarks *self, const FsearchBookmark *search);

G_END_DECLS
