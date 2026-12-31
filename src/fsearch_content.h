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

#include <gio/gio.h>
#include <glib.h>
#include <stdbool.h>
#include <stdint.h>

G_BEGIN_DECLS

// Looks for text in files. Files are read piece by piece, so their size doesn't matter for the memory.

// At most that much is read of every file
#define FSEARCH_CONTENT_MAX_FILE_SIZE ((int64_t)1 << 30)

typedef struct FsearchContentPattern FsearchContentPattern;

// `flags`: QUERY_FLAG_REGEX, QUERY_FLAG_MATCH_CASE, QUERY_FLAG_WHOLE_WORD, all others are ignored.
// Returns NULL if `term` isn't a valid regular expression.
FsearchContentPattern *
fsearch_content_pattern_new(const char *term, FsearchQueryFlags flags);

FsearchContentPattern *
fsearch_content_pattern_ref(FsearchContentPattern *pattern);

void
fsearch_content_pattern_unref(FsearchContentPattern *pattern);

// Looks for the pattern in a text which is already in memory
bool
fsearch_content_pattern_matches_text(FsearchContentPattern *pattern, const char *text);

// Opens a file only for reading, without changing when it was accessed last, if that's possible. Returns -1 for empty
// files and everything which isn't a regular file.
int
fsearch_content_open_file(const char *path);

// The start of the text of a file or a document as valid UTF-8. Returns NULL if it's not a text or if it can't be read.
char *
fsearch_content_read_text(const char *path, size_t max_size, GCancellable *cancellable);

// The buffers needed to read files. Can be used for many files, but only by one thread at a time.
typedef struct FsearchContentReader FsearchContentReader;

FsearchContentReader *
fsearch_content_reader_new(void);

void
fsearch_content_reader_free(FsearchContentReader *reader);

// Sets found[i] for each of the patterns which is part of the file. Patterns which are NULL are never found, just like
// everything else in files which aren't text or which can't be read.
void
fsearch_content_reader_search(FsearchContentReader *reader,
                              const char *path,
                              FsearchContentPattern **patterns,
                              uint32_t num_patterns,
                              bool *found,
                              GCancellable *cancellable);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(FsearchContentPattern, fsearch_content_pattern_unref)
G_DEFINE_AUTOPTR_CLEANUP_FUNC(FsearchContentReader, fsearch_content_reader_free)

G_END_DECLS
