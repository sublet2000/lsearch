/*
 * Reproduces a bug where a cancelled search silently overwrote a search view's results and query
 * with no indication that the search never actually finished.
 *
 * fsearch_database_index_store_search() never checked whether `cancellable` was cancelled before
 * installing its (possibly empty/partial) results as the new FsearchDatabaseSearchView for that
 * id. Since index_store_search_worker() bails out of its per-entry match loop as soon as the
 * cancellable is cancelled, a search that gets cancelled mid-flight (e.g. via the "cancel current
 * task" UI action) would replace whatever results were there before with an incomplete snapshot,
 * indistinguishable from a genuinely finished search.
 *
 * The fix keeps the partial results (rather than discarding the search's work) but tags the view
 * (and FsearchDatabaseSearchInfo derived from it) as incomplete, so the UI can tell partial
 * results apart from a finished search.
 *
 * To make this deterministic (no thread-timing races), the cancellable passed to the second
 * search below is cancelled *before* the search starts. Every worker thread then bails out on its
 * very first entry, so the "cancelled" search finds zero matches -- the worst case of a partial
 * result set, but still a valid one to assert against: it must be committed and flagged
 * incomplete, not silently treated as if it were a real, finished 0-result search.
 */

#include "fsearch_database_entry.h"
#include "fsearch_database_exclude_manager.h"
#include "fsearch_database_include_manager.h"
#include "fsearch_database_index_properties.h"
#include "fsearch_database_index_store.h"
#include "fsearch_database_search_info.h"
#include "fsearch_database_search_view.h"
#include "fsearch_filter_manager.h"
#include "fsearch_query.h"

#include <gio/gio.h>
#include <glib.h>

static DynamicArray *
make_named_files(const char *prefix, uint32_t count) {
    DynamicArray *array = darray_new(count);
    for (uint32_t i = 0; i < count; i++) {
        g_autofree char *name = g_strdup_printf("%s_%06u", prefix, i);
        darray_add_item(array, db_entry_new(DATABASE_INDEX_PROPERTY_FLAG_NONE, name, NULL, DATABASE_ENTRY_TYPE_FILE));
    }
    return array;
}

static FsearchQuery *
make_query(FsearchFilterManager *filters, const char *search_term) {
    return fsearch_query_new(search_term, NULL, filters, 0, "test");
}

