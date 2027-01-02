/*
 * End-to-end index tests on a real file system: scan a folder, change it on disk and wait until live monitoring
 * has brought the index up to date.
 *
 * The files are created below $TMPDIR, so the same test covers any file system:
 *     TMPDIR=/mnt/btrfs build/src/tests/test_file_system
 */

#include "fsearch_run_history.h"
#include "fsearch_database.h"
#include "fsearch_database_exclude_manager.h"
#include "fsearch_database_include.h"
#include "fsearch_database_include_manager.h"
#include "fsearch_filter_manager.h"
#include "fsearch_query.h"

#include <fcntl.h>
#include <gio/gio.h>
#include <glib.h>
#include <glib/gstdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <utime.h>

#define VIEW_ID 1
#define SIGNAL_TIMEOUT_SECONDS 10
#define UPDATE_TIMEOUT_SECONDS 15

typedef struct {
    char *dir;     // removed after the test
    char *root;    // the indexed folder
    char *db_path; // outside of the indexed folder, so that saving it doesn't trigger updates
    FsearchDatabaseIncludeManager *includes;
    FsearchDatabaseExcludeManager *excludes;
    FsearchFilterManager *filters;
    FsearchDatabaseIndexPropertyFlags index_flags;
    FsearchDatabase *db;

    GMainLoop *loop;
    FsearchDatabaseSearchInfo *search_info;
    FsearchDatabaseEntryInfo *item_info;
} Fixture;

static gboolean
on_signal_timeout(gpointer user_data) {
    g_error("Timed out while waiting for the database");
    return G_SOURCE_REMOVE;
}

static void
on_search_finished(FsearchDatabase *db, guint id, FsearchDatabaseSearchInfo *info, gpointer user_data) {
    Fixture *f = user_data;
    g_clear_pointer(&f->search_info, fsearch_database_search_info_unref);
    f->search_info = fsearch_database_search_info_ref(info);
    g_main_loop_quit(f->loop);
}

static void
on_item_info_ready(FsearchDatabase *db, guint id, guint idx, FsearchDatabaseEntryInfo *info, gpointer user_data) {
    Fixture *f = user_data;
    g_clear_pointer(&f->item_info, fsearch_database_entry_info_unref);
    f->item_info = info ? fsearch_database_entry_info_ref(info) : NULL;
    g_main_loop_quit(f->loop);
}

static void
on_database_ready(FsearchDatabase *db, gpointer info, gpointer user_data) {
    Fixture *f = user_data;
    g_main_loop_quit(f->loop);
}

static void
run_work(Fixture *f, FsearchDatabaseWork *work) {
    const guint timeout_id = g_timeout_add_seconds(SIGNAL_TIMEOUT_SECONDS, on_signal_timeout, NULL);
    fsearch_database_queue_work(f->db, work);
    g_main_loop_run(f->loop);
    g_source_remove(timeout_id);
}

static uint32_t
search(Fixture *f, const char *term) {
    g_autoptr(FsearchQuery) query = fsearch_query_new(term, NULL, f->filters, 0, "test");
    g_autoptr(FsearchDatabaseWork) work = fsearch_database_work_new_search(VIEW_ID,
                                                                           query,
                                                                           DATABASE_INDEX_PROPERTY_NAME,
                                                                           FSEARCH_SORT_DIRECTION_ASCENDING);
    run_work(f, work);
    return fsearch_database_search_info_get_num_entries(f->search_info);
}

// The index is updated a moment after the change on disk, so repeat the search until it has the expected result.
static void
wait_for_count(Fixture *f, const char *term, uint32_t expected) {
    const gint64 end = g_get_monotonic_time() + UPDATE_TIMEOUT_SECONDS * G_USEC_PER_SEC;
    uint32_t count = search(f, term);
    while (count != expected && g_get_monotonic_time() < end) {
        g_usleep(50 * 1000);
        count = search(f, term);
    }
    if (count != expected) {
        g_error("\"%s\": expected %u results, got %u", term, expected, count);
    }
}

static char *
path_in_root(Fixture *f, const char *relative_path) {
    return g_build_filename(f->root, relative_path, NULL);
}

static void
write_file(Fixture *f, const char *relative_path, size_t size) {
    g_autofree char *path = path_in_root(f, relative_path);
    g_autofree char *data = g_malloc0(size + 1);
    // Not g_file_set_contents(): it writes to a temporary file first and renames it
    FILE *file = g_fopen(path, "w");
    g_assert_nonnull(file);
    g_assert_cmpuint(fwrite(data, 1, size, file), ==, size);
    g_assert_cmpint(fclose(file), ==, 0);
}

static void
make_folder(Fixture *f, const char *relative_path) {
    g_autofree char *path = path_in_root(f, relative_path);
    g_assert_cmpint(g_mkdir_with_parents(path, 0700), ==, 0);
}

static void
move(Fixture *f, const char *relative_source, const char *relative_dest) {
    g_autofree char *source = path_in_root(f, relative_source);
    g_autofree char *dest = path_in_root(f, relative_dest);
    g_assert_cmpint(g_rename(source, dest), ==, 0);
}

static void
remove_recursively(const char *path) {
    if (g_file_test(path, G_FILE_TEST_IS_DIR) && !g_file_test(path, G_FILE_TEST_IS_SYMLINK)) {
        g_autoptr(GDir) dir = g_dir_open(path, 0, NULL);
        g_assert_nonnull(dir);
        const char *name = NULL;
        while ((name = g_dir_read_name(dir))) {
            g_autofree char *child = g_build_filename(path, name, NULL);
            remove_recursively(child);
        }
    }
    g_assert_cmpint(g_remove(path), ==, 0);
}

