#define G_LOG_DOMAIN "fsearch-database-search-view"

#include "fsearch_database_search_view.h"

#include "fsearch_array.h"
#include "fsearch_database_chunked_array.h"
#include "fsearch_database_entry.h"
#include "fsearch_database_index_properties.h"
#include "fsearch_database_search_info.h"
#include "fsearch_database_sort.h"
#include "fsearch_query.h"
#include "fsearch_query_match_data.h"
#include "fsearch_run_history.h"
#include "fsearch_selection.h"

#include <glib.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

struct FsearchDatabaseSearchView {
    FsearchQuery *query;
    FsearchDatabaseChunkedArray *file_chunks;
    FsearchDatabaseChunkedArray *folder_chunks;
    uint32_t id;
    FsearchSortDirection sort_direction;
    FsearchDatabaseSortOrderChain chain;
    GHashTable *file_selection;
    GHashTable *folder_selection;
    // Selected entries which are only removed until they're added again with their new size, date, etc.
    GHashTable *changing_selection;
    bool is_complete;

    // -1 until it's needed, and after the results have changed
    int64_t total_size;
};

void
fsearch_database_search_view_free(FsearchDatabaseSearchView *view) {
    g_return_if_fail(view);
    g_clear_pointer(&view->query, fsearch_query_unref);
    g_clear_pointer(&view->file_chunks, fsearch_database_chunked_array_unref);
    g_clear_pointer(&view->folder_chunks, fsearch_database_chunked_array_unref);
    g_clear_pointer(&view->file_selection, fsearch_selection_free);
    g_clear_pointer(&view->folder_selection, fsearch_selection_free);
    g_clear_pointer(&view->changing_selection, fsearch_selection_free);
    g_clear_pointer(&view, free);
}

FsearchDatabaseSearchView *
fsearch_database_search_view_new(uint32_t id,
                                 FsearchQuery *query,
                                 FsearchDatabaseChunkedArray *file_chunks,
                                 FsearchDatabaseChunkedArray *folder_chunks,
                                 GHashTable *old_selection,
                                 FsearchDatabaseSortOrderChain chain,
                                 FsearchSortDirection sort_direction,
                                 bool is_complete) {
    FsearchDatabaseSearchView *view = calloc(1, sizeof(FsearchDatabaseSearchView));
    g_assert(view);
    view->id = id;
    view->query = fsearch_query_ref(query);
    view->folder_chunks = folder_chunks;
    view->file_chunks = file_chunks;
    view->chain = chain;
    view->sort_direction = sort_direction;
    view->is_complete = is_complete;
    view->total_size = -1;
    view->file_selection = fsearch_selection_new();
    view->folder_selection = fsearch_selection_new();
    view->changing_selection = fsearch_selection_new();

    return view;
}

static uint32_t
search_view_get_num_file_results(FsearchDatabaseSearchView *view) {
    return view && view->file_chunks ? fsearch_database_chunked_array_get_num_entries(view->file_chunks) : 0;
}

static uint32_t
search_view_get_num_folder_results(FsearchDatabaseSearchView *view) {
    return view && view->folder_chunks ? fsearch_database_chunked_array_get_num_entries(view->folder_chunks) : 0;
}

static uint32_t
get_idx_for_sort_direction(uint32_t idx, uint32_t num_files, uint32_t num_folders, FsearchSortDirection sort_direction) {
    if (sort_direction == FSEARCH_SORT_DIRECTION_DESCENDING) {
        return num_folders + num_files - (idx + 1);
    }
    return idx;
}

FsearchDatabaseEntry *
fsearch_database_search_view_get_entry_for_idx(FsearchDatabaseSearchView *view, uint32_t idx) {
    if (!view->folder_chunks) {
        return NULL;
    }
    if (!view->file_chunks) {
        return NULL;
    }
    const uint32_t num_folders = search_view_get_num_folder_results(view);
    const uint32_t num_files = search_view_get_num_file_results(view);

    idx = get_idx_for_sort_direction(idx, num_files, num_folders, view->sort_direction);

    if (idx < num_folders) {
        return fsearch_database_chunked_array_get_entry(view->folder_chunks, idx);
    }
    idx -= num_folders;
    if (idx < num_files) {
        return fsearch_database_chunked_array_get_entry(view->file_chunks, idx);
    }
    return NULL;
}

