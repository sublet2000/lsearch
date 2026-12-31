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

#include "fsearch_array.h"
#include "fsearch_database_index_properties.h"

#include <gio/gio.h>
#include <glib.h>
#include <stdbool.h>
#include <stdint.h>

G_BEGIN_DECLS

// File lists of Everything: a CSV file with the extension .efu and the columns
//     Filename,Size,Date Modified,Date Created,Attributes
// They are snapshots of folders which can be searched while the disk isn't connected. The dates are Windows file times.
//
// In the index a file list is a root folder like every other one, with the path of the list as its name. Everything in
// the list is below that root, but the root isn't part of the paths, see db_entry_set_file_list().

// Whether an indexed path is a file list and not a folder. Only looks at the name, so it also works for missing files.
bool
fsearch_file_list_is_file_list(const char *path);

// Whether a folder to index, or a file list, can be read at the moment
bool
fsearch_file_list_is_root_available(const char *path);

// Adds everything in the list to `folders` and `files`. The first folder is the root.
// Rows without a usable path are skipped. Returns false if the file can't be read or isn't a file list.
bool
fsearch_file_list_load(const char *path,
                       DynamicArray *folders,
                       DynamicArray *files,
                       FsearchDatabaseIndexPropertyFlags flags,
                       GCancellable *cancellable,
                       GError **error);

void
fsearch_file_list_append_header(GString *out);

// `creation_time`: 0 or less if unknown
void
fsearch_file_list_append_row(GString *out,
                             const char *path,
                             int64_t size,
                             int64_t mtime,
                             int64_t creation_time,
                             bool is_folder);

// Writes a file list of everything in a folder. Reads the folder from the disk, it doesn't have to be indexed.
bool
fsearch_file_list_create(const char *folder, GFile *file, GCancellable *cancellable, GError **error);

G_END_DECLS
