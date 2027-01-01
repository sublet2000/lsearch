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

/*
 * Throws random input at everything which reads something from outside: search terms, the index, the settings, file lists,
 * bookmarks, images and audio files. Nothing is expected of the result, but it must not crash, hang or log an error.
 *
 * The random numbers are always the same, so a failure can be repeated. LSEARCH_TEST_ROUNDS=20 makes it 20 times as long.
 * Most useful together with -Db_sanitize=address,undefined.
 */

#include "fsearch_advanced_search.h"
#include "fsearch_bookmarks.h"
#include "fsearch_config.h"
#include "fsearch_database_entry.h"
#include "fsearch_database_file.h"
#include "fsearch_database_index_store.h"
#include "fsearch_file_list.h"
#include "fsearch_image.h"
#include "fsearch_media.h"
#include "fsearch_query.h"

#include <fcntl.h>
#include <glib.h>
#include <glib/gstdio.h>
#include <locale.h>
#include <string.h>
#include <unistd.h>

#define MAX_SECONDS_PER_TEST 300

G_DEFINE_AUTOPTR_CLEANUP_FUNC(FsearchFilterManager, fsearch_filter_manager_unref)

static uint32_t rounds_factor = 1;

static const char *
pick(GRand *rand, const char *const *strings, uint32_t num) {
    return strings[g_rand_int_range(rand, 0, (gint32)num)];
}

// Overwrites, removes or inserts a few bytes, or cuts off the end
static void
damage(GRand *rand, GString *data) {
    const int32_t num_changes = g_rand_int_range(rand, 1, 6);
    for (int32_t i = 0; i < num_changes && data->len > 0; ++i) {
        const gsize pos = (gsize)g_rand_int_range(rand, 0, (gint32)data->len);
        switch (g_rand_int_range(rand, 0, 6)) {
        case 0:
            g_string_erase(data, (gssize)pos, g_rand_int_range(rand, 1, MIN(20, (gint32)(data->len - pos)) + 1));
            break;
        case 1:
            g_string_insert_c(data, (gssize)pos, (gchar)g_rand_int_range(rand, 0, 256));
            break;
        case 2:
            g_string_truncate(data, pos);
            break;
        case 3:
            data->str[pos] = (gchar)(g_rand_boolean(rand) ? 0xFF : 0);
            break;
        default:
            data->str[pos] = (gchar)g_rand_int_range(rand, 0, 256);
            break;
        }
    }
}