bool
fsearch_database_search_view_is_selected(FsearchDatabaseSearchView *view, FsearchDatabaseEntry *entry) {
    if (db_entry_get_type(entry) == DATABASE_ENTRY_TYPE_FILE) {
        return fsearch_selection_is_selected(view->file_selection, entry);
    }
    return fsearch_selection_is_selected(view->folder_selection, entry);
}

void
fsearch_database_search_view_toggle_range(FsearchDatabaseSearchView *view, int32_t start_idx, int32_t end_idx) {
    int32_t tmp = start_idx;
    if (start_idx > end_idx) {
        start_idx = end_idx;
        end_idx = tmp;
    }
    for (int32_t i = start_idx; i <= end_idx; ++i) {
        FsearchDatabaseEntry *entry = fsearch_database_search_view_get_entry_for_idx(view, i);
        if (!entry) {
            continue;
        }
        FsearchDatabaseEntryType type = db_entry_get_type(entry);
        if (type == DATABASE_ENTRY_TYPE_FILE) {
            fsearch_selection_select_toggle(view->file_selection, entry);
        }
        else {
            fsearch_selection_select_toggle(view->folder_selection, entry);
        }
    }
}

void
fsearch_database_search_view_select_range(FsearchDatabaseSearchView *view, int32_t start_idx, int32_t end_idx) {
    int32_t tmp = start_idx;
    if (start_idx > end_idx) {
        start_idx = end_idx;
        end_idx = tmp;
    }
    for (int32_t i = start_idx; i <= end_idx; ++i) {
        FsearchDatabaseEntry *entry = fsearch_database_search_view_get_entry_for_idx(view, i);
        if (!entry) {
            continue;
        }
        FsearchDatabaseEntryType type = db_entry_get_type(entry);
        if (type == DATABASE_ENTRY_TYPE_FILE) {
            fsearch_selection_select(view->file_selection, entry);
        }
        else {
            fsearch_selection_select(view->folder_selection, entry);
        }
    }
}

void
fsearch_database_search_view_select_all(FsearchDatabaseSearchView *view) {
    g_return_if_fail(view);
    g_autoptr(DynamicArray) file_chunks = fsearch_database_chunked_array_get_chunks(view->file_chunks);
    g_autoptr(DynamicArray) folder_chunks = fsearch_database_chunked_array_get_chunks(view->folder_chunks);

    for (uint32_t i = 0; i < darray_get_num_items(file_chunks); ++i) {
        fsearch_selection_select_all(view->file_selection, darray_get_item(file_chunks, i));
    }
    for (uint32_t i = 0; i < darray_get_num_items(folder_chunks); ++i) {
        fsearch_selection_select_all(view->folder_selection, darray_get_item(folder_chunks, i));
    }
}

void
fsearch_database_search_view_invert_selection(FsearchDatabaseSearchView *view) {
    g_return_if_fail(view);
    g_autoptr(DynamicArray) file_chunks = fsearch_database_chunked_array_get_chunks(view->file_chunks);
    g_autoptr(DynamicArray) folder_chunks = fsearch_database_chunked_array_get_chunks(view->folder_chunks);

    for (uint32_t i = 0; i < darray_get_num_items(file_chunks); ++i) {
        fsearch_selection_invert(view->file_selection, darray_get_item(file_chunks, i));
    }
    for (uint32_t i = 0; i < darray_get_num_items(folder_chunks); ++i) {
        fsearch_selection_invert(view->folder_selection, darray_get_item(folder_chunks, i));
    }
}

void
fsearch_database_search_view_clear_selection(FsearchDatabaseSearchView *view) {
    g_return_if_fail(view);

    fsearch_selection_unselect_all(view->file_selection);
    fsearch_selection_unselect_all(view->folder_selection);
}

