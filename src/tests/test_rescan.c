/*
 * Tests the scans which the database starts by itself: folders with a rescan interval, what happens after a scan was
 * cancelled, and folders which aren't there, e.g. because a drive isn't plugged in.
 */

#include "fsearch_database.h"
#include "fsearch_database_exclude_manager.h"
#include "fsearch_database_include.h"
#include "fsearch_database_include_manager.h"
#include "fsearch_database_index_store.h"
#include "fsearch_database_work.h"

#include <gio/gio.h>
#include <glib.h>
#include <glib/gstdio.h>

#define TIMEOUT_SECONDS 30

typedef struct {
    char *dir;
    FsearchDatabaseIncludeManager *includes;
    FsearchDatabaseExcludeManager *excludes;
    FsearchDatabase *db;
    guint num_started;
    guint num_finished;
    bool cancel_scans;
} Fixture;

static void
set_up(Fixture *fixture, gconstpointer user_data) {
    fixture->dir = g_dir_make_tmp("lsearch-test-rescan-XXXXXX", NULL);
    g_assert_nonnull(fixture->dir);
    fixture->includes = fsearch_database_include_manager_new();
    fixture->excludes = fsearch_database_exclude_manager_new();
}

static void
remove_recursively(const char *path) {
    if (g_file_test(path, G_FILE_TEST_IS_DIR)) {
        g_autoptr(GDir) dir = g_dir_open(path, 0, NULL);
        const char *name = NULL;
        while (dir && (name = g_dir_read_name(dir))) {
            g_autofree char *child = g_build_filename(path, name, NULL);
            remove_recursively(child);
        }
    }
    g_remove(path);
}

static void
tear_down(Fixture *fixture, gconstpointer user_data) {
    g_signal_handlers_disconnect_by_data(fixture->db, fixture);
    g_clear_object(&fixture->db);
    g_clear_object(&fixture->includes);
    g_clear_object(&fixture->excludes);
    remove_recursively(fixture->dir);
    g_clear_pointer(&fixture->dir, g_free);
}

static char *
add_files(Fixture *fixture, const char *folder, uint32_t num_files) {
    char *path = g_build_filename(fixture->dir, folder, NULL);
    g_assert_cmpint(g_mkdir_with_parents(path, 0755), ==, 0);
    for (uint32_t i = 0; i < num_files; ++i) {
        g_autofree char *name = g_strdup_printf("file %u", i);
        g_autofree char *file_path = g_build_filename(path, name, NULL);
        g_assert_true(g_file_set_contents(file_path, "", 0, NULL));
    }
    return path;
}

// Returns the path
static char *
add_folder(Fixture *fixture, const char *name, uint32_t num_files, int64_t rescan_after) {
    char *path = add_files(fixture, name, num_files);
    g_autoptr(FsearchDatabaseInclude) include = fsearch_database_include_new(path, TRUE, FALSE, FALSE, FALSE, rescan_after);
    fsearch_database_include_manager_add(fixture->includes, include);
    return path;
}

static void
on_scan_started(FsearchDatabase *db, gpointer user_data) {
    Fixture *fixture = user_data;
    fixture->num_started++;
    if (fixture->cancel_scans) {
        fsearch_database_cancel_scan(db);
    }
}

static void
on_scan_finished(FsearchDatabase *db, FsearchDatabaseInfo *info, gpointer user_data) {
    Fixture *fixture = user_data;
    fixture->num_finished++;
}

static void
open_database(Fixture *fixture) {
    g_autofree char *path = g_build_filename(fixture->dir, "index.db", NULL);
    fixture->db = fsearch_database_new(g_file_new_for_path(path),
                                       fixture->includes,
                                       fixture->excludes,
                                       DATABASE_INDEX_PROPERTY_FLAG_DEFAULT);
    g_signal_connect(fixture->db, "scan-started", G_CALLBACK(on_scan_started), fixture);
    g_signal_connect(fixture->db, "scan-finished", G_CALLBACK(on_scan_finished), fixture);
    // There's no index yet, so all folders are scanned
    g_autoptr(FsearchDatabaseWork) work = fsearch_database_work_new_load();
    fsearch_database_queue_work(fixture->db, work);
}

static bool
wait_until_reached(const guint *value, guint expected) {
    const int64_t end = g_get_monotonic_time() + TIMEOUT_SECONDS * G_USEC_PER_SEC;
    while (*value < expected && g_get_monotonic_time() < end) {
        if (!g_main_context_iteration(NULL, FALSE)) {
            g_usleep(200);
        }
    }
    return *value >= expected;
}

static uint32_t
get_num_files(Fixture *fixture) {
    g_autoptr(FsearchDatabaseIndexStore) store = fsearch_database_get_store(fixture->db);
    return fsearch_database_index_store_get_num_files(store);
}

static void
request_scan(Fixture *fixture, const char *path) {
    g_autoptr(FsearchDatabaseWork) work = fsearch_database_work_new_rescan_index(path);
    fsearch_database_queue_work(fixture->db, work);
}

