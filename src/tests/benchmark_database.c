/*
 * Measures scan, search, sort, save and load on a generated folder tree, and the memory the index needs.
 *
 *     benchmark_database [number of files, default 200000] [--all-properties]
 *
 * The tree is created below $TMPDIR. Run it before and after a change on the same machine, the numbers are not
 * comparable between machines.
 */

#include "fsearch_database.h"
#include "fsearch_database_exclude_manager.h"
#include "fsearch_database_include.h"
#include "fsearch_database_include_manager.h"
#include "fsearch_filter_manager.h"
#include "fsearch_query.h"

#include <fcntl.h>
#include <glib.h>
#include <glib/gstdio.h>
#include <malloc.h>
#include <stdlib.h>
#include <unistd.h>

#define FILES_PER_FOLDER 100
#define REPEAT 5

static GMainLoop *loop = NULL;
static uint32_t num_results = 0;

static void
on_view_finished(FsearchDatabase *db, guint id, FsearchDatabaseSearchInfo *info, gpointer user_data) {
    num_results = fsearch_database_search_info_get_num_entries(info);
    g_main_loop_quit(loop);
}

static void
on_load_finished(FsearchDatabase *db, gpointer info, gpointer user_data) {
    g_main_loop_quit(loop);
}

static size_t
get_heap_size(void) {
    malloc_trim(0);
    const struct mallinfo2 info = mallinfo2();
    return info.uordblks + info.hblkhd;
}

static double
run_work(FsearchDatabase *db, FsearchDatabaseWork *work) {
    const gint64 start = g_get_monotonic_time();
    fsearch_database_queue_work(db, work);
    g_main_loop_run(loop);
    return (double)(g_get_monotonic_time() - start) / 1000.0;
}

// Fastest of several runs, since that one was disturbed the least
static void
measure_search(FsearchDatabase *db, FsearchFilterManager *filters, const char *term) {
    double best = G_MAXDOUBLE;
    for (int i = 0; i < REPEAT; ++i) {
        g_autoptr(FsearchQuery) query = fsearch_query_new(term, NULL, filters, 0, "benchmark");
        g_autoptr(FsearchDatabaseWork) work = fsearch_database_work_new_search(1,
                                                                               query,
                                                                               DATABASE_INDEX_PROPERTY_NAME,
                                                                               FSEARCH_SORT_DIRECTION_ASCENDING);
        best = MIN(best, run_work(db, work));
    }
    g_print("search %-22s %9.1f ms  (%u results)\n", term, best, num_results);
}

static void
create_tree(const char *root, uint32_t num_files) {
    static const char *extensions[] = {"txt", "jpg", "ogg", "c", "pdf"};
    for (uint32_t i = 0; i < num_files; ++i) {
        const uint32_t folder = i / FILES_PER_FOLDER;
        g_autofree char *folder_path = g_strdup_printf("%s/group_%u/folder_%u", root, folder / 50, folder);
        if (i % FILES_PER_FOLDER == 0) {
            g_assert_cmpint(g_mkdir_with_parents(folder_path, 0700), ==, 0);
        }
        // Spread the names, so that they aren't created in sorted order
        g_autofree char *path = g_strdup_printf("%s/document_%08x.%s",
                                                folder_path,
                                                i * 2654435761u,
                                                extensions[i % G_N_ELEMENTS(extensions)]);
        const int fd = g_open(path, O_CREAT | O_WRONLY | O_CLOEXEC, 0600);
        g_assert_cmpint(fd, >=, 0);
        g_assert_cmpint(ftruncate(fd, i % 100000), ==, 0);
        close(fd);
    }
}

