#pragma once

#include "fsearch_array.h"
#include "fsearch_database_entry_info.h"
#include "fsearch_database_exclude_manager.h"
#include "fsearch_database_include_manager.h"
#include "fsearch_database_index.h"
#include "fsearch_database_index_properties.h"
#include "fsearch_export.h"
#include "fsearch_query.h"
#include "fsearch_selection_type.h"
#include "fsearch_sort_direction.h"

#include <glib.h>
#include <stdint.h>

typedef struct FsearchDatabaseWork FsearchDatabaseWork;

typedef enum FsearchDatabaseWorkKind {
    FSEARCH_DATABASE_WORK_LOAD_FROM_FILE,
    FSEARCH_DATABASE_WORK_RESCAN,
    FSEARCH_DATABASE_WORK_RESCAN_INDEX,
    FSEARCH_DATABASE_WORK_RESCAN_INDEX_FINISHED,
    FSEARCH_DATABASE_WORK_SAVE_TO_FILE,
    FSEARCH_DATABASE_WORK_SCAN,
    FSEARCH_DATABASE_WORK_SCAN_FINISHED,
    FSEARCH_DATABASE_WORK_SEARCH,
    FSEARCH_DATABASE_WORK_READ_FILES,
    FSEARCH_DATABASE_WORK_FILES_READ,
    FSEARCH_DATABASE_WORK_SORT,
    FSEARCH_DATABASE_WORK_GET_ITEM_INFO,
    FSEARCH_DATABASE_WORK_GET_TOTAL_SIZE,
    FSEARCH_DATABASE_WORK_EXPORT,
    FSEARCH_DATABASE_WORK_NOTIFY_ITEMS_REMOVED,
    FSEARCH_DATABASE_WORK_NOTIFY_RUN_HISTORY_CHANGED,
    FSEARCH_DATABASE_WORK_MODIFY_SELECTION,
    FSEARCH_DATABASE_WORK_QUIT,
    NUM_FSEARCH_DATABASE_WORK_KINDS,
} FsearchDatabaseWorkKind;

FsearchDatabaseWork *
fsearch_database_work_ref(FsearchDatabaseWork *work);

void
fsearch_database_work_unref(FsearchDatabaseWork *work);

FsearchDatabaseWork *
fsearch_database_work_new_quit(void);

FsearchDatabaseWork *
fsearch_database_work_new_rescan(void);

FsearchDatabaseWork *
fsearch_database_work_new_rescan_index(const char *root_path);

FsearchDatabaseWork *
fsearch_database_work_new_rescan_index_finished(FsearchDatabaseIndex *new_index, GCancellable *cancellable);

const char *
fsearch_database_work_rescan_index_get_path(FsearchDatabaseWork *work);

FsearchDatabaseIndex *
fsearch_database_work_rescan_index_finished_get_index(FsearchDatabaseWork *work);

DynamicArray *
fsearch_database_work_notify_items_removed_get_item_paths(FsearchDatabaseWork *work);

// NULL if the items weren't renamed
DynamicArray *
fsearch_database_work_notify_items_removed_get_new_item_paths(FsearchDatabaseWork *work);

FsearchDatabaseWork *
fsearch_database_work_new_scan(FsearchDatabaseIncludeManager *include_manager,
                               FsearchDatabaseExcludeManager *exclude_manager,
                               FsearchDatabaseIndexPropertyFlags flags);

FsearchDatabaseWork *
fsearch_database_work_new_scan_finished(void *index_store,
                                        void *(*index_ref_func)(void *),
                                        void (*index_free_func)(void *),
                                        GCancellable *cancellable);

FsearchDatabaseWork *
fsearch_database_work_new_modify_selection(guint view_id,
                                           FsearchSelectionType selection_type,
                                           int32_t idx_1,
                                           int32_t idx_2);

FsearchDatabaseWork *
fsearch_database_work_new_search(guint view_id,
                                 FsearchQuery *query,
                                 FsearchDatabaseIndexProperty sort_order,
                                 FsearchSortDirection sort_direction);