static void
test_cancelled_search_keeps_partial_results_marked_incomplete(void) {
    g_autoptr(FsearchDatabaseIncludeManager) include_manager = fsearch_database_include_manager_new();
    g_autoptr(FsearchDatabaseExcludeManager) exclude_manager = fsearch_database_exclude_manager_new();
    FsearchFilterManager *filters = fsearch_filter_manager_new_with_defaults();

    DynamicArray *files = make_named_files("apple", 100);
    g_autoptr(DynamicArray) folders = darray_new(0);

    DynamicArray *files_by_property[NUM_DATABASE_INDEX_PROPERTIES] = {0};
    DynamicArray *folders_by_property[NUM_DATABASE_INDEX_PROPERTIES] = {0};
    files_by_property[DATABASE_INDEX_PROPERTY_NAME] = files;
    folders_by_property[DATABASE_INDEX_PROPERTY_NAME] = folders;

    g_autoptr(FsearchDatabaseIndexStore) store = fsearch_database_index_store_new_with_content(
        files_by_property,
        folders_by_property,
        include_manager,
        exclude_manager,
        DATABASE_INDEX_PROPERTY_FLAG_NAME,
        NULL,
        NULL);

    const uint32_t view_id = 1;

    // First, a normal, uncancelled search that matches everything.
    g_autoptr(FsearchQuery) query_1 = make_query(filters, "apple");
    g_autoptr(GCancellable) cancellable_1 = g_cancellable_new();
    g_assert_true(fsearch_database_index_store_search(store,
                                                      view_id,
                                                      query_1,
                                                      DATABASE_INDEX_PROPERTY_NAME,
                                                      FSEARCH_SORT_DIRECTION_ASCENDING,
                                                      cancellable_1));

    g_autoptr(FsearchDatabaseSearchInfo) info_1 = fsearch_database_index_store_get_search_info(store, view_id);
    g_assert_nonnull(info_1);
    g_assert_cmpuint(fsearch_database_search_info_get_num_files(info_1), ==, 100);
    g_assert_true(fsearch_database_search_info_get_is_complete(info_1));

    // Second search: a different query, but the cancellable is already cancelled *before* the
    // search runs, simulating the user hitting "cancel" while it was in flight.
    g_autoptr(FsearchQuery) query_2 = make_query(filters, "banana");
    g_autoptr(GCancellable) cancellable_2 = g_cancellable_new();
    g_cancellable_cancel(cancellable_2);

    const bool result = fsearch_database_index_store_search(store,
                                                            view_id,
                                                            query_2,
                                                            DATABASE_INDEX_PROPERTY_NAME,
                                                            FSEARCH_SORT_DIRECTION_ASCENDING,
                                                            cancellable_2);
    // The search function itself should report that it did not complete.
    g_assert_false(result);

    // The (partial) results still get installed -- here, 0 matches, since every worker bailed on
    // its first entry -- but the view must be marked incomplete, and its query must reflect what
    // was actually (partially) searched, not silently stay on the old query.
    g_autoptr(FsearchDatabaseSearchInfo) info_2 = fsearch_database_index_store_get_search_info(store, view_id);
    g_assert_nonnull(info_2);
    g_assert_cmpuint(fsearch_database_search_info_get_num_files(info_2), ==, 0);
    g_assert_false(fsearch_database_search_info_get_is_complete(info_2));

    FsearchDatabaseSearchView *view = fsearch_database_index_store_get_search_view(store, view_id);
    g_assert_nonnull(view);
    g_autoptr(FsearchQuery) active_query = fsearch_database_search_view_get_query(view);
    g_assert_cmpstr(active_query->search_term, ==, "banana");

    // The store owns the entries now, only the array is ours
    darray_unref(files);
    fsearch_filter_manager_unref(filters);
}

static void
assert_total_sizes(FsearchDatabaseIndexStore *store, uint32_t view_id, int64_t size, int64_t size_selected) {
    g_autoptr(GCancellable) cancellable = g_cancellable_new();
    g_autoptr(FsearchDatabaseSearchInfo)
        info = fsearch_database_index_store_get_search_info_with_sizes(store, view_id, cancellable);
    g_assert_nonnull(info);
    g_assert_cmpint(fsearch_database_search_info_get_total_size(info), ==, size);
    g_assert_cmpint(fsearch_database_search_info_get_total_size_selected(info), ==, size_selected);
}

static FsearchDatabaseEntry *
add_entry(DynamicArray *array, const char *name, FsearchDatabaseEntry *parent, FsearchDatabaseEntryType type, off_t size) {
    FsearchDatabaseEntry *entry = db_entry_new(DATABASE_INDEX_PROPERTY_FLAG_NAME | DATABASE_INDEX_PROPERTY_FLAG_SIZE,
                                               name,
                                               parent,
                                               type);
    if (type == DATABASE_ENTRY_TYPE_FILE) {
        // This adds it to the parents as well
        db_entry_set_size(entry, size);
    }
    darray_add_item(array, entry);
    return entry;
}

