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

#define G_LOG_DOMAIN "fsearch-file-tests"

#include "fsearch_file_tests.h"
#include "fsearch_file_utils.h"
#include "fsearch_string_utils.h"

#include <string.h>
#include <unistd.h>

// How many files wait to be read at most. All others are found again when the search is repeated.
#define MAX_UNREAD_FILES 100000
// Files can change without anyone noticing if their folder isn't monitored, so results aren't kept forever
#define MAX_RESULT_AGE (5 * G_TIME_SPAN_MINUTE)

typedef enum {
    TEST_CONTENT,
    TEST_CONTENT_TYPE,
    TEST_MEDIA_TEXT,
    TEST_MEDIA_NUMBER,
    TEST_MEDIA_ORIENTATION,
} TestType;

struct FsearchFileTest {
    TestType type;
    // Tests with the same key have the same results
    char *key;
    // For everything about text
    FsearchContentPattern *pattern;
    // FsearchMediaText, FsearchMediaNumber or FsearchMediaOrientation
    int property;
    int64_t min;
    int64_t max;
};

typedef struct {
    // The hash of the path, must be the first member. With 64 bit it's safe to assume that no two files have the same.
    uint64_t hash;
    int64_t size;
    int64_t mtime;
    // One bit per test
    uint64_t matches;
} FileResult;

// Can be shared by multiple queries
typedef struct {
    char *key;
    GMutex mutex;
    // Set of FileResult
    GHashTable *files;
    int64_t creation_time;
    volatile gint ref_count;
} FileResults;

typedef struct {
    // Must be the first member
    uint64_t hash;
    int64_t size;
    int64_t mtime;
    char *path;
} UnreadFile;

struct FsearchFileTests {
    GPtrArray *tests;
    FileResults *results;

    GMutex mutex;
    // Those which nobody reads yet
    GQueue unread_files;
    // Set of UnreadFile, including those which are being read right now
    GHashTable *unread_hashes;
    uint32_t num_read;
    bool stopped;
    volatile gint ref_count;
};

// region Test
FsearchFileTest *
fsearch_file_test_new_content(const char *term, FsearchQueryFlags flags) {
    FsearchContentPattern *pattern = fsearch_content_pattern_new(term, flags);
    if (!pattern) {
        return NULL;
    }
    const int relevant_flags = flags & (QUERY_FLAG_REGEX | QUERY_FLAG_MATCH_CASE | QUERY_FLAG_WHOLE_WORD);
    FsearchFileTest *test = g_new0(FsearchFileTest, 1);
    test->type = TEST_CONTENT;
    test->key = g_strdup_printf("content:%d:%zu:%s", relevant_flags, strlen(term), term);
    test->pattern = pattern;
    return test;
}

// Short texts can be compared as a whole, so they also support what only makes sense for them
static FsearchFileTest *
new_text_test(TestType type, int property, const char *term, FsearchQueryFlags flags) {
    g_autofree char *expression = NULL;
    if (flags & QUERY_FLAG_REGEX) {
        expression = g_strdup(term);
    }
    else if (fsearch_string_has_wildcards(term)) {
        expression = fsearch_string_convert_wildcard_to_regex_expression(term);
    }
    else {
        expression = g_regex_escape_string(term, -1);
        if (flags & QUERY_FLAG_EXACT_MATCH) {
            flags |= QUERY_FLAG_STARTS_WITH | QUERY_FLAG_ENDS_WITH;
        }
    }
    g_autofree char *positioned = g_strdup_printf("%s(?:%s)%s",
                                                  flags & QUERY_FLAG_STARTS_WITH ? "\\A" : "",
                                                  expression ? expression : "",
                                                  flags & QUERY_FLAG_ENDS_WITH ? "\\z" : "");
    FsearchFileTest *test = fsearch_file_test_new_content(positioned, flags | QUERY_FLAG_REGEX);
    if (test) {
        g_autofree char *content_key = g_steal_pointer(&test->key);
        test->key = g_strdup_printf("text:%d:%d:%s", type, property, content_key);
        test->type = type;
        test->property = property;
    }
    return test;
}

FsearchFileTest *
fsearch_file_test_new_content_type(const char *term, FsearchQueryFlags flags) {
    return new_text_test(TEST_CONTENT_TYPE, 0, term, flags);
}

FsearchFileTest *
fsearch_file_test_new_media_text(FsearchMediaText property, const char *term, FsearchQueryFlags flags) {
    return new_text_test(TEST_MEDIA_TEXT, property, term, flags);
}

