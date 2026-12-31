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

#include "fsearch_content.h"

#include <glib/gstdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

typedef struct {
    char *dir;
    char *path;
    FsearchContentReader *reader;
} Fixture;

static void
set_up(Fixture *f, gconstpointer user_data) {
    f->dir = g_dir_make_tmp("lsearch-test-content-XXXXXX", NULL);
    g_assert_nonnull(f->dir);
    f->path = g_build_filename(f->dir, "file", NULL);
    f->reader = fsearch_content_reader_new();
}

static void
tear_down(Fixture *f, gconstpointer user_data) {
    g_clear_pointer(&f->reader, fsearch_content_reader_free);
    g_remove(f->path);
    g_assert_cmpint(g_rmdir(f->dir), ==, 0);
    g_free(f->path);
    g_free(f->dir);
}

static void
set_content(Fixture *f, const char *content, gssize len) {
    g_assert_true(g_file_set_contents(f->path, content, len, NULL));
}

static bool
contains(Fixture *f, const char *term, FsearchQueryFlags flags) {
    FsearchContentPattern *pattern = fsearch_content_pattern_new(term, flags);
    g_assert_nonnull(pattern);
    bool found = false;
    fsearch_content_reader_search(f->reader, f->path, &pattern, 1, &found, NULL);
    fsearch_content_pattern_unref(pattern);
    return found;
}

static void
test_terms(Fixture *f, gconstpointer user_data) {
    set_content(f, "Hello World\r\nGrüße aus Köln\nfoo.bar foobar\nlast line", -1);

    g_assert_true(contains(f, "hello", 0));
    g_assert_true(contains(f, "HELLO w", 0));
    g_assert_false(contains(f, "hello", QUERY_FLAG_MATCH_CASE));
    g_assert_true(contains(f, "Hello", QUERY_FLAG_MATCH_CASE));
    g_assert_false(contains(f, "missing", 0));

    g_assert_true(contains(f, "GRÜSSE", 0) == false);
    g_assert_true(contains(f, "GRÜßE", 0));
    g_assert_true(contains(f, "köLN", 0));
    g_assert_false(contains(f, "köLN", QUERY_FLAG_MATCH_CASE));

    // Special characters only matter in expressions
    g_assert_true(contains(f, "o.b", 0));
    g_assert_false(contains(f, "l.st", 0));
    g_assert_false(contains(f, "l*t", 0));
    g_assert_true(contains(f, "l.st", QUERY_FLAG_REGEX));

    // Lines
    g_assert_true(contains(f, "^hello world$", QUERY_FLAG_REGEX));
    g_assert_true(contains(f, "^last line$", QUERY_FLAG_REGEX));
    g_assert_false(contains(f, "^world", QUERY_FLAG_REGEX));
    g_assert_false(contains(f, "world.*aus", QUERY_FLAG_REGEX));
    g_assert_true(contains(f, "world\\s+grüße", QUERY_FLAG_REGEX));

    // Words
    g_assert_true(contains(f, "foo", QUERY_FLAG_WHOLE_WORD));
    g_assert_true(contains(f, "foobar", QUERY_FLAG_WHOLE_WORD));
    g_assert_false(contains(f, "fooba", QUERY_FLAG_WHOLE_WORD));
    g_assert_false(contains(f, "rüße", QUERY_FLAG_WHOLE_WORD));

    g_assert_null(fsearch_content_pattern_new("(", QUERY_FLAG_REGEX));
}

static void
test_many_patterns(Fixture *f, gconstpointer user_data) {
    set_content(f, "one two three", -1);
    FsearchContentPattern *patterns[] = {
        fsearch_content_pattern_new("three", 0),
        fsearch_content_pattern_new("four", 0),
        NULL,
        fsearch_content_pattern_new("one", 0),
    };
    // The previous results don't matter
    bool found[] = {false, true, true, false};
    fsearch_content_reader_search(f->reader, f->path, patterns, G_N_ELEMENTS(patterns), found, NULL);
    g_assert_true(found[0]);
    g_assert_false(found[1]);
    g_assert_false(found[2]);
    g_assert_true(found[3]);
    for (uint32_t i = 0; i < G_N_ELEMENTS(patterns); ++i) {
        fsearch_content_pattern_unref(patterns[i]);
    }
}

static void
test_encodings(Fixture *f, gconstpointer user_data) {
    set_content(f, "\xEF\xBB\xBFstart Köln", -1);
    g_assert_true(contains(f, "^start köln$", QUERY_FLAG_REGEX));

    // Windows-1252
    set_content(f, "K\xF6ln costs 5 \x80", -1);
    g_assert_true(contains(f, "KÖLN", 0));
    g_assert_true(contains(f, "5 €", 0));
    set_content(f, "caf\xE9", -1);
    g_assert_true(contains(f, "café", 0));

    // One broken character doesn't change the encoding
    set_content(f, "Köln Grüße \xFF end", -1);
    g_assert_true(contains(f, "köln", 0));
    g_assert_true(contains(f, "end", 0));

    const char *encodings[] = {"UTF-16LE", "UTF-16BE"};
    const char *marks[] = {"\xFF\xFE", "\xFE\xFF"};
    for (uint32_t i = 0; i < G_N_ELEMENTS(encodings); ++i) {
        gsize len = 0;
        g_autofree char *converted = g_convert("Hello Köln 😀 end", -1, encodings[i], "UTF-8", NULL, &len, NULL);
        g_autoptr(GString) content = g_string_new(marks[i]);
        g_string_append_len(content, converted, (gssize)len);
        set_content(f, content->str, (gssize)content->len);
        g_assert_true(contains(f, "^hello köln", QUERY_FLAG_REGEX));
        g_assert_true(contains(f, "😀 end", 0));
        g_assert_false(contains(f, "hallo", 0));
    }
}