static void
remove_in_root(Fixture *f, const char *relative_path) {
    g_autofree char *path = path_in_root(f, relative_path);
    remove_recursively(path);
}

// Path of the only entry that matches the term
static char *
get_path(Fixture *f, const char *term) {
    g_assert_cmpuint(search(f, term), ==, 1);
    g_autoptr(FsearchDatabaseWork) work =
        fsearch_database_work_new_get_item_info(VIEW_ID, 0, FSEARCH_DATABASE_ENTRY_INFO_FLAG_ALL);
    run_work(f, work);
    g_assert_nonnull(f->item_info);
    return g_strdup(fsearch_database_entry_info_get_path_full(f->item_info)->str);
}

static off_t
get_size(Fixture *f, const char *term) {
    g_autofree char *path = get_path(f, term);
    return fsearch_database_entry_info_get_size(f->item_info);
}

static void
wait_for_size(Fixture *f, const char *term, off_t expected) {
    const gint64 end = g_get_monotonic_time() + UPDATE_TIMEOUT_SECONDS * G_USEC_PER_SEC;
    off_t size = get_size(f, term);
    while (size != expected && g_get_monotonic_time() < end) {
        g_usleep(50 * 1000);
        size = get_size(f, term);
    }
    g_assert_cmpint(size, ==, expected);
}

static int64_t
get_atime(Fixture *f, const char *term) {
    g_autofree char *path = get_path(f, term);
    return fsearch_database_entry_info_get_atime(f->item_info);
}

// Without an index file the load fails, which makes the database scan the folders. That's also what happens in the app
// on its first start.
static void
open_database(Fixture *f, const char *ready_signal) {
    f->db = fsearch_database_new(g_file_new_for_path(f->db_path), f->includes, f->excludes, f->index_flags);
    g_signal_connect(f->db, "search-finished", G_CALLBACK(on_search_finished), f);
    g_signal_connect(f->db, "item-info-ready", G_CALLBACK(on_item_info_ready), f);

    const gulong ready_handler = g_signal_connect(f->db, ready_signal, G_CALLBACK(on_database_ready), f);
    g_autoptr(FsearchDatabaseWork) work = fsearch_database_work_new_load();
    run_work(f, work);
    g_signal_handler_disconnect(f->db, ready_handler);
}

static void
set_up(Fixture *f, gconstpointer user_data) {
    g_autoptr(GError) error = NULL;
    f->dir = g_dir_make_tmp("lsearch-test-fs-XXXXXX", &error);
    g_assert_no_error(error);
    f->root = g_build_filename(f->dir, "root", NULL);
    f->db_path = g_build_filename(f->dir, "test.db", NULL);
    f->loop = g_main_loop_new(NULL, FALSE);

    make_folder(f, "docs/deep/deeper");
    make_folder(f, "music");
    write_file(f, "docs/report.txt", 100);
    write_file(f, "docs/deep/notes.txt", 10);
    write_file(f, "docs/deep/deeper/übung.txt", 1);
    write_file(f, "music/song.ogg", 1000);

    f->includes = fsearch_database_include_manager_new();
    const gboolean monitor = GPOINTER_TO_INT(user_data);
    g_autoptr(FsearchDatabaseInclude) include = fsearch_database_include_new(f->root, TRUE, FALSE, monitor, FALSE, 0);
    fsearch_database_include_manager_add(f->includes, include);
    f->excludes = fsearch_database_exclude_manager_new();
    f->filters = fsearch_filter_manager_new_with_defaults();

    f->index_flags = DATABASE_INDEX_PROPERTY_FLAG_DEFAULT;
    open_database(f, "scan-finished");
}

static void
tear_down(Fixture *f, gconstpointer user_data) {
    // Saves the index, so the folder must still exist
    g_clear_object(&f->db);
    g_clear_pointer(&f->search_info, fsearch_database_search_info_unref);
    g_clear_pointer(&f->item_info, fsearch_database_entry_info_unref);
    g_clear_pointer(&f->filters, fsearch_filter_manager_unref);
    g_clear_object(&f->includes);
    g_clear_object(&f->excludes);
    g_clear_pointer(&f->loop, g_main_loop_unref);
    remove_recursively(f->dir);
    g_clear_pointer(&f->dir, g_free);
    g_clear_pointer(&f->root, g_free);
    g_clear_pointer(&f->db_path, g_free);
}

static void
assert_shown(Fixture *f, const char *expected);

static void
test_scan(Fixture *f, gconstpointer user_data) {
    g_assert_cmpuint(search(f, "file:"), ==, 4);
    // docs, deep, deeper, music and the indexed folder itself
    g_assert_cmpuint(search(f, "folder:"), ==, 5);
    g_assert_cmpuint(search(f, "übung"), ==, 1);
    g_assert_cmpint(get_size(f, "song.ogg"), ==, 1000);
    // A folder is as big as everything below it
    g_assert_cmpint(get_size(f, "folder: exact:docs"), ==, 111);
}