static void
test_total_size(void) {
    g_autoptr(FsearchDatabaseIncludeManager) include_manager = fsearch_database_include_manager_new();
    g_autoptr(FsearchDatabaseExcludeManager) exclude_manager = fsearch_database_exclude_manager_new();
    FsearchFilterManager *filters = fsearch_filter_manager_new_with_defaults();

    // Both arrays are sorted by name
    g_autoptr(DynamicArray) files = darray_new(4);
    g_autoptr(DynamicArray) folders = darray_new(4);
    FsearchDatabaseEntry *root = add_entry(folders, "a_root", NULL, DATABASE_ENTRY_TYPE_FOLDER, 0);
    FsearchDatabaseEntry *docs = add_entry(folders, "docs", root, DATABASE_ENTRY_TYPE_FOLDER, 0);
    FsearchDatabaseEntry *other = add_entry(folders, "other", docs, DATABASE_ENTRY_TYPE_FOLDER, 0);
    add_entry(files, "docs_1", root, DATABASE_ENTRY_TYPE_FILE, 1);
    add_entry(files, "docs_2", docs, DATABASE_ENTRY_TYPE_FILE, 10);
    add_entry(files, "docs_3", other, DATABASE_ENTRY_TYPE_FILE, 100);
    add_entry(files, "x_4", docs, DATABASE_ENTRY_TYPE_FILE, 1000);
    g_assert_cmpint(db_entry_get_size(root), ==, 1111);

    DynamicArray *files_by_property[NUM_DATABASE_INDEX_PROPERTIES] = {[DATABASE_INDEX_PROPERTY_NAME] = files};
    DynamicArray *folders_by_property[NUM_DATABASE_INDEX_PROPERTIES] = {[DATABASE_INDEX_PROPERTY_NAME] = folders};
    g_autoptr(FsearchDatabaseIndexStore) store = fsearch_database_index_store_new_with_content(
        files_by_property,
        folders_by_property,
        include_manager,
        exclude_manager,
        DATABASE_INDEX_PROPERTY_FLAG_NAME | DATABASE_INDEX_PROPERTY_FLAG_SIZE,
        NULL,
        NULL);

    const struct {
        const char *query;
        int64_t size;
    } tests[] = {
        {"", 1111},
        // The folder docs (1110) contains docs_2 and docs_3, but not docs_1
        {"docs", 1111},
        {"docs_", 111},
        {"other", 100},
        // docs_3 isn't directly in docs
        {"^docs$|^docs_3$", 1110},
        {"nothing", 0},
    };
    for (uint32_t i = 0; i < G_N_ELEMENTS(tests); ++i) {
        g_autoptr(FsearchQuery)
            query = fsearch_query_new(tests[i].query, NULL, filters, i == 4 ? QUERY_FLAG_REGEX : 0, "test");
        g_autoptr(GCancellable) cancellable = g_cancellable_new();
        g_assert_true(fsearch_database_index_store_search(store,
                                                          1,
                                                          query,
                                                          DATABASE_INDEX_PROPERTY_NAME,
                                                          FSEARCH_SORT_DIRECTION_ASCENDING,
                                                          cancellable));
        // Nothing is selected after a search
        assert_total_sizes(store, 1, tests[i].size, 0);
        fsearch_database_index_store_modify_selection(store, 1, FSEARCH_SELECTION_TYPE_ALL, 0, 0);
        assert_total_sizes(store, 1, tests[i].size, tests[i].size);
        fsearch_database_index_store_modify_selection(store, 1, FSEARCH_SELECTION_TYPE_CLEAR, 0, 0);
        assert_total_sizes(store, 1, tests[i].size, 0);
    }

    fsearch_filter_manager_unref(filters);
}

// Names of the results in the order in which they are displayed
static char *
get_results(FsearchDatabaseIndexStore *store, const char *search_term, FsearchSortDirection sort_direction) {
    g_autoptr(FsearchQuery) query = fsearch_query_new(search_term, NULL, NULL, 0, "test");
    g_autoptr(GCancellable) cancellable = g_cancellable_new();
    fsearch_database_index_store_search(store, 1, query, DATABASE_INDEX_PROPERTY_NAME, sort_direction, cancellable);
    GString *names = g_string_new(NULL);
    for (uint32_t i = 0;; ++i) {
        g_autoptr(FsearchDatabaseEntryInfo)
            info = fsearch_database_index_store_get_entry_info(store, i, 1, FSEARCH_DATABASE_ENTRY_INFO_FLAG_NAME);
        if (!info) {
            break;
        }
        g_string_append_printf(names, "%s%s", i ? " " : "", fsearch_database_entry_info_get_name(info)->str);
    }
    return g_string_free(names, FALSE);
}