static void
test_no_text(Fixture *f, gconstpointer user_data) {
    set_content(f, "ELF\0hello", 9);
    g_assert_false(contains(f, "hello", 0));

    set_content(f, "", 0);
    g_assert_false(contains(f, "", 0));

    // Nothing may be read from these, that could wait forever
    g_remove(f->path);
    g_assert_false(contains(f, "hello", 0));
    g_assert_cmpint(mkfifo(f->path, 0600), ==, 0);
    g_assert_false(contains(f, "hello", 0));
    g_remove(f->path);

    g_autofree char *target = g_build_filename(f->dir, "target", NULL);
    g_assert_true(g_file_set_contents(target, "hello", -1, NULL));
    g_assert_cmpint(symlink(target, f->path), ==, 0);
    g_assert_false(contains(f, "hello", 0));
    g_remove(target);

    g_remove(f->path);
    g_assert_cmpint(g_mkdir(f->path, 0700), ==, 0);
    g_assert_false(contains(f, "hello", 0));
    g_rmdir(f->path);
}

// Files are read piece by piece, a term can be anywhere
static void
test_big_files(Fixture *f, gconstpointer user_data) {
    const size_t size = 3 * 1024 * 1024 + 500;
    g_autofree char *content = g_malloc(size);
    for (size_t i = 0; i < size; ++i) {
        content[i] = i % 80 == 79 ? '\n' : 'x';
    }
    const char *term = " Käse needle ";
    const size_t term_len = strlen(term);
    const size_t border = 8 * 1024 + 1024 * 1024;
    size_t positions[60];
    uint32_t num_positions = 0;
    for (size_t i = 0; i <= term_len; ++i) {
        positions[num_positions++] = border - i;
        positions[num_positions++] = 8 * 1024 - i;
        positions[num_positions++] = border + 1024 * 1024 - i;
    }
    positions[num_positions++] = 0;
    positions[num_positions++] = border - 64 * 1024;
    positions[num_positions++] = border - 63 * 1024;
    positions[num_positions++] = size - term_len;
    for (uint32_t i = 0; i < num_positions; ++i) {
        g_autofree char *old = g_memdup2(content + positions[i], term_len);
        memcpy(content + positions[i], term, term_len);
        set_content(f, content, (gssize)size);
        g_assert_true(contains(f, "käse needle", 0));
        g_assert_true(contains(f, "käse needle", QUERY_FLAG_WHOLE_WORD));
        g_assert_false(contains(f, "käse needl", QUERY_FLAG_WHOLE_WORD));
        g_assert_false(contains(f, "äse needle", QUERY_FLAG_WHOLE_WORD));
        g_assert_false(contains(f, "needle$", QUERY_FLAG_REGEX));
        memcpy(content + positions[i], old, term_len);
    }

    // More than one piece between the start and the end
    g_autoptr(GString) line = g_string_new("start");
    g_string_append_len(line, content, 79);
    while (line->len < 2 * 1024 * 1024) {
        g_string_append_len(line, content, 79);
    }
    g_string_append(line, "\n");
    set_content(f, line->str, (gssize)line->len);
    g_assert_true(contains(f, "^start.*x", QUERY_FLAG_REGEX));

    // Characters which are cut in half don't change the encoding
    memset(content, 'x', size);
    memcpy(content + border - 1, "ö", 2);
    memcpy(content + size - 10, "Köln", 5);
    set_content(f, content, (gssize)size);
    g_assert_true(contains(f, "köln", 0));
}

static void
test_cancel(Fixture *f, gconstpointer user_data) {
    set_content(f, "hello", -1);
    g_autoptr(GCancellable) cancellable = g_cancellable_new();
    g_cancellable_cancel(cancellable);
    g_autoptr(FsearchContentPattern) pattern = fsearch_content_pattern_new("hello", 0);
    bool found = true;
    fsearch_content_reader_search(f->reader, f->path, &pattern, 1, &found, cancellable);
    g_assert_false(found);
}

int
main(int argc, char *argv[]) {
    g_test_init(&argc, &argv, NULL);
#define ADD(name, func) g_test_add("/FSearch/content/" name, Fixture, NULL, set_up, func, tear_down)
    ADD("terms", test_terms);
    ADD("many_patterns", test_many_patterns);
    ADD("encodings", test_encodings);
    ADD("no_text", test_no_text);
    ADD("big_files", test_big_files);
    ADD("cancel", test_cancel);
    return g_test_run();
}
