#pragma once

#include <gio/gio.h>

#include "fsearch_database_entry_info.h"
#include "fsearch_database_index_store.h"
#include "fsearch_database_info.h"
#include "fsearch_database_search_info.h"
#include "fsearch_database_work.h"
#include "fsearch_result.h"

G_BEGIN_DECLS

#define FSEARCH_TYPE_DATABASE fsearch_database_get_type()
G_DECLARE_FINAL_TYPE(FsearchDatabase, fsearch_database, FSEARCH, DATABASE, GObject)

typedef void
(*FsearchDatabaseForeachFunc)(FsearchDatabaseEntry *entry, gpointer user_data);

// Saves the index to another file from now on. The current file gets deleted as soon as the new one is complete.
void
fsearch_database_move_file(FsearchDatabase *self, const char *path);

void
fsearch_database_queue_work(FsearchDatabase *self, FsearchDatabaseWork *work);

// Cancels the most recently queued scan (SCAN/RESCAN/RESCAN_INDEX), however it was triggered.
// No-op if none is pending. Only the filesystem walk can be aborted, not applying its results.
void
fsearch_database_cancel_scan(FsearchDatabase *self);

// For searches which don't belong to a window. Can block while the database is busy, so it must not be used in the main
// thread. Returns NULL if there's no index.
FsearchDatabaseIndexStore *
fsearch_database_get_store(FsearchDatabase *self);

FsearchResult
fsearch_database_try_get_search_info(FsearchDatabase *self, uint32_t view_id, FsearchDatabaseSearchInfo **info_out);

FsearchResult
fsearch_database_try_get_database_info(FsearchDatabase *self, FsearchDatabaseInfo * *info_out);

FsearchResult
fsearch_database_rescan_blocking(FsearchDatabase *self);

void
fsearch_database_selection_foreach(FsearchDatabase *self,
                                   uint32_t view_id,
                                   FsearchDatabaseForeachFunc func,
                                   gpointer user_data);

// The index of the first result at or after `start_idx` whose name starts with `name_prefix`. With NULL it's the one which
// was opened the most. Returns -1 if there's none.
int64_t
fsearch_database_find_result(FsearchDatabase *self, uint32_t view_id, const char *name_prefix, uint32_t start_idx);

FsearchResult
fsearch_database_try_get_item_info(FsearchDatabase *self,
                                   uint32_t view_id,
                                   uint32_t idx,
                                   FsearchDatabaseEntryInfoFlags flags,
                                   FsearchDatabaseEntryInfo **info_out);

FsearchDatabase *
fsearch_database_new(GFile *file,
                     FsearchDatabaseIncludeManager *include_manager,
                     FsearchDatabaseExcludeManager *exclude_manager,
                     FsearchDatabaseIndexPropertyFlags index_flags);

G_END_DECLS