static FsearchFileTest *
new_number_test(TestType type, int property, int64_t min, int64_t max) {
    FsearchFileTest *test = g_new0(FsearchFileTest, 1);
    test->type = type;
    test->property = property;
    test->min = min;
    test->max = max;
    test->key = g_strdup_printf("number:%d:%d:%" G_GINT64_FORMAT ":%" G_GINT64_FORMAT, type, property, min, max);
    return test;
}

FsearchFileTest *
fsearch_file_test_new_media_number(FsearchMediaNumber property, int64_t min, int64_t max) {
    return new_number_test(TEST_MEDIA_NUMBER, property, min, max);
}

FsearchFileTest *
fsearch_file_test_new_media_orientation(FsearchMediaOrientation orientation) {
    return new_number_test(TEST_MEDIA_ORIENTATION, orientation, 0, 0);
}

static bool
needs_image(const FsearchFileTest *test) {
    return test->type == TEST_MEDIA_ORIENTATION || (test->type == TEST_MEDIA_NUMBER && test->property <= FSEARCH_MEDIA_BIT_DEPTH);
}

static bool
needs_audio(const FsearchFileTest *test) {
    return test->type == TEST_MEDIA_TEXT || (test->type == TEST_MEDIA_NUMBER && test->property > FSEARCH_MEDIA_BIT_DEPTH);
}

static bool
is_successful(const FsearchFileTest *test, const FsearchMediaInfo *info, const char *content_type) {
    const int64_t width = info->numbers[FSEARCH_MEDIA_WIDTH];
    const int64_t height = info->numbers[FSEARCH_MEDIA_HEIGHT];
    switch (test->type) {
    case TEST_CONTENT_TYPE:
        return content_type && fsearch_content_pattern_matches_text(test->pattern, content_type);
    case TEST_MEDIA_TEXT:
        return info->texts[test->property] && fsearch_content_pattern_matches_text(test->pattern, info->texts[test->property]);
    case TEST_MEDIA_NUMBER: {
        const int64_t number = info->numbers[test->property];
        return number != 0 && test->min <= number && number <= test->max;
    }
    case TEST_MEDIA_ORIENTATION:
        return width != 0 && height != 0
            && (width > height   ? test->property == FSEARCH_MEDIA_ORIENTATION_LANDSCAPE
                : width < height ? test->property == FSEARCH_MEDIA_ORIENTATION_PORTRAIT
                                 : test->property == FSEARCH_MEDIA_ORIENTATION_SQUARE);
    case TEST_CONTENT:
    default:
        return false;
    }
}

// Everything is only read once, even if there are many tests for it
static void
run_tests(GPtrArray *tests, const char *path, FsearchContentReader *reader, bool *found, GCancellable *cancellable) {
    FsearchContentPattern *patterns[FSEARCH_FILE_TESTS_MAX] = {};
    bool read_content = false;
    bool read_content_type = false;
    bool read_image = false;
    bool read_audio = false;
    for (uint32_t i = 0; i < tests->len; ++i) {
        const FsearchFileTest *test = g_ptr_array_index(tests, i);
        patterns[i] = test->type == TEST_CONTENT ? test->pattern : NULL;
        read_content |= test->type == TEST_CONTENT;
        read_content_type |= test->type == TEST_CONTENT_TYPE;
        read_image |= needs_image(test);
        read_audio |= needs_audio(test);
    }

    if (read_content) {
        fsearch_content_reader_search(reader, path, patterns, tests->len, found, cancellable);
    }
    if (!read_content_type && !read_image && !read_audio) {
        return;
    }

    FsearchMediaInfo info = {};
    const int fd = read_image || read_audio ? fsearch_content_open_file(path) : -1;
    if (fd >= 0) {
        if (read_image) {
            fsearch_media_info_read_image(&info, fd);
        }
        if (read_audio) {
            fsearch_media_info_read_audio(&info, path);
        }
        close(fd);
    }
    g_autofree char *content_type = read_content_type ? fsearch_file_utils_get_content_type(path, NULL) : NULL;
    for (uint32_t i = 0; i < tests->len; ++i) {
        const FsearchFileTest *test = g_ptr_array_index(tests, i);
        if (test->type != TEST_CONTENT) {
            found[i] = is_successful(test, &info, content_type);
        }
    }
    fsearch_media_info_clear(&info);
}