void
fsearch_database_search_view_selection_foreach(FsearchDatabaseSearchView *view, GHFunc func, gpointer user_data) {
    g_return_if_fail(view);

    const uint32_t num_selected = fsearch_selection_get_num_selected(view->folder_selection)
                                + fsearch_selection_get_num_selected(view->file_selection);
    if (num_selected <= 1) {
        g_hash_table_foreach(view->folder_selection, func, user_data);
        g_hash_table_foreach(view->file_selection, func, user_data);
        return;
    }

    // In the order in which the results are shown
    g_autoptr(DynamicArray) folders = fsearch_database_chunked_array_get_joined(view->folder_chunks);
    g_autoptr(DynamicArray) files = fsearch_database_chunked_array_get_joined(view->file_chunks);
    const uint32_t num_folders = darray_get_num_items(folders);
    const uint32_t num_files = darray_get_num_items(files);
    uint32_t num_found = 0;
    for (uint32_t i = 0; i < num_folders + num_files && num_found < num_selected; ++i) {
        const uint32_t idx = get_idx_for_sort_direction(i, num_files, num_folders, view->sort_direction);
        FsearchDatabaseEntry *entry = idx < num_folders ? darray_get_item(folders, idx)
                                                        : darray_get_item(files, idx - num_folders);
        if (fsearch_database_search_view_is_selected(view, entry)) {
            func(entry, entry, user_data);
            num_found++;
        }
    }
}

void
fsearch_database_search_view_sort(FsearchDatabaseSearchView *view,
                                  DynamicArray *files_fast_sorted,
                                  DynamicArray *folders_fast_sorted,
                                  FsearchDatabaseIndexProperty sort_order,
                                  FsearchSortDirection sort_direction,
                                  GCancellable *cancellable) {
    g_return_if_fail(view);

    g_autoptr(DynamicArray) files_new = NULL;
    g_autoptr(DynamicArray) folders_new = NULL;
    g_autoptr(DynamicArray) files_in = fsearch_database_chunked_array_get_joined(view->file_chunks);
    g_autoptr(DynamicArray) folders_in = fsearch_database_chunked_array_get_joined(view->folder_chunks);

    fsearch_database_sort_results(view->chain,
                                  sort_order,
                                  files_in,
                                  folders_in,
                                  files_fast_sorted,
                                  folders_fast_sorted,
                                  &files_new,
                                  &folders_new,
                                  &view->chain,
                                  cancellable);

    if (files_new) {
        g_clear_pointer(&view->file_chunks, fsearch_database_chunked_array_unref);
        view->file_chunks = fsearch_database_chunked_array_new(files_new,
                                                               TRUE,
                                                               view->chain,
                                                               DATABASE_ENTRY_TYPE_FILE,
                                                               NULL,
                                                               NULL);
        view->sort_direction = sort_direction;
    }
    if (folders_new) {
        g_clear_pointer(&view->folder_chunks, fsearch_database_chunked_array_unref);
        view->folder_chunks = fsearch_database_chunked_array_new(folders_new,
                                                                 TRUE,
                                                                 view->chain,
                                                                 DATABASE_ENTRY_TYPE_FOLDER,
                                                                 NULL,
                                                                 NULL);
        view->sort_direction = sort_direction;
    }
}

static void
unselect_removed(GHashTable *selection, GHashTable *changing_selection, FsearchDatabaseEntry *entry, bool is_changing) {
    if (is_changing && fsearch_selection_is_selected(selection, entry)) {
        fsearch_selection_select(changing_selection, entry);
    }
    else if (!is_changing) {
        fsearch_selection_unselect(changing_selection, entry);
    }
    fsearch_selection_unselect(selection, entry);
}