// Reads the files which are needed for the results of `query`, see fsearch_file_tests.h
FsearchDatabaseWork *
fsearch_database_work_new_read_files(guint view_id, FsearchQuery *query);

// Some of the files were read, so there might be new results
FsearchDatabaseWork *
fsearch_database_work_new_files_read(guint view_id, FsearchQuery *query);

FsearchDatabaseWork *
fsearch_database_work_new_sort(guint view_id, FsearchDatabaseIndexProperty sort_order, FsearchSortDirection sort_direction);

// Adds up the sizes of all results and of the selection of a view, "total-size-ready" is emitted when it's done
FsearchDatabaseWork *
fsearch_database_work_new_get_total_size(guint view_id);

// Writes all results of the view to `file`. `columns`: see fsearch_export_parse_columns()
FsearchDatabaseWork *
fsearch_database_work_new_export(guint view_id, GFile *file, FsearchExportFormat format, GArray *columns);

GFile *
fsearch_database_work_export_get_file(FsearchDatabaseWork *work);

FsearchExportFormat
fsearch_database_work_export_get_format(FsearchDatabaseWork *work);

GArray *
fsearch_database_work_export_get_columns(FsearchDatabaseWork *work);

FsearchDatabaseWork *
fsearch_database_work_new_get_item_info(guint view_id, guint index, FsearchDatabaseEntryInfoFlags flags);

FsearchDatabaseWork *
fsearch_database_work_new_notify_items_removed(DynamicArray *item_paths);

// Folders which are monitored find out on their own, so this only matters for all others
FsearchDatabaseWork *
fsearch_database_work_new_notify_items_renamed(DynamicArray *old_item_paths, DynamicArray *new_item_paths);

FsearchDatabaseWork *
fsearch_database_work_new_notify_run_history_changed(void);

FsearchDatabaseWork *
fsearch_database_work_new_load(void);

FsearchDatabaseWork *
fsearch_database_work_new_save(void);

FsearchDatabaseWorkKind
fsearch_database_work_get_kind(FsearchDatabaseWork *work);

GCancellable *
fsearch_database_work_get_cancellable(FsearchDatabaseWork *work);

void
fsearch_database_work_cancel(FsearchDatabaseWork *work);

guint
fsearch_database_work_get_view_id(FsearchDatabaseWork *work);

int32_t
fsearch_database_work_modify_selection_get_start_idx(FsearchDatabaseWork *work);

int32_t
fsearch_database_work_modify_selection_get_end_idx(FsearchDatabaseWork *work);

FsearchSelectionType
fsearch_database_work_modify_selection_get_type(FsearchDatabaseWork *work);

// Also for READ_FILES and FILES_READ
FsearchQuery *
fsearch_database_work_search_get_query(FsearchDatabaseWork *work);

FsearchDatabaseIndexProperty
fsearch_database_work_search_get_sort_order(FsearchDatabaseWork *work);

FsearchSortDirection
fsearch_database_work_search_get_sort_direction(FsearchDatabaseWork *work);

FsearchDatabaseIndexProperty
fsearch_database_work_sort_get_sort_order(FsearchDatabaseWork *work);

FsearchSortDirection
fsearch_database_work_sort_get_sort_direction(FsearchDatabaseWork *work);

void *
fsearch_database_work_scan_finished_get_index_store(FsearchDatabaseWork *work);

FsearchDatabaseIncludeManager *
fsearch_database_work_scan_get_include_manager(FsearchDatabaseWork *work);

FsearchDatabaseExcludeManager *
fsearch_database_work_scan_get_exclude_manager(FsearchDatabaseWork *work);

FsearchDatabaseIndexPropertyFlags
fsearch_database_work_scan_get_flags(FsearchDatabaseWork *work);

guint
fsearch_database_work_item_info_get_index(FsearchDatabaseWork *work);

FsearchDatabaseEntryInfoFlags
fsearch_database_work_item_info_get_flags(FsearchDatabaseWork *work);

const char *
fsearch_database_work_to_string(FsearchDatabaseWork *work);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(FsearchDatabaseWork, fsearch_database_work_unref)