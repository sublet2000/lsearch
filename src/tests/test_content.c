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
#include "fsearch_document.h"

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
    // Neither g_file_set_contents() nor overwriting the file: both wait for the disk, which takes minutes on slow ones
    g_unlink(f->path);
    FILE *file = fopen(f->path, "wb");
    g_assert_nonnull(file);
    const size_t size = len < 0 ? strlen(content) : (size_t)len;
    g_assert_cmpuint(fwrite(content, 1, size, file), ==, size);
    g_assert_cmpint(fclose(file), ==, 0);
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
append_number(GString *data, uint32_t number, uint32_t num_bytes) {
    for (uint32_t i = 0; i < num_bytes; ++i) {
        g_string_append_c(data, (gchar)(number >> (8 * i) & 0xFF));
    }
}

// Adds a file to an archive
static void
add_to_zip(GString *zip, GString *directory, const char *name, const char *content, bool compress) {
    const size_t size = strlen(content);
    g_autofree char *compressed = g_malloc(size + 1000);
    gsize num_read = 0;
    gsize compressed_size = size;
    if (compress) {
        g_autoptr(GZlibCompressor) compressor = g_zlib_compressor_new(G_ZLIB_COMPRESSOR_FORMAT_RAW, -1);
        const GConverterResult res = g_converter_convert(G_CONVERTER(compressor),
                                                         content,
                                                         size,
                                                         compressed,
                                                         size + 1000,
                                                         G_CONVERTER_INPUT_AT_END,
                                                         &num_read,
                                                         &compressed_size,
                                                         NULL);
        g_assert_cmpint(res, ==, G_CONVERTER_FINISHED);
    }
    else {
        memcpy(compressed, content, size);
    }

    const uint32_t offset = zip->len;
    for (uint32_t i = 0; i < 2; ++i) {
        const bool is_directory = i == 1;
        GString *dest = is_directory ? directory : zip;
        g_string_append(dest, is_directory ? "PK\1\2" : "PK\3\4");
        append_number(dest, 20, is_directory ? 4 : 2); // versions
        append_number(dest, 0, 2);
        append_number(dest, compress ? 8 : 0, 2);
        append_number(dest, 0, 4); // time
        append_number(dest, 0, 4); // checksum
        append_number(dest, compressed_size, 4);
        append_number(dest, size, 4);
        append_number(dest, strlen(name), 2);
        append_number(dest, 0, 2);
        if (is_directory) {
            append_number(dest, 0, 4);
            append_number(dest, 0, 4);
            append_number(dest, 0, 2);
            append_number(dest, offset, 4);
        }
        g_string_append(dest, name);
    }
    g_string_append_len(zip, compressed, (gssize)compressed_size);
}

static void
finish_zip(GString *zip, GString *directory) {
    const uint32_t offset = zip->len;
    g_string_append_len(zip, directory->str, (gssize)directory->len);
    g_string_append(zip, "PK\5\6");
    append_number(zip, 0, 4);
    append_number(zip, 0, 4);
    append_number(zip, directory->len, 4);
    append_number(zip, offset, 4);
    append_number(zip, 0, 2);
}

static void
use_extension(Fixture *f, const char *extension) {
    g_remove(f->path);
    g_free(f->path);
    f->path = g_strdup_printf("%s/file.%s", f->dir, extension);
}

static void
test_word(Fixture *f, gconstpointer user_data) {
    use_extension(f, "docx");
    g_autoptr(GString) zip = g_string_new(NULL);
    g_autoptr(GString) directory = g_string_new(NULL);
    add_to_zip(zip, directory, "[Content_Types].xml", "<Types>types</Types>", true);
    // Large enough for many pieces
    g_autoptr(GString) xml = g_string_new("<?xml version=\"1.0\"?><w:document><w:body>");
    for (uint32_t i = 0; i < 50000; ++i) {
        g_string_append_printf(xml, "<w:p><w:r><w:t>Paragraph %u</w:t></w:r></w:p>", i);
    }
    g_string_append(xml,
                    "<w:p><w:r><w:t>Hel</w:t></w:r><w:r><w:rPr><w:b/></w:rPr><w:t xml:space=\"preserve\">lo K&#246;ln</w:t></w:r></w:p>"
                    "<w:p><w:r><w:t>a &lt; b &amp;&amp; c</w:t><w:tab/><w:t>next</w:t></w:r></w:p></w:body></w:document>");
    add_to_zip(zip, directory, "word/document.xml", xml->str, true);
    add_to_zip(zip, directory, "word/footnotes.xml", "<w:p>A footnote</w:p>", false);
    finish_zip(zip, directory);
    set_content(f, zip->str, (gssize)zip->len);

    g_assert_true(contains(f, "^hello köln$", QUERY_FLAG_REGEX));
    g_assert_true(contains(f, "a < b && c\tnext", 0));
    g_assert_true(contains(f, "^paragraph 0$", QUERY_FLAG_REGEX));
    g_assert_true(contains(f, "paragraph 49999", 0));
    g_assert_true(contains(f, "^a footnote$", QUERY_FLAG_REGEX));
    g_assert_false(contains(f, "types", 0));
    g_assert_false(contains(f, "document", 0));

    g_autofree char *text = fsearch_content_read_text(f->path, 100, NULL);
    g_assert_true(g_str_has_prefix(text, "Paragraph 0\nParagraph 1\n"));
    g_assert_cmpuint(strlen(text), ==, 100);

    // Damaged files are fine as well, wherever they end or go wrong
    GRand *rand = g_rand_new_with_seed(1);
    for (uint32_t i = 0; i < 300; ++i) {
        g_autofree char *damaged = g_memdup2(zip->str, zip->len);
        for (uint32_t j = 0; j < 20; ++j) {
            // Mostly at the end, where the directory is
            const gint32 start = j % 2 ? 0 : (gint32)zip->len - 300;
            damaged[g_rand_int_range(rand, start, (gint32)zip->len)] = (char)g_rand_int(rand);
        }
        set_content(f, damaged, i % 3 ? (gssize)zip->len : g_rand_int_range(rand, 1, (gint32)zip->len));
        contains(f, "missing", 0);
    }
    g_rand_free(rand);
}