static void
test_interval(Fixture *fixture, gconstpointer user_data) {
    g_autofree char *often = add_folder(fixture, "often", 3, 1);
    g_autofree char *never = add_folder(fixture, "never", 5, 0);
    open_database(fixture);
    g_assert_true(wait_until_reached(&fixture->num_finished, 1));
    g_assert_cmpuint(get_num_files(fixture), ==, 8);

    g_free(add_files(fixture, "often", 4));
    g_free(add_files(fixture, "never", 6));
    g_assert_true(wait_until_reached(&fixture->num_finished, 3));
    // Only the changes in the folder with the interval are found
    g_assert_cmpuint(get_num_files(fixture), ==, 9);
}

static void
test_two_intervals(Fixture *fixture, gconstpointer user_data) {
    // The scans of one folder must not stop the schedule of the other one
    g_autofree char *first = add_folder(fixture, "first", 1, 1);
    g_autofree char *second = add_folder(fixture, "second", 1, 2);
    g_autofree char *third = add_folder(fixture, "third", 1, 0);
    open_database(fixture);
    g_assert_true(wait_until_reached(&fixture->num_finished, 1));
    for (uint32_t i = 2; i < 5; ++i) {
        g_free(add_files(fixture, "first", i));
        g_free(add_files(fixture, "second", i));
        const int64_t end = g_get_monotonic_time() + TIMEOUT_SECONDS * G_USEC_PER_SEC;
        while (get_num_files(fixture) != 2 * i + 1) {
            g_assert_cmpint(g_get_monotonic_time(), <, end);
            g_main_context_iteration(NULL, FALSE);
            g_usleep(10000);
        }
    }
}

static void
test_cancel(Fixture *fixture, gconstpointer user_data) {
    // With a second folder only the one with the interval is scanned again, otherwise it's the whole index
    const bool is_full_scan = GPOINTER_TO_INT(user_data);
    g_autofree char *often = add_folder(fixture, "often", 3000, 1);
    g_autofree char *never = is_full_scan ? NULL : add_folder(fixture, "never", 1, 0);
    open_database(fixture);
    g_assert_true(wait_until_reached(&fixture->num_finished, 1));

    // Cancelling one scan doesn't stop the ones after it
    fixture->cancel_scans = true;
    g_assert_true(wait_until_reached(&fixture->num_started, 4));
    fixture->cancel_scans = false;
    g_assert_true(wait_until_reached(&fixture->num_finished, 5));
    g_assert_cmpuint(get_num_files(fixture), ==, is_full_scan ? 3000 : 3001);
}

static void
test_missing_folder(Fixture *fixture, gconstpointer user_data) {
    g_autofree char *drive = add_folder(fixture, "drive", 3, 0);
    g_autofree char *other = add_folder(fixture, "other", 2, 0);
    open_database(fixture);
    g_assert_true(wait_until_reached(&fixture->num_finished, 1));
    g_assert_cmpuint(get_num_files(fixture), ==, 5);

    g_autofree char *unplugged = g_strconcat(drive, ".unplugged", NULL);
    g_assert_cmpint(g_rename(drive, unplugged), ==, 0);
    request_scan(fixture, drive);
    // Every scan which starts has to end, otherwise the window shows it forever
    g_assert_true(wait_until_reached(&fixture->num_finished, 2));
    g_assert_cmpuint(fixture->num_started, ==, 2);

    // It's scanned again as soon as it's back
    g_assert_cmpint(g_rename(unplugged, drive), ==, 0);
    g_free(add_files(fixture, "drive", 4));
    g_assert_true(wait_until_reached(&fixture->num_finished, 3));
    g_assert_cmpuint(get_num_files(fixture), ==, 6);
}

static void
test_missing_folder_with_interval(Fixture *fixture, gconstpointer user_data) {
    // A folder which is never there is always due, but it's only tried once per interval
    g_autofree char *drive = add_folder(fixture, "drive", 1, 2);
    remove_recursively(drive);
    open_database(fixture);
    g_assert_true(wait_until_reached(&fixture->num_finished, 1));
    const int64_t start = g_get_monotonic_time();
    g_assert_true(wait_until_reached(&fixture->num_finished, 3));
    g_assert_cmpint(g_get_monotonic_time() - start, >, 2 * G_USEC_PER_SEC);
}

int
main(int argc, char **argv) {
    g_test_init(&argc, &argv, NULL);
    // A missing folder is logged as a warning
    g_log_set_always_fatal(G_LOG_LEVEL_ERROR | G_LOG_LEVEL_CRITICAL);

#define ADD(name, data, func) g_test_add("/lsearch/rescan/" name, Fixture, data, set_up, func, tear_down)
    ADD("interval", NULL, test_interval);
    ADD("two_intervals", NULL, test_two_intervals);
    ADD("cancel_folder", GINT_TO_POINTER(false), test_cancel);
    ADD("cancel_all", GINT_TO_POINTER(true), test_cancel);
    ADD("missing_folder", NULL, test_missing_folder);
    ADD("missing_folder_with_interval", NULL, test_missing_folder_with_interval);
    return g_test_run();
}