static void
test_queries(void) {
    static const char *const parts[] = {
        "a", "b", "ü", "É", "ß", "İ", "*", "?", "*a?", "(", ")", "(", ")", "!", "!", "|", "||", "&&", "AND", "OR",
        "NOT", " ", " ", " ", " ", "\"", "\"a b\"", "\\", ":", "=", "<", ">", "<=", ">=", "..", ";", "/", "/home/", "-", "1",
        "9", "0", "10kb", "99999999999999999999", "9223372036854775807", "9999999999999tb", "-1", "1:2:3:4", "2024",
        "2024-02-30", "today", "last2weeks", "past99999999999years", "[", "]", "{", "}", "+", "^", "$", "(?", "[[:alpha:]]",
        "case:", "nocase:", "exact:", "file:", "nofileonly:", "folder:", "nofolderonly:", "path:", "nopath:", "regex:",
        "noregex:", "ww:", "noww:", "startwith:", "endwith:", "accents:", "noaccents:", "child:", "childfile:",
        "childfolder:", "childcount:", "childfilecount:", "childfoldercount:", "content:", "contenttype:", "count:", "dupe:",
        "namepartdupe:", "sizedupe:", "dmdupe:", "dcdupe:", "depth:", "parents:", "dm:", "dc:", "da:", "dr:", "filelist:",
        "hidden:", "owner:", "perm:", "empty:", "ext:", "len:", "parent:", "runcount:", "size:", "width:", "height:",
        "bitdepth:", "length:", "bitrate:", "track:", "year:", "title:", "artist:", "album:", "genre:", "comment:",
        "dimensions:", "640x480", "orientation:", "square", "audio:", "pic:", "unknown:", "\t", "\n",
    };
    static const char *const names[] = {"abc", "", "ÄÖÜß.txt", "\xff\xfe.b", "a\nb", "1.10.tar.gz", "...", "İıI", "한국"};

    g_autoptr(FsearchFilterManager) filters = fsearch_filter_manager_new_with_defaults();
    // Filters can use each other and themselves
    FsearchFilter *loop_1 = fsearch_filter_new("Loop 1", "unknown", "loop: | (a", 0);
    FsearchFilter *loop_2 = fsearch_filter_new("Loop 2", "loop", "unknown: !(b) )", QUERY_FLAG_REGEX);
    fsearch_filter_manager_append_filter(filters, loop_1);
    fsearch_filter_manager_append_filter(filters, loop_2);

    const FsearchDatabaseIndexPropertyFlags flags = DATABASE_INDEX_PROPERTY_FLAG_DEFAULT
                                                  | DATABASE_INDEX_PROPERTY_FLAG_OPTIONAL;
    FsearchDatabaseEntry *root = db_entry_new(flags, "", NULL, DATABASE_ENTRY_TYPE_FOLDER);
    FsearchDatabaseEntry *home = db_entry_new(flags, "home", root, DATABASE_ENTRY_TYPE_FOLDER);
    FsearchDatabaseEntry *entries[G_N_ELEMENTS(names)];
    for (uint32_t i = 0; i < G_N_ELEMENTS(names); ++i) {
        entries[i] = db_entry_new(flags, names[i], home, DATABASE_ENTRY_TYPE_FILE);
        db_entry_set_size(entries[i], i * 1000);
    }

    g_autoptr(GRand) rand = g_rand_new_with_seed(1);
    g_autoptr(GTimer) timer = g_timer_new();
    for (uint32_t round = 0; round < 20000 * rounds_factor; ++round) {
        g_autoptr(GString) term = g_string_new(NULL);
        const int32_t num_parts = g_rand_int_range(rand, 0, 10);
        for (int32_t i = 0; i < num_parts; ++i) {
            g_string_append(term, pick(rand, parts, G_N_ELEMENTS(parts)));
        }
        const FsearchQueryFlags query_flags = g_rand_boolean(rand) ? 0 : g_rand_int_range(rand, 0, 1 << 12);
        g_autofree char *escaped = g_strescape(term->str, NULL);
        g_test_message("%u: \"%s\" flags %d", round, escaped, query_flags);

        FsearchFilter *filter = g_rand_int_range(rand, 0, 4) == 0 ? loop_2 : NULL;
        g_autoptr(FsearchQuery) query = fsearch_query_new(term->str, filter, filters, query_flags, "test");
        fsearch_query_matches_everything(query);
        FsearchQueryMatchData *match_data = fsearch_query_match_data_new(NULL, NULL);
        for (uint32_t i = 0; i < G_N_ELEMENTS(entries); ++i) {
            fsearch_query_match_data_set_entry(match_data, entries[i]);
            fsearch_query_match(query, match_data);
            fsearch_query_highlight(query, match_data);
        }
        fsearch_query_match_data_set_entry(match_data, home);
        fsearch_query_match(query, match_data);
        fsearch_query_match_data_free(match_data);
    }
    g_assert_cmpfloat(g_timer_elapsed(timer, NULL), <, MAX_SECONDS_PER_TEST * rounds_factor);

    for (uint32_t i = 0; i < G_N_ELEMENTS(names); ++i) {
        db_entry_free(entries[i]);
    }
    db_entry_free(home);
    db_entry_free(root);
    fsearch_filter_unref(loop_1);
    fsearch_filter_unref(loop_2);
}

static void
remove_recursively(const char *path) {
    if (g_file_test(path, G_FILE_TEST_IS_DIR)) {
        g_autoptr(GDir) dir = g_dir_open(path, 0, NULL);
        const char *name = NULL;
        while ((name = g_dir_read_name(dir))) {
            g_autofree char *child = g_build_filename(path, name, NULL);
            remove_recursively(child);
        }
    }
    g_assert_cmpint(g_remove(path), ==, 0);
}

// What happens to an index after it was loaded: it gets searched, and the results are shown with their paths
static void
use_store(FsearchDatabaseIndexStore *store) {
    fsearch_database_index_store_lock(store);
    for (uint32_t kind = 0; kind < 2; ++kind) {
        g_autoptr(FsearchDatabaseChunkedArray) entries =
            kind ? fsearch_database_index_store_get_files(store, DATABASE_INDEX_PROPERTY_NAME)
                 : fsearch_database_index_store_get_folders(store, DATABASE_INDEX_PROPERTY_NAME);
        if (!entries) {
            continue;
        }
        const uint32_t num_entries = fsearch_database_chunked_array_get_num_entries(entries);
        for (uint32_t i = 0; i < num_entries; ++i) {
            FsearchDatabaseEntry *entry = fsearch_database_chunked_array_get_entry(entries, i);
            g_autoptr(GString) path = db_entry_get_path_full(entry);
            g_assert_nonnull(path);
            db_entry_get_depth(entry);
        }
    }
    fsearch_database_index_store_unlock(store);
}

