/*
   FSearch - A fast file search utility
   Copyright © 2026 Christian Boxdörfer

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

#include <glib.h>
#include <stdbool.h>

#include "fsearch_file_tests.h"
#include "fsearch_filter_manager.h"
#include "fsearch_query_flags.h"
#include "fsearch_query_match_data.h"

typedef struct FsearchQuery {
    char *search_term;

    FsearchFilter *filter;
    FsearchFilterManager *filters;

    GNode *query_tree;
    GNode *filter_tree;

    // All nodes of both trees which look for the children of folders
    GPtrArray *child_nodes;
    // All nodes of both trees, and of the queries of `child_nodes`, which need something from the files
    GPtrArray *file_nodes;
    // NULL if there are none
    FsearchFileTests *file_tests;
    // Whether entries can stop being results because of what's in the files
    bool has_inverted_file_tests;
    bool filter_needs_files;
    // Whether the results depend on what has been opened
    bool uses_run_history;

    // FsearchDuplicateFlags: only show those which have a duplicate or those which have none, 0 to show all
    uint32_t duplicate_flags;
    uint32_t unique_flags;
    // Maximum number of results, negative if there's no limit
    int64_t result_limit;

    char *query_id;

    FsearchQueryFlags flags;

    bool triggers_auto_match_case;
    bool triggers_auto_match_path;
    bool wants_single_threaded_search;

    volatile int ref_count;
} FsearchQuery;

FsearchQuery *
fsearch_query_new(const char *search_term,
                  FsearchFilter *filter,
                  FsearchFilterManager *filters,
                  FsearchQueryFlags flags,
                  const char *query_id);

// Takes ownership of `query_tree`
FsearchQuery *
fsearch_query_new_from_tree(GNode *query_tree, FsearchQueryFlags flags);

FsearchQuery *
fsearch_query_ref(FsearchQuery *query);

void
fsearch_query_unref(FsearchQuery *query);

bool
fsearch_query_matches_everything(FsearchQuery *query);

// Whether an entry is a result also depends on other entries. The results can't be updated entry by entry then, the
// whole search has to be repeated.
bool
fsearch_query_depends_on_other_entries(FsearchQuery *query);

bool
fsearch_query_uses_run_history(FsearchQuery *query);

bool
fsearch_query_match(FsearchQuery *queyr, FsearchQueryMatchData *match_data);

bool
fsearch_query_highlight(FsearchQuery *query, FsearchQueryMatchData *match_data);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(FsearchQuery, fsearch_query_unref)