static void
test_create(Fixture *f, gconstpointer user_data) {
    write_file(f, "music/new.ogg", 500);
    wait_for_count(f, "new.ogg", 1);
    wait_for_size(f, "new.ogg", 500);
    wait_for_size(f, "folder: exact:music", 1500);

    // Files which are created right after their folder must not get lost
    make_folder(f, "docs/a/b/c");
    write_file(f, "docs/a/b/c/nested.txt", 5);
    wait_for_count(f, "nested.txt", 1);
    wait_for_size(f, "folder: exact:docs", 116);
}

// Like wait_for_count, but without searching again: the results have to follow the changes on their own
static void
wait_for_live_count(Fixture *f, uint32_t expected) {
    const gint64 end = g_get_monotonic_time() + UPDATE_TIMEOUT_SECONDS * G_USEC_PER_SEC;
    uint32_t count = 0;
    while (g_get_monotonic_time() < end) {
        g_autoptr(FsearchDatabaseSearchInfo) info = NULL;
        if (fsearch_database_try_get_search_info(f->db, VIEW_ID, &info) == FSEARCH_RESULT_SUCCESS) {
            count = fsearch_database_search_info_get_num_entries(info);
            if (count == expected) {
                return;
            }
        }
        g_usleep(50 * 1000);
    }
    g_error("expected %u live results, got %u", expected, count);
}

static void
test_live_results(Fixture *f, gconstpointer user_data) {
    g_assert_cmpuint(search(f, "live"), ==, 0);
    write_file(f, "docs/live.txt", 1);
    wait_for_live_count(f, 1);
    remove_in_root(f, "docs/live.txt");
    wait_for_live_count(f, 0);

    // Those results change although nothing happens to the folders themselves
    g_assert_cmpuint(search(f, "child:live"), ==, 0);
    write_file(f, "docs/live.txt", 1);
    wait_for_live_count(f, 1);
    write_file(f, "music/live.txt", 1);
    wait_for_live_count(f, 2);
    move(f, "docs/live.txt", "music/live_2.txt");
    wait_for_live_count(f, 1);

    // Results which didn't fit before take the place of the removed ones
    g_assert_cmpuint(search(f, "live count:1"), ==, 1);
    write_file(f, "docs/live.txt", 1);
    write_file(f, "docs/live_3.txt", 1);
    g_assert_cmpuint(search(f, "live_ count:1"), ==, 1);
    remove_in_root(f, "music/live_2.txt");
    remove_in_root(f, "docs/live_3.txt");
    wait_for_live_count(f, 0);
}

static void
write_text(Fixture *f, const char *relative_path, const char *text) {
    g_autofree char *path = path_in_root(f, relative_path);
    FILE *file = g_fopen(path, "w");
    g_assert_nonnull(file);
    g_assert_cmpint(fputs(text, file), >=, 0);
    g_assert_cmpint(fclose(file), ==, 0);
}

// The first results of a search for something in the files are always incomplete, the others are added on their own
static void
assert_content_results(Fixture *f, const char *term, uint32_t expected) {
    search(f, term);
    wait_for_live_count(f, expected);
    // Nothing else may be added or removed at the end
    const gint64 end = g_get_monotonic_time() + UPDATE_TIMEOUT_SECONDS * G_USEC_PER_SEC;
    bool is_complete = false;
    while (!is_complete && g_get_monotonic_time() < end) {
        g_autoptr(FsearchDatabaseSearchInfo) info = NULL;
        if (fsearch_database_try_get_search_info(f->db, VIEW_ID, &info) == FSEARCH_RESULT_SUCCESS) {
            is_complete = fsearch_database_search_info_get_is_complete(info);
        }
        g_usleep(10 * 1000);
    }
    g_assert_true(is_complete);
    wait_for_live_count(f, expected);
}

static void
test_duplicates(Fixture *f, gconstpointer user_data) {
    write_file(f, "music/Report.txt", 100);
    write_file(f, "music/report.pdf", 100);
    write_file(f, "music/ÜBUNG.txt", 10);
    wait_for_count(f, "file:", 7);

    search(f, "dupe:");
    assert_shown(f, "name\nReport.txt\nreport.txt\nÜBUNG.txt\nübung.txt\n");
    search(f, "case:dupe:");
    assert_shown(f, "name\n");
    search(f, "file:namepartdupe: report");
    assert_shown(f, "name\nreport.pdf\nReport.txt\nreport.txt\n");
    search(f, "file:sizedupe:");
    assert_shown(f, "name\nnotes.txt\nreport.pdf\nReport.txt\nreport.txt\nÜBUNG.txt\n");
    // Everything has to be the same
    search(f, "dupe: sizedupe:");
    assert_shown(f, "name\nReport.txt\nreport.txt\n");
    // Only among the other results
    g_assert_cmpuint(search(f, "sizedupe: ext:pdf"), ==, 0);
    g_assert_cmpuint(search(f, "namepartdupe: report count:2"), ==, 2);
    search(f, "file: !sizedupe:");
    assert_shown(f, "name\nsong.ogg\nübung.txt\n");
    search(f, "ext:txt !dupe:");
    assert_shown(f, "name\nnotes.txt\n");

    const char *paths[] = {"docs/report.txt", "music/report.pdf", "music/song.ogg"};
    for (uint32_t i = 0; i < G_N_ELEMENTS(paths); ++i) {
        g_autofree char *path = path_in_root(f, paths[i]);
        const struct utimbuf times = {.actime = 1000, .modtime = i < 2 ? 1000 : 2000};
        g_assert_cmpint(g_utime(path, (struct utimbuf *)&times), ==, 0);
    }
    wait_for_count(f, "dm:1970 dmdupe:", 2);

    // The results follow the changes
    g_assert_cmpuint(search(f, "dupe:"), ==, 4);
    remove_in_root(f, "music/Report.txt");
    wait_for_live_count(f, 2);
    write_file(f, "docs/deep/song.ogg", 1);
    wait_for_live_count(f, 4);
}