int
main(int argc, char **argv) {
    const uint32_t num_files = argc > 1 ? (uint32_t)strtoul(argv[1], NULL, 10) : 200000;
    const FsearchDatabaseIndexPropertyFlags index_flags = argc > 2 && g_str_equal(argv[2], "--all-properties")
                                                            ? DATABASE_INDEX_PROPERTY_FLAG_DEFAULT
                                                                  | DATABASE_INDEX_PROPERTY_FLAG_OPTIONAL
                                                            : DATABASE_INDEX_PROPERTY_FLAG_DEFAULT;
    loop = g_main_loop_new(NULL, FALSE);

    g_autofree char *dir = g_dir_make_tmp("lsearch-benchmark-XXXXXX", NULL);
    g_assert_nonnull(dir);
    g_autofree char *root = g_build_filename(dir, "root", NULL);
    g_autofree char *db_path = g_build_filename(dir, "benchmark.db", NULL);
    create_tree(root, num_files);

    g_autoptr(FsearchDatabaseIncludeManager) includes = fsearch_database_include_manager_new();
    g_autoptr(FsearchDatabaseInclude) include = fsearch_database_include_new(root, TRUE, FALSE, FALSE, FALSE, 0);
    fsearch_database_include_manager_add(includes, include);
    g_autoptr(FsearchDatabaseExcludeManager) excludes = fsearch_database_exclude_manager_new();
    FsearchFilterManager *filters = fsearch_filter_manager_new_with_defaults();

    const size_t heap_before = get_heap_size();
    FsearchDatabase *db = fsearch_database_new(g_file_new_for_path(db_path), includes, excludes, index_flags);
    // The first scan fills the caches of the kernel, only the second one is measured
    g_assert_cmpint(fsearch_database_rescan_blocking(db), ==, FSEARCH_RESULT_SUCCESS);
    gint64 start = g_get_monotonic_time();
    g_assert_cmpint(fsearch_database_rescan_blocking(db), ==, FSEARCH_RESULT_SUCCESS);
    g_print("files %33u\n", num_files);
    g_print("scan  %33.1f ms\n", (double)(g_get_monotonic_time() - start) / 1000.0);
    g_print("index in memory %23.1f MB\n", (double)(get_heap_size() - heap_before) / 1e6);

    g_signal_connect(db, "search-finished", G_CALLBACK(on_view_finished), NULL);
    g_signal_connect(db, "sort-finished", G_CALLBACK(on_view_finished), NULL);
    measure_search(db, filters, "");
    measure_search(db, filters, "document_1");
    measure_search(db, filters, "size:>10kb ext:pdf");
    measure_search(db, filters, "regex:_[0-9]+\\.c$");

    g_autoptr(FsearchQuery) query = fsearch_query_new("document_", NULL, filters, 0, "benchmark");
    g_autoptr(FsearchDatabaseWork) search_work = fsearch_database_work_new_search(1,
                                                                                  query,
                                                                                  DATABASE_INDEX_PROPERTY_NAME,
                                                                                  FSEARCH_SORT_DIRECTION_ASCENDING);
    run_work(db, search_work);
    g_autoptr(FsearchDatabaseWork) sort_work = fsearch_database_work_new_sort(1,
                                                                              DATABASE_INDEX_PROPERTY_SIZE,
                                                                              FSEARCH_SORT_DIRECTION_ASCENDING);
    g_print("sort by size %26.1f ms\n", run_work(db, sort_work));

    start = g_get_monotonic_time();
    g_object_unref(db);
    g_print("save %34.1f ms\n", (double)(g_get_monotonic_time() - start) / 1000.0);
    GStatBuf st = {};
    g_assert_cmpint(g_stat(db_path, &st), ==, 0);
    g_print("index file %28.1f MB\n", (double)st.st_size / 1e6);

    db = fsearch_database_new(g_file_new_for_path(db_path), includes, excludes, index_flags);
    g_signal_connect(db, "load-finished", G_CALLBACK(on_load_finished), NULL);
    g_autoptr(FsearchDatabaseWork) load_work = fsearch_database_work_new_load();
    g_print("load %34.1f ms\n", run_work(db, load_work));
    g_object_unref(db);

    fsearch_filter_manager_unref(filters);
    g_clear_pointer(&loop, g_main_loop_unref);

    const char *rm[] = {"rm", "-rf", "--", dir, NULL};
    g_assert_true(g_spawn_sync(NULL, (char **)rm, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, NULL, NULL, NULL, NULL));
    return 0;
}