static void
remove_results(DynamicArray *entries_to_remove,
               FsearchDatabaseChunkedArray *chunks_to_remove_from,
               GHashTable *selection_to_remove_from,
               GHashTable *changing_selection,
               bool is_changing,
               bool marked) {
    if (!entries_to_remove) {
        return;
    }
    const uint32_t num_entries = darray_get_num_items(entries_to_remove);
    const uint32_t num_total = fsearch_database_chunked_array_get_num_entries(chunks_to_remove_from);
    // Bulk removal scans the whole result set once (O(num_total)), so the crossover with per-entry
    // steal scales with the view size, not a fixed count. Same reasoning (and ~num_total/100
    // threshold) as index_store_remove_from_store_worker().
    if (!marked || num_entries <= num_total / 100) {
        for (uint32_t i = 0; i < num_entries; ++i) {
            FsearchDatabaseEntry *entry = darray_get_item(entries_to_remove, i);
            fsearch_database_chunked_array_steal(chunks_to_remove_from, entry);
            unselect_removed(selection_to_remove_from, changing_selection, entry, is_changing);
        }
    }
    else {
        fsearch_database_chunked_array_remove_marked_folders(chunks_to_remove_from, -1);
        for (uint32_t i = 0; i < num_entries
                             && (fsearch_selection_get_num_selected(selection_to_remove_from) > 0
                                 || fsearch_selection_get_num_selected(changing_selection) > 0);
             ++i) {
            FsearchDatabaseEntry *entry = darray_get_item(entries_to_remove, i);
            unselect_removed(selection_to_remove_from, changing_selection, entry, is_changing);
        }
    }
}

FsearchDatabaseIndexProperty
fsearch_database_search_view_get_sort_order(FsearchDatabaseSearchView *view) {
    return view->chain.properties[0];
}

typedef bool (*FindFunc)(FsearchDatabaseEntry *entry, gpointer user_data);

// Goes once through all results, beginning with `start_idx`, until `func` returns true. Returns -1 if it never does.
static int64_t
find_entry(FsearchDatabaseSearchView *view, uint32_t start_idx, FindFunc func, gpointer user_data) {
    const uint32_t num_folders = search_view_get_num_folder_results(view);
    const uint32_t num_files = search_view_get_num_file_results(view);
    const uint32_t num_entries = num_folders + num_files;
    if (num_entries == 0) {
        return -1;
    }
    // Looking up every single entry would be slow
    g_autoptr(DynamicArray) folders = num_folders > 0 ? fsearch_database_chunked_array_get_joined(view->folder_chunks) : NULL;
    g_autoptr(DynamicArray) files = num_files > 0 ? fsearch_database_chunked_array_get_joined(view->file_chunks) : NULL;
    for (uint32_t i = 0; i < num_entries; ++i) {
        const uint32_t idx = (uint32_t)(((uint64_t)start_idx + i) % num_entries);
        const uint32_t pos = get_idx_for_sort_direction(idx, num_files, num_folders, view->sort_direction);
        FsearchDatabaseEntry *entry = pos < num_folders ? darray_get_item(folders, pos)
                                                        : darray_get_item(files, pos - num_folders);
        if (entry && func(entry, user_data)) {
            return idx;
        }
    }
    return -1;
}

typedef struct {
    const char *prefix;
    size_t len;
    // NULL if the prefix has only ASCII characters
    char *folded_prefix;
} FindNameContext;

static bool
name_has_prefix(FsearchDatabaseEntry *entry, gpointer user_data) {
    const FindNameContext *ctx = user_data;
    const char *name = db_entry_get_name_raw(entry);
    if (!ctx->folded_prefix) {
        return g_ascii_strncasecmp(name, ctx->prefix, ctx->len) == 0;
    }
    g_autofree char *valid_name = g_utf8_make_valid(name, -1);
    g_autofree char *folded_name = g_utf8_casefold(valid_name, -1);
    return g_str_has_prefix(folded_name, ctx->folded_prefix);
}

int64_t
fsearch_database_search_view_find_name(FsearchDatabaseSearchView *view, const char *prefix, uint32_t start_idx) {
    g_return_val_if_fail(view, -1);
    g_return_val_if_fail(prefix, -1);
    FindNameContext ctx = {.prefix = prefix, .len = strlen(prefix)};
    if (!g_str_is_ascii(prefix)) {
        ctx.folded_prefix = g_utf8_casefold(prefix, -1);
    }
    const int64_t idx = find_entry(view, start_idx, name_has_prefix, &ctx);
    g_free(ctx.folded_prefix);
    return idx;
}

typedef struct {
    uint32_t pos;
    int64_t best_pos;
    uint32_t best_count;
} FindMostOpenedContext;

static bool
compare_run_count(FsearchDatabaseEntry *entry, gpointer user_data) {
    FindMostOpenedContext *ctx = user_data;
    uint32_t count = 0;
    int64_t last_time = 0;
    fsearch_run_history_get(entry, &count, &last_time);
    if (count > ctx->best_count) {
        ctx->best_count = count;
        ctx->best_pos = ctx->pos;
    }
    ctx->pos++;
    return false;
}