// Warnings about damaged files are fine
static void
allow_warnings(void) {
    g_log_set_always_fatal(G_LOG_FATAL_MASK | G_LOG_LEVEL_CRITICAL);
}

static void
test_index(void) {
    allow_warnings();
    g_autofree char *dir = g_dir_make_tmp("lsearch-test-robustness-XXXXXX", NULL);
    g_autofree char *root = g_build_filename(dir, "root", NULL);
    for (uint32_t i = 0; i < 12; ++i) {
        g_autofree char *folder = g_strdup_printf("%s/folder %u/%s", root, i / 3, i % 3 ? "nested/deep" : "other");
        g_assert_cmpint(g_mkdir_with_parents(folder, 0700), ==, 0);
        g_autofree char *file = g_strdup_printf("%s/file %u.txt", folder, i);
        g_assert_true(g_file_set_contents(file, "text", (gssize)(i % 5), NULL));
    }
    g_autoptr(FsearchDatabaseIncludeManager) includes = fsearch_database_include_manager_new();
    g_autoptr(FsearchDatabaseInclude) include = fsearch_database_include_new(root, TRUE, FALSE, FALSE, FALSE, 0);
    fsearch_database_include_manager_add(includes, include);
    g_autoptr(FsearchDatabaseExcludeManager) excludes = fsearch_database_exclude_manager_new();
    const FsearchDatabaseIndexPropertyFlags flags = DATABASE_INDEX_PROPERTY_FLAG_DEFAULT
                                                  | DATABASE_INDEX_PROPERTY_FLAG_OPTIONAL;
    FsearchDatabaseIndexStore *store = fsearch_database_index_store_new(includes, excludes, flags, NULL, NULL);
    fsearch_database_index_store_start(store, NULL);
    g_autofree char *path = g_build_filename(dir, "test.db", NULL);
    g_assert_true(fsearch_database_file_save(store, path));
    fsearch_database_index_store_unref(store);

    g_autofree char *contents = NULL;
    gsize len = 0;
    g_assert_true(g_file_get_contents(path, &contents, &len, NULL));

    g_autoptr(GRand) rand = g_rand_new_with_seed(2);
    uint32_t num_loaded = 0;
    for (uint32_t round = 0; round < 3000 * rounds_factor; ++round) {
        g_autoptr(GString) damaged = g_string_new_len(contents, (gssize)len);
        if (round > 0) {
            damage(rand, damaged);
        }
        g_test_message("round %u, %zu bytes", round, damaged->len);
        FILE *file = g_fopen(path, "wb");
        g_assert_cmpuint(fwrite(damaged->str, 1, damaged->len, file), ==, damaged->len);
        fclose(file);
        g_autoptr(FsearchDatabaseIndexStore) loaded = NULL;
        if (fsearch_database_file_load(path, NULL, &loaded, includes, excludes, NULL, NULL)) {
            use_store(loaded);
            ++num_loaded;
        }
        g_autoptr(FsearchDatabaseIncludeManager) loaded_includes = NULL;
        g_autoptr(FsearchDatabaseExcludeManager) loaded_excludes = NULL;
        FsearchDatabaseIndexPropertyFlags loaded_flags = 0;
        fsearch_database_file_load_config(path, &loaded_includes, &loaded_excludes, &loaded_flags);
        g_assert_cmpuint(num_loaded, >, 0);
    }
    g_test_message("%u damaged files were loaded", num_loaded);
    remove_recursively(dir);
}

static void
test_config(void) {
    allow_warnings();
    g_autoptr(FsearchConfig) config = calloc(1, sizeof(FsearchConfig));
    g_assert_true(config_load_default(config));
    g_assert_true(config_make_dir());
    g_assert_true(config_save(config));
    char dir[PATH_MAX] = "";
    config_build_dir(dir, sizeof(dir));
    g_autofree char *path = g_build_filename(dir, "lsearch.conf", NULL);
    g_autofree char *contents = NULL;
    gsize len = 0;
    g_assert_true(g_file_get_contents(path, &contents, &len, NULL));

    g_autoptr(GRand) rand = g_rand_new_with_seed(3);
    for (uint32_t round = 0; round < 1000 * rounds_factor; ++round) {
        g_autoptr(GString) damaged = g_string_new_len(contents, (gssize)len);
        damage(rand, damaged);
        g_test_message("round %u", round);
        g_assert_true(g_file_set_contents(path, damaged->str, (gssize)damaged->len, NULL));
        g_autoptr(FsearchConfig) loaded = calloc(1, sizeof(FsearchConfig));
        if (!config_load(loaded)) {
            g_assert_true(config_load_default(loaded));
        }
        g_autoptr(FsearchConfig) copy = config_copy(loaded);
        config_cmp(loaded, copy);
        g_assert_true(config_save(copy));
    }
}