static void
on_search_progress(FsearchDatabase *db, guint id, guint num_read, guint num_files, gpointer user_data) {
    g_assert_cmpuint(num_read, <=, num_files);
    if (num_files == 0) {
        g_main_loop_quit(user_data);
    }
}

static void
test_content(Fixture *f, gconstpointer user_data) {
    write_text(f, "docs/one.txt", "red green\n");
    write_text(f, "docs/two.txt", "green blue\n");
    write_text(f, "music/three.log", "blue\n");
    wait_for_count(f, "three.log", 1);
    wait_for_count(f, "file:", 7);

    assert_content_results(f, "content:green", 2);
    assert_content_results(f, "content:GREEN ext:txt", 2);
    assert_content_results(f, "content:green content:blue", 1);
    assert_content_results(f, "content:red | content:blue", 3);
    assert_content_results(f, "content:\"red green\"", 1);
    assert_content_results(f, "regex:content:\"^blue$\"", 1);
    assert_content_results(f, "content:nothing", 0);
    assert_content_results(f, "ext:log !content:green", 1);
    // Folders are no files, so they don't contain it either
    assert_content_results(f, "file: !content:green", 5);
    assert_content_results(f, "folder: child:content:blue", 2);
    assert_content_results(f, "folder: child:(content:blue content:green)", 1);
    assert_content_results(f, "content:blue count:1", 1);
    // Without the text there's nothing to look for
    assert_content_results(f, "file:content:", 7);

    // The results follow the changes
    assert_content_results(f, "content:green", 2);
    write_text(f, "music/four.txt", "green");
    wait_for_live_count(f, 3);
    write_text(f, "music/four.txt", "something else");
    wait_for_live_count(f, 2);
    write_text(f, "music/three.log", "blue, green, yellow\n");
    wait_for_live_count(f, 3);
    remove_in_root(f, "docs/one.txt");
    wait_for_live_count(f, 2);
    move(f, "docs/two.txt", "music/two.txt");
    wait_for_live_count(f, 2);
    assert_shown(f, "name\nthree.log\ntwo.txt\n");
}

static void
write_png(Fixture *f, const char *relative_path, uint8_t width, uint8_t height) {
    uint8_t data[] = "\x89PNG\r\n\x1A\n\0\0\0\rIHDR\0\0\0\0\0\0\0\0\x08\x02\0\0\0";
    data[19] = width;
    data[23] = height;
    g_autofree char *path = path_in_root(f, relative_path);
    g_assert_true(g_file_set_contents(path, (const char *)data, sizeof(data), NULL));
}

static void
test_media(Fixture *f, gconstpointer user_data) {
    write_png(f, "docs/wide.png", 200, 100);
    write_png(f, "docs/high.png", 100, 200);
    write_png(f, "docs/same.png", 50, 50);
    write_text(f, "docs/time.log", "it is 10:30:15 now: see http://example.org/a:b");
    wait_for_count(f, "ext:png", 3);
    wait_for_count(f, "time.log", 1);

    assert_content_results(f, "width:200", 1);
    assert_content_results(f, "width:>50", 2);
    assert_content_results(f, "width:>=50", 3);
    assert_content_results(f, "width:<100", 1);
    assert_content_results(f, "width:<=100 height:100..200", 1);
    assert_content_results(f, "width:x", 0);
    assert_content_results(f, "ext:png width:", 3);
    assert_content_results(f, "dimensions:200x100 | dimensions:50X50", 2);
    assert_content_results(f, "ext:png !dimensions:200x100", 2);
    assert_content_results(f, "dimensions:200", 0);
    assert_content_results(f, "orientation:landscape", 1);
    assert_content_results(f, "orientation:Portrait width:100", 1);
    assert_content_results(f, "orientation:square", 1);
    assert_content_results(f, "orientation:round", 0);
    assert_content_results(f, "bitdepth:24", 3);
    assert_content_results(f, "artist:x", 0);

    // Minimal systems don't have the database of file types (shared-mime-info)
    g_autofree char *png_type = g_content_type_guess("image.png", NULL, 0, NULL);
    if (g_content_type_equals(png_type, "image/png")) {
        assert_content_results(f, "contenttype:image", 3);
        assert_content_results(f, "contenttype:IMAGE/png wide", 1);
        assert_content_results(f, "contenttype:*/png", 3);
        assert_content_results(f, "exact:contenttype:image", 0);
        assert_content_results(f, "regex:contenttype:^image/p", 3);
        assert_content_results(f, "contenttype:directory", 5);
    }
    else {
        g_test_message("contenttype: not tested, shared-mime-info is not installed");
    }

    // Colons don't end the text
    assert_content_results(f, "content:10:30:15", 1);
    assert_content_results(f, "content:now: log", 1);
    assert_content_results(f, "content:http://example.org/a:b", 1);
    assert_content_results(f, "content:10:31", 0);
}