int64_t
fsearch_database_search_view_find_most_opened(FsearchDatabaseSearchView *view) {
    g_return_val_if_fail(view, -1);
    if (search_view_get_num_folder_results(view) + search_view_get_num_file_results(view) == 0) {
        return -1;
    }
    FindMostOpenedContext ctx = {0};
    if (!fsearch_run_history_is_empty()) {
        find_entry(view, 0, compare_run_count, &ctx);
    }
    return ctx.best_pos;
}

bool
fsearch_database_search_view_uses_run_history(FsearchDatabaseSearchView *view) {
    g_return_val_if_fail(view, false);
    return fsearch_query_uses_run_history(view->query)
        || fsearch_database_sort_order_chain_uses_run_history(&view->chain);
}

FsearchSortDirection
fsearch_database_search_view_get_sort_direction(FsearchDatabaseSearchView *view) {
    return view->sort_direction;
}

static void
replace_chunks(FsearchDatabaseChunkedArray **chunks, FsearchDatabaseChunkedArray *new_chunks, GHashTable **selection) {
    g_clear_pointer(chunks, fsearch_database_chunked_array_unref);
    *chunks = new_chunks;

    GHashTable *new_selection = fsearch_selection_new();
    if (new_chunks && fsearch_selection_get_num_selected(*selection) > 0) {
        const uint32_t num_entries = fsearch_database_chunked_array_get_num_entries(new_chunks);
        g_autoptr(DynamicArray) entries = fsearch_database_chunked_array_get_joined(new_chunks);
        for (uint32_t i = 0; i < num_entries; ++i) {
            FsearchDatabaseEntry *entry = darray_get_item(entries, i);
            if (fsearch_selection_is_selected(*selection, entry)) {
                fsearch_selection_select(new_selection, entry);
            }
        }
    }
    g_clear_pointer(selection, fsearch_selection_free);
    *selection = new_selection;
}

// Manipulation
void
fsearch_database_search_view_replace_results(FsearchDatabaseSearchView *view,
                                             FsearchDatabaseChunkedArray *file_chunks,
                                             FsearchDatabaseChunkedArray *folder_chunks,
                                             FsearchDatabaseSortOrderChain chain) {
    g_return_if_fail(view);
    view->total_size = -1;
    view->chain = chain;
    view->is_complete = true;
    replace_chunks(&view->file_chunks, file_chunks, &view->file_selection);
    replace_chunks(&view->folder_chunks, folder_chunks, &view->folder_selection);
}

// Updates can be skipped if no level of the view's sort order chain is affected
static bool
is_affected(FsearchDatabaseSearchView *view, FsearchDatabaseIndexPropertyFlags affected_sort_orders) {
    // Files with a different size or date also have different content
    return view->query->file_tests || fsearch_database_sort_order_chain_is_affected(&view->chain, affected_sort_orders);
}

static void
select_again(FsearchDatabaseSearchView *view, DynamicArray *entries, DynamicArray *results, GHashTable *selection) {
    if (!entries || fsearch_selection_get_num_selected(view->changing_selection) == 0) {
        return;
    }
    for (uint32_t i = 0; results && i < darray_get_num_items(results); ++i) {
        FsearchDatabaseEntry *entry = darray_get_item(results, i);
        if (entry && fsearch_selection_is_selected(view->changing_selection, entry)) {
            fsearch_selection_select(selection, entry);
        }
    }
    for (uint32_t i = 0; i < darray_get_num_items(entries); ++i) {
        FsearchDatabaseEntry *entry = darray_get_item(entries, i);
        if (entry) {
            fsearch_selection_unselect(view->changing_selection, entry);
        }
    }
}