static void
assert_found(FsearchDatabaseIndexStore *store,
             FsearchSortDirection direction,
             const char *prefix,
             uint32_t start_idx,
             const char *expected) {
    FsearchFilterManager *filters = fsearch_filter_manager_new();
    g_autoptr(FsearchQuery) query = fsearch_query_new("", NULL, filters, 0, "test");
    g_autoptr(GCancellable) cancellable = g_cancellable_new();
    g_assert_true(fsearch_database_index_store_search(store, 1, query, DATABASE_INDEX_PROPERTY_NAME, direction, cancellable));

    FsearchDatabaseSearchView *view = fsearch_database_index_store_get_search_view(store, 1);
    const int64_t idx = prefix ? fsearch_database_search_view_find_name(view, prefix, start_idx)
                               : fsearch_database_search_view_find_most_opened(view);
    if (expected) {
        g_assert_cmpint(idx, >=, 0);
        g_assert_cmpstr(db_entry_get_name_raw(fsearch_database_search_view_get_entry_for_idx(view, (uint32_t)idx)),
                        ==,
                        expected);
    }
    else {
        g_assert_cmpint(idx, ==, -1);
    }
    fsearch_filter_manager_unref(filters);
}

static void
test_children_and_count(void) {
    g_autoptr(FsearchDatabaseIncludeManager) include_manager = fsearch_database_include_manager_new();
    g_autoptr(FsearchDatabaseExcludeManager) exclude_manager = fsearch_database_exclude_manager_new();

    // Both arrays are sorted by name
    g_autoptr(DynamicArray) files = darray_new(4);
    g_autoptr(DynamicArray) folders = darray_new(4);
    FsearchDatabaseEntry *root = add_entry(folders, "a_root", NULL, DATABASE_ENTRY_TYPE_FOLDER, 0);
    FsearchDatabaseEntry *docs = add_entry(folders, "docs", root, DATABASE_ENTRY_TYPE_FOLDER, 0);
    FsearchDatabaseEntry *empty = add_entry(folders, "empty", root, DATABASE_ENTRY_TYPE_FOLDER, 0);
    FsearchDatabaseEntry *music = add_entry(folders, "music", docs, DATABASE_ENTRY_TYPE_FOLDER, 0);
    g_assert_nonnull(empty);
    add_entry(files, "a.mp3", music, DATABASE_ENTRY_TYPE_FILE, 1);
    add_entry(files, "b.txt", docs, DATABASE_ENTRY_TYPE_FILE, 5000);
    add_entry(files, "c.mp3", docs, DATABASE_ENTRY_TYPE_FILE, 20000);
    add_entry(files, "docs", root, DATABASE_ENTRY_TYPE_FILE, 0);

    DynamicArray *files_by_property[NUM_DATABASE_INDEX_PROPERTIES] = {[DATABASE_INDEX_PROPERTY_NAME] = files};
    DynamicArray *folders_by_property[NUM_DATABASE_INDEX_PROPERTIES] = {[DATABASE_INDEX_PROPERTY_NAME] = folders};
    g_autoptr(FsearchDatabaseIndexStore) store = fsearch_database_index_store_new_with_content(
        files_by_property,
        folders_by_property,
        include_manager,
        exclude_manager,
        DATABASE_INDEX_PROPERTY_FLAG_NAME | DATABASE_INDEX_PROPERTY_FLAG_SIZE,
        NULL,
        NULL);

    const struct {
        const char *query;
        const char *ascending;
        const char *descending;
    } tests[] = {
        {"child:mp3", "docs music", "music docs"},
        {"child:docs", "a_root", "a_root"},
        {"childfolder:docs", "a_root", "a_root"},
        {"childfile:music", "", ""},
        {"childfolder:music", "docs", "docs"},
        {"child:ext:txt", "docs", "docs"},
        {"child:(a.mp3 | b.txt)", "docs music", "music docs"},
        {"mus child:(a.mp3 || b.txt)", "music", "music"},
        {"child:(a.mp3 || b.txt) mus", "music", "music"},
        {"mus child:(a.mp3 b.txt", "", ""},
        {"empty || child:(ext:mp3 file:c", "docs empty", "empty docs"},
        {"child:(ext:mp3 size:>10k)", "docs", "docs"},
        {"child:mp3 child:txt", "docs", "docs"},
        {"child:mp3 !child:txt", "music", "music"},
        {"folder: !child:mp3", "a_root empty", "empty a_root"},
        // Folders with a folder which contains a txt file
        {"child:child:txt", "a_root", "a_root"},
        {"child:nothing", "", ""},
        {"child:", "a_root docs music", "music docs a_root"},
        {"childfile:", "a_root docs music", "music docs a_root"},
        {"childfolder:", "a_root docs", "docs a_root"},
        // A path isn't a name
        {"path:child:a_root", "", ""},
        {"count:0", "", ""},
        {"count:1", "a_root", "docs"},
        {"count:5", "a_root docs empty music a.mp3", "docs c.mp3 b.txt a.mp3 music"},
        {"count:100 docs", "docs docs", "docs docs"},
        {"mp3 count:1", "a.mp3", "c.mp3"},
        {"count:3 count:2 file:", "a.mp3 b.txt", "docs c.mp3"},
        {"count:x", "", ""},
        {"count:1 child:mp3", "docs", "music"},
    };
    for (uint32_t i = 0; i < G_N_ELEMENTS(tests); ++i) {
        g_test_message("query: %s", tests[i].query);
        g_autofree char *ascending = get_results(store, tests[i].query, FSEARCH_SORT_DIRECTION_ASCENDING);
        g_assert_cmpstr(ascending, ==, tests[i].ascending);
        g_autofree char *descending = get_results(store, tests[i].query, FSEARCH_SORT_DIRECTION_DESCENDING);
        g_assert_cmpstr(descending, ==, tests[i].descending);
    }

    // a_root docs empty music a.mp3 b.txt c.mp3 docs, folders come first
    const FsearchSortDirection ascending = FSEARCH_SORT_DIRECTION_ASCENDING;
    const FsearchSortDirection descending = FSEARCH_SORT_DIRECTION_DESCENDING;
    assert_found(store, ascending, "a", 0, "a_root");
    assert_found(store, ascending, "A", 1, "a.mp3");
    // It starts again at the top
    assert_found(store, ascending, "a", 5, "a_root");
    assert_found(store, ascending, "a", 100, "a.mp3");
    assert_found(store, ascending, "MUS", 0, "music");
    assert_found(store, ascending, "usic", 0, NULL);
    assert_found(store, ascending, "\u00e4", 0, NULL);
    assert_found(store, descending, "a", 0, "a.mp3");
    assert_found(store, descending, "a", 4, "a_root");
    // Nothing was opened yet
    assert_found(store, ascending, NULL, 0, "a_root");
    assert_found(store, descending, NULL, 0, "docs");
}

int
main(int argc, char **argv) {
    g_test_init(&argc, &argv, NULL);

    g_test_add_func("/FSearch/database/index_store/cancelled_search_keeps_partial_results_marked_incomplete",
                    test_cancelled_search_keeps_partial_results_marked_incomplete);

    g_test_add_func("/FSearch/database/index_store/total_size", test_total_size);
    g_test_add_func("/FSearch/database/index_store/children_and_count", test_children_and_count);

    return g_test_run();
}