static void
test_file_lists(void) {
    allow_warnings();
    static const char contents[] = "Filename,Size,Date Modified,Date Created,Attributes\r\n"
                                   "\"C:\\Folder\",,133000000000000000,133000000000000000,16\r\n"
                                   "\"C:\\Folder\\a \"\"quoted\"\".txt\",1234,133000000000000000,,32\r\n"
                                   "/unix/path/ü.txt,99999999999999999999,-5,0x10,0x20\n"
                                   "\"two\nlines\",1,2,3,4\n";
    g_autofree char *dir = g_dir_make_tmp("lsearch-test-robustness-XXXXXX", NULL);
    g_autofree char *path = g_build_filename(dir, "list.efu", NULL);
    g_autoptr(GRand) rand = g_rand_new_with_seed(4);
    for (uint32_t round = 0; round < 5000 * rounds_factor; ++round) {
        g_autoptr(GString) damaged = g_string_new_len(contents, sizeof(contents) - 1);
        if (round > 0) {
            damage(rand, damaged);
        }
        g_test_message("round %u", round);
        g_assert_true(g_file_set_contents(path, damaged->str, (gssize)damaged->len, NULL));
        g_autoptr(DynamicArray) folders = darray_new(1);
        g_autoptr(DynamicArray) files = darray_new(1);
        g_autoptr(GError) error = NULL;
        const bool res = fsearch_file_list_load(path,
                                                folders,
                                                files,
                                                DATABASE_INDEX_PROPERTY_FLAG_DEFAULT
                                                    | DATABASE_INDEX_PROPERTY_FLAG_CREATION_TIME,
                                                NULL,
                                                &error);
        g_assert_true(res == (error == NULL));
        DynamicArray *arrays[] = {files, folders};
        for (uint32_t i = 0; i < G_N_ELEMENTS(arrays); ++i) {
            for (uint32_t k = 0; k < darray_get_num_items(arrays[i]); ++k) {
                g_autoptr(GString) entry_path = db_entry_get_path_full(darray_get_item(arrays[i], k));
                g_assert_nonnull(entry_path);
            }
        }
        for (uint32_t i = 0; i < G_N_ELEMENTS(arrays); ++i) {
            for (uint32_t k = 0; k < darray_get_num_items(arrays[i]); ++k) {
                db_entry_free_no_unparent(darray_get_item(arrays[i], k));
            }
        }
    }
    remove_recursively(dir);
}

static void
test_bookmarks(void) {
    allow_warnings();
    g_autofree char *dir = g_dir_make_tmp("lsearch-test-robustness-XXXXXX", NULL);
    g_autofree char *path = g_build_filename(dir, "bookmarks", NULL);
    g_autoptr(GRand) rand = g_rand_new_with_seed(5);

    g_autofree char *contents = NULL;
    gsize len = 0;
    {
        g_autoptr(FsearchBookmarks) bookmarks = fsearch_bookmarks_new(path);
        for (uint32_t i = 0; i < 3; ++i) {
            g_autofree char *name = g_strdup_printf("Bookmark %u", i);
            g_autofree char *query = g_strdup("size:>1kb");
            const FsearchBookmark bookmark =
                {.name = name, .query = query, .filter = "Audio", .has_flags = true, .sort_by = "Size"};
            fsearch_bookmarks_append(bookmarks, &bookmark);
        }
        fsearch_bookmarks_set_start(bookmarks, FSEARCH_BOOKMARKS_START_BOOKMARK, 1);
        g_assert_true(g_file_get_contents(path, &contents, &len, NULL));
    }
    for (uint32_t round = 0; round < 2000 * rounds_factor; ++round) {
        g_autoptr(GString) damaged = g_string_new_len(contents, (gssize)len);
        damage(rand, damaged);
        g_test_message("round %u", round);
        g_assert_true(g_file_set_contents(path, damaged->str, (gssize)damaged->len, NULL));
        g_autoptr(FsearchBookmarks) bookmarks = fsearch_bookmarks_new(path);
        const uint32_t num = fsearch_bookmarks_get_num(bookmarks);
        for (uint32_t i = 0; i < num; ++i) {
            const FsearchBookmark *bookmark = fsearch_bookmarks_get(bookmarks, i);
            g_assert_nonnull(bookmark);
            g_assert_nonnull(bookmark->name);
        }
        fsearch_bookmarks_get_start_search(bookmarks);
    }
    remove_recursively(dir);
}