void
fsearch_file_test_free(FsearchFileTest *test) {
    if (!test) {
        return;
    }
    g_clear_pointer(&test->key, g_free);
    g_clear_pointer(&test->pattern, fsearch_content_pattern_unref);
    g_free(test);
}
// endregion

// region Results
static guint
hash_func(gconstpointer key) {
    return (guint) * (const uint64_t *)key;
}

static gboolean
equal_func(gconstpointer a, gconstpointer b) {
    return *(const uint64_t *)a == *(const uint64_t *)b;
}

// FNV-1a
static uint64_t
hash_path(const char *path) {
    uint64_t hash = 0xcbf29ce484222325;
    for (const uint8_t *c = (const uint8_t *)path; *c; ++c) {
        hash = (hash ^ *c) * 0x100000001b3;
    }
    return hash;
}

static void
file_results_unref(FileResults *results) {
    if (results && g_atomic_int_dec_and_test(&results->ref_count)) {
        g_clear_pointer(&results->files, g_hash_table_unref);
        g_clear_pointer(&results->key, g_free);
        g_mutex_clear(&results->mutex);
        g_free(results);
    }
}

static FileResults *
file_results_get(GPtrArray *tests) {
    static GMutex mutex;
    static FileResults *last = NULL;

    g_autoptr(GString) key = g_string_new(NULL);
    for (uint32_t i = 0; i < tests->len; ++i) {
        const FsearchFileTest *test = g_ptr_array_index(tests, i);
        g_string_append(key, test->key);
        g_string_append_c(key, '\n');
    }

    g_autoptr(GMutexLocker) locker = g_mutex_locker_new(&mutex);
    const int64_t now = g_get_monotonic_time();
    if (!last || strcmp(last->key, key->str) != 0 || now - last->creation_time > MAX_RESULT_AGE) {
        g_clear_pointer(&last, file_results_unref);
        last = g_new0(FileResults, 1);
        last->key = g_string_free(g_steal_pointer(&key), FALSE);
        last->files = g_hash_table_new_full(hash_func, equal_func, g_free, NULL);
        last->creation_time = now;
        last->ref_count = 1;
        g_mutex_init(&last->mutex);
    }
    g_atomic_int_inc(&last->ref_count);
    return last;
}
// endregion

// region Tests
static void
unread_file_free(UnreadFile *file) {
    g_free(file->path);
    g_free(file);
}

FsearchFileTests *
fsearch_file_tests_new(GPtrArray *tests) {
    g_return_val_if_fail(tests && tests->len <= FSEARCH_FILE_TESTS_MAX, NULL);

    FsearchFileTests *self = g_new0(FsearchFileTests, 1);
    self->tests = g_ptr_array_ref(tests);
    self->results = file_results_get(tests);
    self->unread_hashes = g_hash_table_new_full(hash_func, equal_func, (GDestroyNotify)unread_file_free, NULL);
    self->ref_count = 1;
    g_queue_init(&self->unread_files);
    g_mutex_init(&self->mutex);
    return self;
}

FsearchFileTests *
fsearch_file_tests_ref(FsearchFileTests *self) {
    g_return_val_if_fail(self, NULL);
    g_atomic_int_inc(&self->ref_count);
    return self;
}

void
fsearch_file_tests_unref(FsearchFileTests *self) {
    if (!self || !g_atomic_int_dec_and_test(&self->ref_count)) {
        return;
    }
    g_queue_clear(&self->unread_files);
    g_clear_pointer(&self->unread_hashes, g_hash_table_unref);
    g_clear_pointer(&self->results, file_results_unref);
    g_clear_pointer(&self->tests, g_ptr_array_unref);
    g_mutex_clear(&self->mutex);
    g_free(self);
}

FsearchFileTestResult
fsearch_file_tests_get_result(FsearchFileTests *self, uint32_t test_idx, const char *path, int64_t size, int64_t mtime) {
    g_return_val_if_fail(self, FSEARCH_FILE_TEST_RESULT_NO_MATCH);

    const uint64_t hash = hash_path(path);

    g_mutex_lock(&self->results->mutex);
    const FileResult *result = g_hash_table_lookup(self->results->files, &hash);
    const bool is_known = result && result->size == size && result->mtime == mtime;
    const bool matches = is_known && result->matches & (UINT64_C(1) << test_idx);
    g_mutex_unlock(&self->results->mutex);
    if (is_known) {
        return matches ? FSEARCH_FILE_TEST_RESULT_MATCH : FSEARCH_FILE_TEST_RESULT_NO_MATCH;
    }

    g_autoptr(GMutexLocker) locker = g_mutex_locker_new(&self->mutex);
    UnreadFile *file = g_hash_table_lookup(self->unread_hashes, &hash);
    if (!file && self->unread_files.length < MAX_UNREAD_FILES) {
        file = g_new0(UnreadFile, 1);
        file->hash = hash;
        file->path = g_strdup(path);
        file->size = size;
        file->mtime = mtime;
        g_hash_table_add(self->unread_hashes, file);
        g_queue_push_tail(&self->unread_files, file);
    }
    return FSEARCH_FILE_TEST_RESULT_UNKNOWN;
}