static void
test_content_cancel(Fixture *f, gconstpointer user_data) {
    g_signal_connect(f->db, "search-progress", G_CALLBACK(on_search_progress), f->loop);

    g_autoptr(FsearchQuery) query = fsearch_query_new("content:cancelled", NULL, f->filters, 0, "test");
    g_autoptr(FsearchDatabaseWork) work = fsearch_database_work_new_search(VIEW_ID,
                                                                           query,
                                                                           DATABASE_INDEX_PROPERTY_NAME,
                                                                           FSEARCH_SORT_DIRECTION_ASCENDING);
    run_work(f, work);
    g_assert_false(fsearch_database_search_info_get_is_complete(f->search_info));
    fsearch_database_work_cancel(work);
    const guint timeout_id = g_timeout_add_seconds(SIGNAL_TIMEOUT_SECONDS, on_signal_timeout, NULL);
    g_main_loop_run(f->loop);

    g_autoptr(FsearchDatabaseSearchInfo) info = NULL;
    while (fsearch_database_try_get_search_info(f->db, VIEW_ID, &info) != FSEARCH_RESULT_SUCCESS) {
        g_usleep(10 * 1000);
    }
    g_assert_false(fsearch_database_search_info_get_is_complete(info));

    // The next search isn't affected
    search(f, "content:other");
    g_main_loop_run(f->loop);
    g_source_remove(timeout_id);
    g_clear_pointer(&info, fsearch_database_search_info_unref);
    while (fsearch_database_try_get_search_info(f->db, VIEW_ID, &info) != FSEARCH_RESULT_SUCCESS) {
        g_usleep(10 * 1000);
    }
    g_assert_true(fsearch_database_search_info_get_is_complete(info));

    // Closing the database doesn't wait until everything is read
    search(f, "content:closed");
}

static void
test_rename_unmonitored(Fixture *f, gconstpointer user_data) {
    g_assert_cmpuint(search(f, "report.txt | notes.txt"), ==, 2);
    // Two files swap their names, and a folder gets a new one
    move(f, "docs/report.txt", "tmp");
    move(f, "docs/deep/notes.txt", "docs/report.txt");
    move(f, "tmp", "docs/deep/notes.txt");
    move(f, "docs/deep", "docs/low");
    const char *old_paths[] = {"docs/deep/notes.txt", "docs/report.txt", "docs/deep"};
    const char *new_paths[] = {"docs/report.txt", "docs/deep/notes.txt", "docs/low"};
    g_autoptr(DynamicArray) old_items = darray_new_full(3, g_free);
    g_autoptr(DynamicArray) new_items = darray_new_full(3, g_free);
    for (uint32_t i = 0; i < 3; ++i) {
        darray_add_item(old_items, path_in_root(f, old_paths[i]));
        darray_add_item(new_items, path_in_root(f, new_paths[i]));
    }
    // It doesn't matter if something is reported twice
    for (uint32_t i = 0; i < 2; ++i) {
        g_autoptr(FsearchDatabaseWork) work = fsearch_database_work_new_notify_items_renamed(old_items, new_items);
        fsearch_database_queue_work(f->db, work);
    }
    wait_for_count(f, "folder: exact:low", 1);
    g_assert_cmpuint(search(f, "folder: exact:deep"), ==, 0);
    g_assert_cmpuint(search(f, "report.txt"), ==, 1);
    g_assert_cmpuint(search(f, "notes.txt"), ==, 1);
    g_autofree char *path = get_path(f, "notes.txt");
    g_autofree char *expected_path = path_in_root(f, "docs/low/notes.txt");
    g_assert_cmpstr(path, ==, expected_path);
    g_assert_cmpint(get_size(f, "report.txt"), ==, 10);
    g_assert_cmpint(get_size(f, "notes.txt"), ==, 100);
    g_assert_cmpint(get_size(f, "folder: exact:docs"), ==, 111);
}

static void
test_modify(Fixture *f, gconstpointer user_data) {
    write_file(f, "docs/report.txt", 4321);
    wait_for_size(f, "report.txt", 4321);
    wait_for_size(f, "folder: exact:docs", 4332);
}

static void
test_folder_attributes(Fixture *f, gconstpointer user_data) {
    // Touching a folder must not replace its size with the size of the directory itself
    g_autofree char *docs = path_in_root(f, "docs");
    // 2001-09-09
    const struct timespec times[2] = {{.tv_sec = 1000000000}, {.tv_sec = 1000000000}};
    g_assert_cmpint(utimensat(AT_FDCWD, docs, times, 0), ==, 0);
    wait_for_count(f, "folder: exact:docs dm:2001", 1);
    g_assert_cmpint(get_size(f, "folder: exact:docs"), ==, 111);
}

static void
test_move(Fixture *f, gconstpointer user_data) {
    move(f, "docs/report.txt", "music/renamed.txt");
    wait_for_count(f, "report.txt", 0);
    wait_for_count(f, "renamed.txt", 1);
    g_autofree char *file_path = get_path(f, "renamed.txt");
    g_autofree char *expected_file_path = path_in_root(f, "music/renamed.txt");
    g_assert_cmpstr(file_path, ==, expected_file_path);
    wait_for_size(f, "folder: exact:docs", 11);
    wait_for_size(f, "folder: exact:music", 1100);

    // Everything below a moved folder has to move with it
    move(f, "docs/deep", "music/moved");
    wait_for_count(f, "folder: exact:deep", 0);
    wait_for_count(f, "folder: exact:moved", 1);
    wait_for_count(f, "notes.txt", 1);
    g_autofree char *nested_path = get_path(f, "notes.txt");
    g_autofree char *expected_nested_path = path_in_root(f, "music/moved/notes.txt");
    g_assert_cmpstr(nested_path, ==, expected_nested_path);

    // Changes below the moved folder are still noticed
    write_file(f, "music/moved/deeper/late.txt", 1);
    wait_for_count(f, "late.txt", 1);
}