static void
test_images(void) {
    allow_warnings();
    g_autofree char *dir = g_dir_make_tmp("lsearch-test-robustness-XXXXXX", NULL);
    static const char *const types[] = {"png", "jpeg", "bmp", "ico", "tiff"};
    g_autoptr(GRand) rand = g_rand_new_with_seed(6);
    g_autoptr(GdkPixbuf) image = gdk_pixbuf_new(GDK_COLORSPACE_RGB, FALSE, 8, 40, 30);
    gdk_pixbuf_fill(image, 0x3366CCFF);
    for (uint32_t type = 0; type < G_N_ELEMENTS(types); ++type) {
        g_autofree char *buffer = NULL;
        gsize len = 0;
        // Not every format is installed everywhere
        if (!gdk_pixbuf_save_to_buffer(image, &buffer, &len, types[type], NULL, NULL)) {
            continue;
        }
        g_autofree char *path = g_strdup_printf("%s/image.%s", dir, types[type]);
        for (uint32_t round = 0; round < 300 * rounds_factor; ++round) {
            g_autoptr(GString) damaged = g_string_new_len(buffer, (gssize)len);
            if (round > 0) {
                damage(rand, damaged);
            }
            g_test_message("%s, round %u", types[type], round);
            g_assert_true(g_file_set_contents(path, damaged->str, (gssize)damaged->len, NULL));
            const int fd = g_open(path, O_RDONLY, 0);
            FsearchMediaInfo info = {};
            fsearch_media_info_read_image(&info, fd);
            close(fd);
            fsearch_media_info_clear(&info);
            g_autoptr(GdkPixbuf) loaded = fsearch_image_load(path, 32, NULL);
            if (round == 0) {
                g_assert_nonnull(loaded);
            }
            if (loaded) {
                g_assert_cmpint(gdk_pixbuf_get_width(loaded), <=, 32);
                g_assert_cmpint(gdk_pixbuf_get_height(loaded), <=, 32);
            }
        }
    }
    remove_recursively(dir);
}

static void
test_advanced_search(void) {
    static const char *const words[] = {"", " ", "a b", "\"", "\\", "ext:", "(x)", "a | b", "!", "ü", ";", "/a b/c", "*.txt"};
    g_autoptr(GRand) rand = g_rand_new_with_seed(7);
    g_autoptr(FsearchFilterManager) filters = fsearch_filter_manager_new();
    for (uint32_t round = 0; round < 3000 * rounds_factor; ++round) {
#define WORD pick(rand, words, G_N_ELEMENTS(words))
        g_autoptr(GString) term = g_string_new(NULL);
        fsearch_advanced_search_add(term, WORD);
        fsearch_advanced_search_add_phrase(term, WORD);
        fsearch_advanced_search_add_any(term, WORD);
        fsearch_advanced_search_add_none(term, WORD);
        fsearch_advanced_search_add_function(term, "content:", WORD);
        fsearch_advanced_search_add_range(term, "size:", WORD, WORD, g_rand_boolean(rand) ? "kb" : NULL);
        fsearch_advanced_search_add_folder(term, WORD, g_rand_boolean(rand));
#undef WORD
        g_test_message("round %u: %s", round, term->str);
        g_autoptr(FsearchQuery) query = fsearch_query_new(term->str, NULL, filters, 0, "test");
        g_assert_nonnull(query);
    }
}

int
main(int argc, char *argv[]) {
    setlocale(LC_ALL, "");
    g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);
    const char *rounds = g_getenv("LSEARCH_TEST_ROUNDS");
    if (rounds) {
        rounds_factor = MAX(1, (uint32_t)atoi(rounds));
    }
    g_test_add_func("/LSearch/robustness/queries", test_queries);
    g_test_add_func("/LSearch/robustness/index", test_index);
    g_test_add_func("/LSearch/robustness/config", test_config);
    g_test_add_func("/LSearch/robustness/file_lists", test_file_lists);
    g_test_add_func("/LSearch/robustness/bookmarks", test_bookmarks);
    g_test_add_func("/LSearch/robustness/images", test_images);
    g_test_add_func("/LSearch/robustness/advanced_search", test_advanced_search);
    return g_test_run();
}
