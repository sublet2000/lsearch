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

#include "fsearch_database_index_store.h"
#include "fsearch_export.h"
#include "fsearch_filter_manager.h"

#include <gio/gio.h>
#include <glib.h>
#include <stdbool.h>
#include <stdint.h>

G_BEGIN_DECLS

// A search with its output, for everything besides the windows: the command line and other programs
typedef struct FsearchSearchRequest {
    char *term;
    // Name of a filter, NULL for none
    char *filter;
    // Id of a column
    char *sort;
    // Comma separated ids of columns, see fsearch_export_parse_columns()
    char *columns;
    FsearchExportFormat format;
    bool header;
    bool descending;
    bool ignore_accents;
    bool match_case;
    bool match_path;
    bool regex;
    bool whole_word;
    // No limit if it's below 0
    int64_t limit;
    int64_t offset;
} FsearchSearchRequest;

// A request with the default settings
FsearchSearchRequest *
fsearch_search_request_new(const char *term);

void
fsearch_search_request_free(FsearchSearchRequest *request);

// `options`: a dictionary of type a{sv} with the names of the command line options and "format". Options which don't exist
// or have the wrong type are an error (G_IO_ERROR_INVALID_ARGUMENT).
FsearchSearchRequest *
fsearch_search_request_new_from_options(const char *term, GVariant *options, GError **error);

// The opposite, returns a floating reference
GVariant *
fsearch_search_request_get_options(const FsearchSearchRequest *request);

// Called with the index still locked. The results are those of the view `view_id`.
typedef bool (*FsearchSearchRequestWriteFunc)(FsearchDatabaseIndexStore *store,
                                              uint32_t view_id,
                                              const FsearchSearchRequest *request,
                                              GArray *columns,
                                              uint32_t start,
                                              uint32_t num_entries,
                                              gpointer user_data,
                                              GCancellable *cancellable,
                                              GError **error);

// Writes the results to the GOutputStream `user_data`
bool
fsearch_search_request_write_to_stream(FsearchDatabaseIndexStore *store,
                                       uint32_t view_id,
                                       const FsearchSearchRequest *request,
                                       GArray *columns,
                                       uint32_t start,
                                       uint32_t num_entries,
                                       gpointer user_data,
                                       GCancellable *cancellable,
                                       GError **error);

// Searches and waits until all files which are needed for it have been read. Locks the store on its own. `view_id` must not
// be used by anything else. Mistakes in the request are reported as G_IO_ERROR_INVALID_ARGUMENT.
// `num_results`: number of all results, the limit and the offset don't matter for it
bool
fsearch_search_request_run(const FsearchSearchRequest *request,
                           FsearchDatabaseIndexStore *store,
                           uint32_t view_id,
                           FsearchFilterManager *filters,
                           FsearchSearchRequestWriteFunc write_func,
                           gpointer user_data,
                           uint32_t *num_results,
                           GCancellable *cancellable,
                           GError **error);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(FsearchSearchRequest, fsearch_search_request_free)

G_END_DECLS