static void
test_delete(Fixture *f, gconstpointer user_data) {
    remove_in_root(f, "music/song.ogg");
    wait_for_count(f, "song.ogg", 0);
    wait_for_size(f, "folder: exact:music", 0);

    remove_in_root(f, "docs/deep");
    wait_for_count(f, "file:", 1);
    wait_for_count(f, "folder:", 3);
    wait_for_size(f, "folder: exact:docs", 100);
}

// The same names are files and folders in quick succession, so many events are about something else than what is there when
// they are processed
static void
test_file_and_folder_with_same_name(Fixture *f, gconstpointer user_data) {
    g_autoptr(GRand) rand = g_rand_new_with_seed(1);
    for (uint32_t i = 0; i < 40000; ++i) {
        g_autofree char *name = g_strdup_printf("%d", g_rand_int_range(rand, 0, 50));
        g_autofree char *other_name = g_strdup_printf("%d", g_rand_int_range(rand, 0, 50));
        g_autofree char *path = path_in_root(f, name);
        g_autofree char *other_path = path_in_root(f, other_name);
        switch (g_rand_int_range(rand, 0, 5)) {
        case 0: {
            const int fd = open(path, O_CREAT | O_WRONLY, 0644);
            if (fd != -1) {
                close(fd);
            }
            break;
        }
        case 1:
            unlink(path);
            break;
        case 2:
            mkdir(path, 0755);
            break;
        case 3:
            rmdir(path);
            break;
        default:
            rename(path, other_path);
        }
    }
    uint32_t num_files = 4;
    uint32_t num_folders = 5;
    for (uint32_t i = 0; i < 50; ++i) {
        g_autofree char *name = g_strdup_printf("%u", i);
        g_autofree char *path = path_in_root(f, name);
        num_files += g_file_test(path, G_FILE_TEST_IS_REGULAR);
        num_folders += g_file_test(path, G_FILE_TEST_IS_DIR);
    }
    wait_for_count(f, "file:", num_files);
    wait_for_count(f, "folder:", num_folders);
}

static void
test_save_and_load(Fixture *f, gconstpointer user_data) {
    // Disposing the database saves it
    g_clear_object(&f->db);
    // The folder isn't monitored, so it isn't scanned after loading and this file must come from the index
    remove_in_root(f, "music/song.ogg");
    open_database(f, "load-finished");

    g_assert_cmpuint(search(f, "file:"), ==, 4);
    g_assert_cmpuint(search(f, "folder:"), ==, 5);
    g_assert_cmpint(get_size(f, "song.ogg"), ==, 1000);
}

static void
check_metadata(Fixture *f, const char *term, int64_t expected_permissions) {
    g_autofree char *path = get_path(f, term);
    struct statx stx;
    g_assert_cmpint(statx(AT_FDCWD, path, AT_SYMLINK_NOFOLLOW, STATX_BTIME, &stx), ==, 0);
    const int64_t creation_time = stx.stx_mask & STATX_BTIME ? stx.stx_btime.tv_sec : 0;
    g_assert_cmpint(fsearch_database_entry_info_get_creation_time(f->item_info), ==, creation_time);
    g_assert_cmpint(fsearch_database_entry_info_get_owner(f->item_info), ==, getuid());
    g_assert_cmpint(fsearch_database_entry_info_get_permissions(f->item_info), ==, expected_permissions);
}

static void
test_index_flags(Fixture *f, gconstpointer user_data) {
    g_autofree char *song = path_in_root(f, "music/song.ogg");
    // 2001-09-09
    const struct timespec times[2] = {{.tv_sec = 1000000000}, {.tv_nsec = UTIME_OMIT}};
    g_assert_cmpint(utimensat(AT_FDCWD, song, times, 0), ==, 0);
    g_autofree char *report = path_in_root(f, "docs/report.txt");
    g_assert_cmpint(chmod(report, 0640), ==, 0);
    g_assert_cmpint(get_atime(f, "song.ogg"), ==, -1);

    // An index file with other properties than the configured ones has to be replaced by a new scan
    g_clear_object(&f->db);
    f->index_flags |= DATABASE_INDEX_PROPERTY_FLAG_OPTIONAL;
    open_database(f, "scan-finished");
    g_assert_cmpint(get_atime(f, "song.ogg"), ==, 1000000000);
    g_assert_cmpint(get_size(f, "song.ogg"), ==, 1000);

    // This time it's the right one
    g_clear_object(&f->db);
    remove_in_root(f, "music/song.ogg");
    open_database(f, "load-finished");
    g_assert_cmpint(get_atime(f, "song.ogg"), ==, 1000000000);
    check_metadata(f, "report.txt", 0640);

    // The preferences change the properties of a running database
    g_autoptr(FsearchDatabaseWork) work =
        fsearch_database_work_new_scan(f->includes, f->excludes, DATABASE_INDEX_PROPERTY_FLAG_DEFAULT);
    const gulong handler = g_signal_connect(f->db, "scan-finished", G_CALLBACK(on_database_ready), f);
    run_work(f, work);
    g_signal_handler_disconnect(f->db, handler);
    g_assert_cmpint(get_atime(f, "report.txt"), ==, -1);
}

