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

#include "fsearch_database_chunked_array.h"
#include "fsearch_database_sort.h"

#include <glib.h>
#include <stdbool.h>

G_BEGIN_DECLS

// What has to be the same. Entries are only duplicates if all of the used properties are the same.
typedef enum {
    FSEARCH_DUPLICATE_NAME = 1 << 0,
    // Without the extension
    FSEARCH_DUPLICATE_NAME_PART = 1 << 1,
    FSEARCH_DUPLICATE_SIZE = 1 << 2,
    FSEARCH_DUPLICATE_DATE_MODIFIED = 1 << 3,
    FSEARCH_DUPLICATE_DATE_CREATED = 1 << 4,
    // Upper and lower case letters in names are different
    FSEARCH_DUPLICATE_MATCH_CASE = 1 << 5,
} FsearchDuplicateFlags;

// Returns all entries which have at least one duplicate, or all others if `unique` is set
FsearchDatabaseChunkedArray *
fsearch_duplicates_find(FsearchDatabaseChunkedArray *entries,
                        FsearchDuplicateFlags flags,
                        bool unique,
                        FsearchDatabaseSortOrderChain chain,
                        FsearchDatabaseEntryType entry_type);

G_END_DECLS