void
fsearch_database_search_view_add(FsearchDatabaseSearchView *view,
                                 DynamicArray *files,
                                 DynamicArray *folders,
                                 FsearchDatabaseIndexPropertyFlags affected_sort_orders) {
    g_return_if_fail(view);

    view->total_size = -1;

    if (fsearch_query_depends_on_other_entries(view->query)) {
        // The store repeats the whole search once it's done with all changes, and only keeps the selected results then
        select_again(view, files, files, view->file_selection);
        select_again(view, folders, folders, view->folder_selection);
        return;
    }

    if (!is_affected(view, affected_sort_orders)) {
        return;
    }

    // Use the same match data for all comparisons
    FsearchQueryMatchData *match_data = fsearch_query_match_data_new(NULL, NULL);

    g_autoptr(DynamicArray) matching_files = files ? darray_new(darray_get_num_items(files)) : NULL;
    g_autoptr(DynamicArray) matching_folders = folders ? darray_new(darray_get_num_items(folders)) : NULL;

    // From the files to be added, only select those who match the current query
    if (files) {
        const uint32_t num_files = darray_get_num_items(files);
        for (uint32_t i = 0; i < num_files; ++i) {
            FsearchDatabaseEntry *entry = darray_get_item(files, i);
            if (entry) {
                fsearch_query_match_data_set_entry(match_data, entry);
                if (fsearch_query_match(view->query, match_data)) {
                    darray_add_item(matching_files, entry);
                }
            }
        }
    }

    // From the folders to be added, only select those who match the current query
    if (folders) {
        const uint32_t num_folders = darray_get_num_items(folders);
        for (uint32_t i = 0; i < num_folders; ++i) {
            FsearchDatabaseEntry *entry = darray_get_item(folders, i);
            if (entry) {
                fsearch_query_match_data_set_entry(match_data, entry);
                if (fsearch_query_match(view->query, match_data)) {
                    darray_add_item(matching_folders, entry);
                }
            }
        }
    }

    g_clear_pointer(&match_data, fsearch_query_match_data_free);

    select_again(view, files, matching_files, view->file_selection);
    select_again(view, folders, matching_folders, view->folder_selection);

    // Bulk insert the matches
    if (matching_files && darray_get_num_items(matching_files) > 0) {
        fsearch_database_chunked_array_insert_array(view->file_chunks, matching_files);
    }

    if (matching_folders && darray_get_num_items(matching_folders) > 0) {
        fsearch_database_chunked_array_insert_array(view->folder_chunks, matching_folders);
    }
}

void
fsearch_database_search_view_remove(FsearchDatabaseSearchView *view,
                                    DynamicArray *files,
                                    DynamicArray *folders,
                                    FsearchDatabaseIndexPropertyFlags affected_sort_orders,
                                    bool marked) {
    g_return_if_fail(view);

    view->total_size = -1;

    if (!is_affected(view, affected_sort_orders)) {
        return;
    }
    // Entries which are gone are removed from everything
    const bool is_changing = affected_sort_orders != DATABASE_INDEX_PROPERTY_FLAG_ALL;
    remove_results(files, view->file_chunks, view->file_selection, view->changing_selection, is_changing, marked);
    remove_results(folders, view->folder_chunks, view->folder_selection, view->changing_selection, is_changing, marked);
}

// Getters

FsearchDatabaseSearchInfo *
fsearch_database_search_view_get_info(FsearchDatabaseSearchView *view) {
    g_return_val_if_fail(view, NULL);
    return fsearch_database_search_info_new(view->id,
                                            view->query,
                                            search_view_get_num_file_results(view),
                                            search_view_get_num_folder_results(view),
                                            fsearch_selection_get_num_selected(view->file_selection),
                                            fsearch_selection_get_num_selected(view->folder_selection),
                                            view->chain.properties[0],
                                            view->sort_direction,
                                            view->is_complete
                                                && (!view->query->file_tests
                                                    || fsearch_file_tests_is_complete(view->query->file_tests)));
}

typedef struct {
    // The folders to add up
    GHashTable *folders;
    // Remembers for every folder which was looked at whether it, or one of its parents, is in `folders`
    GHashTable *covered;
    GCancellable *cancellable;
    uint32_t num_processed;
    int64_t size;
} TotalSizeContext;