static void
wait_for_permissions(Fixture *f, const char *term, int64_t expected) {
    const gint64 end = g_get_monotonic_time() + UPDATE_TIMEOUT_SECONDS * G_USEC_PER_SEC;
    int64_t permissions = -1;
    while (permissions != expected && g_get_monotonic_time() < end) {
        g_autofree char *path = get_path(f, term);
        permissions = fsearch_database_entry_info_get_permissions(f->item_info);
        g_usleep(20 * 1000);
    }
    g_assert_cmpint(permissions, ==, expected);
}

// All optional properties, from a scan and from live updates
static void
test_metadata(Fixture *f, gconstpointer user_data) {
    g_clear_object(&f->db);
    f->index_flags |= DATABASE_INDEX_PROPERTY_FLAG_OPTIONAL;
    g_autofree char *song = path_in_root(f, "music/song.ogg");
    g_autofree char *music = path_in_root(f, "music");
    g_assert_cmpint(chmod(song, 0640), ==, 0);
    g_assert_cmpint(chmod(music, 01750), ==, 0);
    open_database(f, "scan-finished");
    check_metadata(f, "song.ogg", 0640);
    check_metadata(f, "folder: exact:music", 01750);

    // Nothing but the permissions changes, neither size nor modification date
    g_assert_cmpint(chmod(song, 0400), ==, 0);
    wait_for_permissions(f, "song.ogg", 0400);
    g_assert_cmpint(chmod(music, 0700), ==, 0);
    wait_for_permissions(f, "folder: exact:music", 0700);
    write_file(f, "music/new.ogg", 1);
    g_autofree char *new_song = path_in_root(f, "music/new.ogg");
    g_assert_cmpint(chmod(new_song, 0604), ==, 0);
    wait_for_count(f, "new.ogg", 1);
    wait_for_permissions(f, "new.ogg", 0604);
    check_metadata(f, "new.ogg", 0604);
}

static void
on_export_finished(FsearchDatabase *db, guint id, const char *error, gpointer user_data) {
    char **message = user_data;
    g_assert_cmpuint(id, ==, VIEW_ID);
    g_free(*message);
    *message = g_strdup(error ? error : "");
}

static char *
export_results(Fixture *f, const char *path, FsearchExportFormat format, const char *column_ids) {
    char *message = NULL;
    const gulong message_id = g_signal_connect(f->db, "export-finished", G_CALLBACK(on_export_finished), &message);
    const gulong quit_id = g_signal_connect_swapped(f->db, "export-finished", G_CALLBACK(g_main_loop_quit), f->loop);
    g_autoptr(GFile) file = g_file_new_for_path(path);
    g_autoptr(GArray) columns = fsearch_export_parse_columns(column_ids, NULL);
    g_autoptr(FsearchDatabaseWork) work = fsearch_database_work_new_export(VIEW_ID, file, format, columns);
    run_work(f, work);
    g_signal_handler_disconnect(f->db, message_id);
    g_signal_handler_disconnect(f->db, quit_id);
    return message;
}

static void
assert_file_content(const char *path, const char *expected) {
    g_autofree char *content = NULL;
    g_autoptr(GError) error = NULL;
    g_file_get_contents(path, &content, NULL, &error);
    g_assert_no_error(error);
    g_assert_cmpstr(content, ==, expected);
}

static void
test_export(Fixture *f, gconstpointer user_data) {
    write_file(f, "docs/a, \"b\".txt", 7);
    g_autofree char *path = g_build_filename(f->dir, "results", NULL);
    wait_for_count(f, "file:ext:txt", 4);

    g_autofree char *error = export_results(f, path, FSEARCH_EXPORT_FORMAT_CSV, "name,size");
    g_assert_cmpstr(error, ==, "");
    assert_file_content(path, "name,size\n\"a, \"\"b\"\".txt\",7\nnotes.txt,10\nreport.txt,100\nübung.txt,1\n");

    g_assert_cmpuint(search(f, "report.txt || notes.txt"), ==, 2);
    g_autofree char *error_2 = export_results(f, path, FSEARCH_EXPORT_FORMAT_TXT, "full-path");
    g_assert_cmpstr(error_2, ==, "");
    g_autofree char *expected = g_strdup_printf("%s/docs/deep/notes.txt\n%s/docs/report.txt\n", f->root, f->root);
    assert_file_content(path, expected);

    g_autofree char *missing = g_build_filename(f->dir, "missing", "results", NULL);
    g_autofree char *error_3 = export_results(f, missing, FSEARCH_EXPORT_FORMAT_TXT, "full-path");
    g_assert_cmpstr(error_3, !=, "");
}

static void
add_runs(Fixture *f, const char *relative_path, int64_t time) {
    g_autofree char *path = path_in_root(f, relative_path);
    g_autoptr(GPtrArray) paths = g_ptr_array_new();
    g_ptr_array_add(paths, path);
    fsearch_run_history_add(paths, time);
    g_autoptr(FsearchDatabaseWork) work = fsearch_database_work_new_notify_run_history_changed();
    fsearch_database_queue_work(f->db, work);
}

