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

#include "fsearch_database_entry_info.h"
#include "fsearch_database_index_properties.h"
#include "fsearch_database_index_store.h"

#include <gio/gio.h>
#include <glib.h>
#include <stdbool.h>

G_BEGIN_DECLS

typedef enum {
    // One entry per line, the columns are separated by tabs
    FSEARCH_EXPORT_FORMAT_TXT,
    // Like FSEARCH_EXPORT_FORMAT_TXT, but the entries end with a NUL byte. For file names with line breaks.
    FSEARCH_EXPORT_FORMAT_NUL,
    // Comma separated values as in RFC 4180, but with the line breaks of Linux
    FSEARCH_EXPORT_FORMAT_CSV,
    // File list of Everything, see fsearch_file_list.h. The columns are always the same.
    FSEARCH_EXPORT_FORMAT_FILE_LIST,
} FsearchExportFormat;

// Parses comma separated column ids and "full-path". Returns an array of FsearchDatabaseIndexProperty, or NULL and sets
// `unknown` to the first id which doesn't exist.
GArray *
fsearch_export_parse_columns(const char *ids, char **unknown);

// What the entry infos have to contain
FsearchDatabaseEntryInfoFlags
fsearch_export_get_info_flags(FsearchExportFormat format, GArray *columns);

void
fsearch_export_append_header(GString *out, FsearchExportFormat format, GArray *columns);

void
fsearch_export_append_entry(GString *out, FsearchExportFormat format, GArray *columns, FsearchDatabaseEntryInfo *info);

// Writes `num_entries` results of a search view, starting with the one at `start`. The store has to be locked if other
// threads use it. `cancellable` can be NULL.
bool
fsearch_export_write(GOutputStream *stream,
                     FsearchDatabaseIndexStore *store,
                     uint32_t view_id,
                     FsearchExportFormat format,
                     GArray *columns,
                     bool with_header,
                     uint32_t start,
                     uint32_t num_entries,
                     GCancellable *cancellable,
                     GError **error);

G_END_DECLS