static void
test_other_office(Fixture *f, gconstpointer user_data) {
    const struct {
        const char *extension;
        const char *name;
        const char *content;
        const char *expected;
        const char *not_expected;
    } documents[] = {
        {"xlsx",
         "xl/worksheets/sheet1.xml",
         "<row><c r=\"A1\" t=\"s\"><v>77</v></c><c r=\"B1\"><v>12</v></c><c><v>34</v></c></row>",
         "^12$",
         "77|1234"},
        {"xlsx", "xl/sharedStrings.xml", "<sst><si><t>first</t></si><si><t>second</t></si></sst>", "^first$", "firstsecond"},
        {"PPTX", "ppt/slides/slide1.xml", "<a:p><a:r><a:t>Slide</a:t></a:r></a:p>", "^slide$", "a:t"},
        {"odt",
         "content.xml",
         "<office:automatic-styles><style:style>hidden</style:style></office:automatic-styles>"
         "<text:p>One<text:s/>two <text:span>th</text:span>ree</text:p><text:p>next</text:p>",
         "^One two three$",
         "hidden|threenext"},
        {"epub",
         "OEBPS/chapter.xhtml",
         "<html><head><style>p {color: red}</style></head><body><p>It was<br/>dark</p></body></html>",
         "^dark$",
         "color"},
    };
    for (uint32_t i = 0; i < G_N_ELEMENTS(documents); ++i) {
        use_extension(f, documents[i].extension);
        g_autoptr(GString) zip = g_string_new(NULL);
        g_autoptr(GString) directory = g_string_new(NULL);
        add_to_zip(zip, directory, documents[i].name, documents[i].content, i % 2);
        finish_zip(zip, directory);
        set_content(f, zip->str, (gssize)zip->len);
        g_assert_true(contains(f, documents[i].expected, QUERY_FLAG_REGEX));
        g_assert_false(contains(f, documents[i].not_expected, QUERY_FLAG_REGEX));
    }

    // The name alone doesn't say much
    set_content(f, "just text", -1);
    g_assert_true(contains(f, "just text", 0));
}

static void
test_read_text(Fixture *f, gconstpointer user_data) {
    const struct {
        const char *content;
        gssize len;
        const char *expected;
    } tests[] = {
        {"hi\nworld", -1, "hi\nworld"},
        {"\xef\xbb\xbfK\xc3\xb6ln", -1, "Köln"},
        // The limit of 10 bytes is in the middle of the last character
        {"123456789\xc3\xb6", -1, "123456789"},
        {"1234567\xe2\x82\xac", -1, "1234567€"},
        {"12345678\xe2\x82\xac", -1, "12345678"},
        {"K\xf6ln", -1, "Köln"},
        {"\xff\xfeK\0\xf6\0", 6, "Kö"},
        {"\x7f" "ELF\0\0\x01\x02\0", 9, NULL},
        {"", -1, NULL},
    };
    for (uint32_t i = 0; i < G_N_ELEMENTS(tests); ++i) {
        set_content(f, tests[i].content, tests[i].len);
        g_autofree char *text = fsearch_content_read_text(f->path, 10, NULL);
        g_assert_cmpstr(text, ==, tests[i].expected);
    }
    g_assert_null(fsearch_content_read_text(f->dir, 10, NULL));
    g_assert_null(fsearch_content_read_text("/does/not/exist", 10, NULL));
}

static void
test_pdf(Fixture *f, gconstpointer user_data) {
    use_extension(f, "pdf");
    set_content(f,
                "%PDF-1.4\n"
                "1 0 obj <</Type /Catalog /Pages 2 0 R>> endobj\n"
                "2 0 obj <</Type /Pages /Kids [3 0 R] /Count 1>> endobj\n"
                "3 0 obj <</Type /Page /Parent 2 0 R /MediaBox [0 0 300 200] /Contents 5 0 R"
                " /Resources <</Font <</F1 4 0 R>>>>>> endobj\n"
                "4 0 obj <</Type /Font /Subtype /Type1 /BaseFont /Helvetica>> endobj\n"
                "5 0 obj <</Length 45>> stream\n"
                "BT /F1 18 Tf 20 100 Td (Hello from PDF) Tj ET\n"
                "endstream endobj\n"
                "trailer <</Root 1 0 R /Size 6>>\n%%EOF\n",
                -1);
    g_autofree char *program = g_find_program_in_path("pdftotext");
    if (!program) {
        g_test_skip("pdftotext is not installed");
        return;
    }
    g_assert_true(contains(f, "^hello from pdf$", QUERY_FLAG_REGEX));
    g_assert_false(contains(f, "helvetica", 0));

    g_autofree char *render_program = g_find_program_in_path("pdftoppm");
    if (render_program) {
        g_autoptr(GBytes) page = fsearch_document_render_page(f->path, 100, NULL);
        g_assert_nonnull(page);
        g_assert_cmpmem(g_bytes_get_data(page, NULL), 4, "\x89PNG", 4);
    }
    set_content(f, "%PDF-1.4\nnothing", -1);
    g_assert_null(fsearch_document_render_page(f->path, 100, NULL));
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
    ADD("word", test_word);
    ADD("other_office", test_other_office);
    ADD("pdf", test_pdf);
    ADD("read_text", test_read_text);
    return g_test_run();
}