static void
search_sorted(Fixture *f, const char *term, FsearchDatabaseIndexProperty sort_order) {
    g_autoptr(FsearchQuery) query = fsearch_query_new(term, NULL, f->filters, 0, "test");
    g_autoptr(FsearchDatabaseWork) work =
        fsearch_database_work_new_search(VIEW_ID, query, sort_order, FSEARCH_SORT_DIRECTION_ASCENDING);
    run_work(f, work);
}

// The results as they are shown right now, without searching again
static void
assert_shown(Fixture *f, const char *expected) {
    g_autofree char *path = g_build_filename(f->dir, "shown", NULL);
    g_autofree char *error = export_results(f, path, FSEARCH_EXPORT_FORMAT_CSV, "name");
    g_assert_cmpstr(error, ==, "");
    assert_file_content(path, expected);
}

static void
test_run_history(Fixture *f, gconstpointer user_data) {
    g_autofree char *history_path = g_build_filename(f->dir, "run_history", NULL);
    fsearch_run_history_init(history_path);

    g_assert_cmpuint(search(f, "runcount:>0"), ==, 0);
    g_assert_cmpuint(search(f, "file:runcount:0"), ==, 4);

    // The results follow what is opened
    g_assert_cmpuint(search(f, "runcount:>0"), ==, 0);
    add_runs(f, "docs/report.txt", 1000);
    wait_for_live_count(f, 1);
    add_runs(f, "music", 2000);
    wait_for_live_count(f, 2);

    search_sorted(f, "file:", DATABASE_INDEX_PROPERTY_RUN_COUNT);
    assert_shown(f, "name\nnotes.txt\nsong.ogg\nübung.txt\nreport.txt\n");
    add_runs(f, "music/song.ogg", 3000);
    add_runs(f, "music/song.ogg", 4000);
    assert_shown(f, "name\nnotes.txt\nübung.txt\nreport.txt\nsong.ogg\n");
    // Changes on the disk find the right place
    write_file(f, "docs/new.txt", 1);
    wait_for_live_count(f, 5);
    remove_in_root(f, "docs/report.txt");
    wait_for_live_count(f, 4);
    assert_shown(f, "name\nnew.txt\nnotes.txt\nübung.txt\nsong.ogg\n");

    add_runs(f, "docs/new.txt", 5000);
    search_sorted(f, "file:", DATABASE_INDEX_PROPERTY_LAST_RUN_TIME);
    assert_shown(f, "name\nnotes.txt\nübung.txt\nsong.ogg\nnew.txt\n");
    add_runs(f, "docs/deep/notes.txt", 6000);
    assert_shown(f, "name\nübung.txt\nsong.ogg\nnew.txt\nnotes.txt\n");

    g_assert_cmpuint(search(f, "runcount:2"), ==, 1);
    g_assert_cmpuint(search(f, "dr:1970"), ==, 4);
    g_assert_cmpuint(search(f, "daterun:today"), ==, 0);

    g_autofree char *path = get_path(f, "song.ogg");
    g_assert_cmpuint(fsearch_database_entry_info_get_run_count(f->item_info), ==, 2);
    g_assert_cmpint(fsearch_database_entry_info_get_last_run_time(f->item_info), ==, 4000);

    fsearch_run_history_clear();
    g_autoptr(FsearchDatabaseWork) work = fsearch_database_work_new_notify_run_history_changed();
    fsearch_database_queue_work(f->db, work);
    g_assert_cmpuint(search(f, "runcount:>0"), ==, 0);
    fsearch_run_history_free();
}

static void
add_test(const char *path, gboolean monitor, void (*func)(Fixture *, gconstpointer)) {
    g_test_add(path, Fixture, GINT_TO_POINTER(monitor), set_up, func, tear_down);
}

int
main(int argc, char **argv) {
    g_test_init(&argc, &argv, NULL);
    // Some file systems (e.g. overlayfs) don't support fanotify. That causes a warning and the use of inotify instead.
    g_log_set_always_fatal(G_LOG_LEVEL_ERROR | G_LOG_LEVEL_CRITICAL);

    add_test("/FSearch/file_system/scan", TRUE, test_scan);
    add_test("/FSearch/file_system/create", TRUE, test_create);
    add_test("/FSearch/file_system/live_results", TRUE, test_live_results);
    add_test("/FSearch/file_system/duplicates", TRUE, test_duplicates);
    add_test("/FSearch/file_system/content", TRUE, test_content);
    add_test("/FSearch/file_system/media", TRUE, test_media);
    add_test("/FSearch/file_system/content_cancel", FALSE, test_content_cancel);
    add_test("/FSearch/file_system/rename_unmonitored", FALSE, test_rename_unmonitored);
    add_test("/FSearch/file_system/modify", TRUE, test_modify);
    add_test("/FSearch/file_system/folder_attributes", TRUE, test_folder_attributes);
    add_test("/FSearch/file_system/move", TRUE, test_move);
    add_test("/FSearch/file_system/delete", TRUE, test_delete);
    add_test("/FSearch/file_system/file_and_folder_with_same_name", TRUE, test_file_and_folder_with_same_name);
    add_test("/FSearch/file_system/save_and_load", FALSE, test_save_and_load);
    add_test("/FSearch/file_system/metadata", TRUE, test_metadata);
    add_test("/FSearch/file_system/export", TRUE, test_export);
    add_test("/FSearch/file_system/run_history", TRUE, test_run_history);
    add_test("/FSearch/file_system/index_flags", FALSE, test_index_flags);

    return g_test_run();
}