bool
fsearch_file_tests_has_unread_files(FsearchFileTests *self) {
    g_return_val_if_fail(self, false);
    g_autoptr(GMutexLocker) locker = g_mutex_locker_new(&self->mutex);
    return self->unread_files.length > 0 && !self->stopped;
}

bool
fsearch_file_tests_is_complete(FsearchFileTests *self) {
    g_return_val_if_fail(self, false);
    g_autoptr(GMutexLocker) locker = g_mutex_locker_new(&self->mutex);
    return g_hash_table_size(self->unread_hashes) == 0;
}

void
fsearch_file_tests_stop(FsearchFileTests *self) {
    g_return_if_fail(self);
    g_autoptr(GMutexLocker) locker = g_mutex_locker_new(&self->mutex);
    self->stopped = true;
}

void
fsearch_file_tests_get_progress(FsearchFileTests *self, uint32_t *num_read, uint32_t *num_files) {
    g_return_if_fail(self);
    g_autoptr(GMutexLocker) locker = g_mutex_locker_new(&self->mutex);
    *num_read = self->num_read;
    *num_files = self->num_read + g_hash_table_size(self->unread_hashes);
}

bool
fsearch_file_tests_read_next(FsearchFileTests *self,
                             FsearchContentReader *reader,
                             bool *matched,
                             GCancellable *cancellable) {
    g_return_val_if_fail(self, false);

    *matched = false;

    g_mutex_lock(&self->mutex);
    UnreadFile *file = g_queue_pop_head(&self->unread_files);
    g_mutex_unlock(&self->mutex);
    if (!file) {
        return false;
    }

    bool found[FSEARCH_FILE_TESTS_MAX] = {};
    run_tests(self->tests, file->path, reader, found, cancellable);

    if (g_cancellable_is_cancelled(cancellable)) {
        // Maybe only a part of it was read
        g_autoptr(GMutexLocker) locker = g_mutex_locker_new(&self->mutex);
        g_queue_push_head(&self->unread_files, file);
        return true;
    }

    FileResult *result = g_new0(FileResult, 1);
    result->hash = file->hash;
    result->size = file->size;
    result->mtime = file->mtime;
    for (uint32_t i = 0; i < self->tests->len; ++i) {
        result->matches |= found[i] ? UINT64_C(1) << i : 0;
    }
    *matched = result->matches != 0;

    g_mutex_lock(&self->results->mutex);
    // The key has to be replaced as well
    g_hash_table_replace(self->results->files, result, result);
    g_mutex_unlock(&self->results->mutex);

    g_autoptr(GMutexLocker) locker = g_mutex_locker_new(&self->mutex);
    self->num_read++;
    g_hash_table_remove(self->unread_hashes, file);
    return true;
}

typedef struct {
    FsearchFileTests *self;
    GCancellable *cancellable;
} ReadAllContext;

static gpointer
read_all_thread(gpointer data) {
    ReadAllContext *ctx = data;
    g_autoptr(FsearchContentReader) reader = fsearch_content_reader_new();
    bool matched = false;
    while (!g_cancellable_is_cancelled(ctx->cancellable)
           && fsearch_file_tests_read_next(ctx->self, reader, &matched, ctx->cancellable)) {
    }
    return NULL;
}

void
fsearch_file_tests_read_all(FsearchFileTests *self, GCancellable *cancellable) {
    g_return_if_fail(self);

    ReadAllContext ctx = {.self = self, .cancellable = cancellable};
    GThread *threads[FSEARCH_FILE_TESTS_NUM_THREADS];
    for (uint32_t i = 0; i < G_N_ELEMENTS(threads); ++i) {
        threads[i] = g_thread_new("fsearch-read-files", read_all_thread, &ctx);
    }
    for (uint32_t i = 0; i < G_N_ELEMENTS(threads); ++i) {
        g_thread_join(threads[i]);
    }
}
// endregion
