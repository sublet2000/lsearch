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

#include "fsearch_content.h"
#include "fsearch_media.h"

#include <gio/gio.h>
#include <glib.h>
#include <stdbool.h>
#include <stdint.h>

G_BEGIN_DECLS

// Some search functions depend on data which isn't part of the index and has to be read from the files. That's far too
// slow to do it while entries are matched: the index is locked meanwhile and nothing could be shown before the last file
// is read. So a search only finds out which files have to be read (these are no results yet), they're read afterwards,
// and then the search is repeated with what's known now.

// Something to find out about a file
typedef struct FsearchFileTest FsearchFileTest;

// Whether the text of a file contains `term`, see fsearch_content_pattern_new(). Returns NULL if `term` is invalid.
FsearchFileTest *
fsearch_file_test_new_content(const char *term, FsearchQueryFlags flags);

// Whether the type of the file (e.g. text/plain) matches, `term` is handled like any other search term
FsearchFileTest *
fsearch_file_test_new_content_type(const char *term, FsearchQueryFlags flags);

FsearchFileTest *
fsearch_file_test_new_media_text(FsearchMediaText property, const char *term, FsearchQueryFlags flags);

// Whether the number is at least `min` and at most `max`
FsearchFileTest *
fsearch_file_test_new_media_number(FsearchMediaNumber property, int64_t min, int64_t max);

typedef enum {
    FSEARCH_MEDIA_ORIENTATION_LANDSCAPE,
    FSEARCH_MEDIA_ORIENTATION_PORTRAIT,
    FSEARCH_MEDIA_ORIENTATION_SQUARE,
} FsearchMediaOrientation;

FsearchFileTest *
fsearch_file_test_new_media_orientation(FsearchMediaOrientation orientation);

void
fsearch_file_test_free(FsearchFileTest *test);

// All tests of a query, their results and the files which have to be read. Can be used by many threads.
typedef struct FsearchFileTests FsearchFileTests;

// More tests aren't possible for one query
#define FSEARCH_FILE_TESTS_MAX 64

// `tests`: FsearchFileTest, they must outlive the returned object. Results of the previous object with the same tests are
// used again.
FsearchFileTests *
fsearch_file_tests_new(GPtrArray *tests);

FsearchFileTests *
fsearch_file_tests_ref(FsearchFileTests *self);

void
fsearch_file_tests_unref(FsearchFileTests *self);

typedef enum {
    FSEARCH_FILE_TEST_RESULT_UNKNOWN,
    FSEARCH_FILE_TEST_RESULT_NO_MATCH,
    FSEARCH_FILE_TEST_RESULT_MATCH,
} FsearchFileTestResult;

// If the result isn't known, the file will be read by the next call of fsearch_file_tests_read_next(). Results are only
// valid as long as the size and the modification time of the file stay the same.
FsearchFileTestResult
fsearch_file_tests_get_result(FsearchFileTests *self, uint32_t test_idx, const char *path, int64_t size, int64_t mtime);

// Whether there are files left which have to be read. Never the case after fsearch_file_tests_stop().
bool
fsearch_file_tests_has_unread_files(FsearchFileTests *self);

// Whether the results of all files are known
bool
fsearch_file_tests_is_complete(FsearchFileTests *self);

// The user doesn't want to wait any longer, so no more files are read for this query
void
fsearch_file_tests_stop(FsearchFileTests *self);

// The number of files which have been read and the number of all files which had to be read so far
void
fsearch_file_tests_get_progress(FsearchFileTests *self, uint32_t *num_read, uint32_t *num_files);

// Reads one file and returns false if there was none left. `matched` is set if one of the tests was successful.
bool
fsearch_file_tests_read_next(FsearchFileTests *self,
                             FsearchContentReader *reader,
                             bool *matched,
                             GCancellable *cancellable);

// Reads all files with multiple threads
void
fsearch_file_tests_read_all(FsearchFileTests *self, GCancellable *cancellable);

// More threads hardly help, and they'd slow down everything else
#define FSEARCH_FILE_TESTS_NUM_THREADS 4

G_DEFINE_AUTOPTR_CLEANUP_FUNC(FsearchFileTests, fsearch_file_tests_unref)

G_END_DECLS