static bool
is_covered(TotalSizeContext *ctx, FsearchDatabaseEntry *folder) {
    if (!folder) {
        return false;
    }
    gpointer value = NULL;
    if (g_hash_table_lookup_extended(ctx->covered, folder, NULL, &value)) {
        return GPOINTER_TO_INT(value);
    }
    const bool covered = g_hash_table_contains(ctx->folders, folder) || is_covered(ctx, db_entry_get_parent(folder));
    g_hash_table_insert(ctx->covered, folder, GINT_TO_POINTER(covered));
    return covered;
}

static bool
add_size(TotalSizeContext *ctx, FsearchDatabaseEntry *entry) {
    if (++ctx->num_processed % 4096 == 0 && g_cancellable_is_cancelled(ctx->cancellable)) {
        return false;
    }
    // The size of a folder already includes everything below it
    if (g_hash_table_size(ctx->folders) == 0 || !is_covered(ctx, db_entry_get_parent(entry))) {
        ctx->size += db_entry_get_size(entry);
    }
    return true;
}

static bool
add_sizes_of_chunks(TotalSizeContext *ctx, FsearchDatabaseChunkedArray *array) {
    if (!array) {
        return true;
    }
    g_autoptr(DynamicArray) chunks = fsearch_database_chunked_array_get_chunks(array);
    for (uint32_t i = 0; i < darray_get_num_items(chunks); ++i) {
        DynamicArray *chunk = darray_get_item(chunks, i);
        const uint32_t num_entries = darray_get_num_items(chunk);
        for (uint32_t j = 0; j < num_entries; ++j) {
            if (!add_size(ctx, darray_get_item(chunk, j))) {
                return false;
            }
        }
    }
    return true;
}

static bool
add_sizes_of_selection(TotalSizeContext *ctx, GHashTable *selection) {
    GHashTableIter iter;
    gpointer entry = NULL;
    g_hash_table_iter_init(&iter, selection);
    while (g_hash_table_iter_next(&iter, &entry, NULL)) {
        if (!add_size(ctx, entry)) {
            return false;
        }
    }
    return true;
}

// Returns -1 if it was cancelled
static int64_t
get_total_size(FsearchDatabaseSearchView *view, GCancellable *cancellable) {
    g_autoptr(GHashTable) folders = fsearch_selection_new();
    if (view->folder_chunks) {
        g_autoptr(DynamicArray) chunks = fsearch_database_chunked_array_get_chunks(view->folder_chunks);
        for (uint32_t i = 0; i < darray_get_num_items(chunks); ++i) {
            fsearch_selection_select_all(folders, darray_get_item(chunks, i));
        }
    }
    g_autoptr(GHashTable) covered = g_hash_table_new(g_direct_hash, g_direct_equal);
    TotalSizeContext ctx = {.folders = folders, .covered = covered, .cancellable = cancellable};
    return add_sizes_of_chunks(&ctx, view->folder_chunks) && add_sizes_of_chunks(&ctx, view->file_chunks) ? ctx.size : -1;
}

static int64_t
get_total_size_selected(FsearchDatabaseSearchView *view, GCancellable *cancellable) {
    g_autoptr(GHashTable) covered = g_hash_table_new(g_direct_hash, g_direct_equal);
    TotalSizeContext ctx = {.folders = view->folder_selection, .covered = covered, .cancellable = cancellable};
    return add_sizes_of_selection(&ctx, view->folder_selection) && add_sizes_of_selection(&ctx, view->file_selection)
             ? ctx.size
             : -1;
}

FsearchDatabaseSearchInfo *
fsearch_database_search_view_get_info_with_sizes(FsearchDatabaseSearchView *view, GCancellable *cancellable) {
    g_return_val_if_fail(view, NULL);

    if (view->total_size < 0) {
        view->total_size = get_total_size(view, cancellable);
    }
    const int64_t total_size_selected = view->total_size >= 0 ? get_total_size_selected(view, cancellable) : -1;
    if (total_size_selected < 0) {
        return NULL;
    }
    FsearchDatabaseSearchInfo *info = fsearch_database_search_view_get_info(view);
    fsearch_database_search_info_set_total_sizes(info, view->total_size, total_size_selected);
    return info;
}

FsearchQuery *
fsearch_database_search_view_get_query(FsearchDatabaseSearchView *view) {
    g_return_val_if_fail(view, NULL);
    return fsearch_query_ref(view->query);
}