#pragma once

#include <gio/gio.h>
#include <glib.h>

#include "fsearch_database_entry.h"
#include "fsearch_query.h"
#include "fsearch_query_highlights.h"

G_BEGIN_DECLS

#define FSEARCH_TYPE_DATABASE_ENTRY_INFO (fsearch_database_entry_info_get_type())

typedef struct _FsearchDatabaseEntryInfo FsearchDatabaseEntryInfo;

typedef enum {
    FSEARCH_DATABASE_ENTRY_INFO_FLAG_NAME = 1 << 0,
    FSEARCH_DATABASE_ENTRY_INFO_FLAG_PATH = 1 << 1,
    FSEARCH_DATABASE_ENTRY_INFO_FLAG_SIZE = 1 << 2,
    FSEARCH_DATABASE_ENTRY_INFO_FLAG_MODIFICATION_TIME = 1 << 3,
    FSEARCH_DATABASE_ENTRY_INFO_FLAG_ACCESS_TIME = 1 << 4,
    FSEARCH_DATABASE_ENTRY_INFO_FLAG_CREATION_TIME = 1 << 5,
    FSEARCH_DATABASE_ENTRY_INFO_FLAG_STATUS_CHANGE_TIME = 1 << 6,
    FSEARCH_DATABASE_ENTRY_INFO_FLAG_PATH_FULL = 1 << 7,
    FSEARCH_DATABASE_ENTRY_INFO_FLAG_SELECTED = 1 << 8,
    FSEARCH_DATABASE_ENTRY_INFO_FLAG_INDEX = 1 << 9,
    FSEARCH_DATABASE_ENTRY_INFO_FLAG_EXTENSION = 1 << 10,
    FSEARCH_DATABASE_ENTRY_INFO_FLAG_HIGHLIGHTS = 1 << 11,
    FSEARCH_DATABASE_ENTRY_INFO_FLAG_OWNER = 1 << 12,
    FSEARCH_DATABASE_ENTRY_INFO_FLAG_PERMISSIONS = 1 << 13,
    FSEARCH_DATABASE_ENTRY_INFO_FLAG_RUN_COUNT = 1 << 14,
    FSEARCH_DATABASE_ENTRY_INFO_FLAG_LAST_RUN_TIME = 1 << 15,
} FsearchDatabaseEntryInfoFlags;

#define FSEARCH_DATABASE_ENTRY_INFO_FLAG_ALL                                                                               \
    (FSEARCH_DATABASE_ENTRY_INFO_FLAG_NAME | FSEARCH_DATABASE_ENTRY_INFO_FLAG_PATH | FSEARCH_DATABASE_ENTRY_INFO_FLAG_SIZE \
     | FSEARCH_DATABASE_ENTRY_INFO_FLAG_MODIFICATION_TIME | FSEARCH_DATABASE_ENTRY_INFO_FLAG_PATH_FULL                     \
     | FSEARCH_DATABASE_ENTRY_INFO_FLAG_SELECTED | FSEARCH_DATABASE_ENTRY_INFO_FLAG_INDEX                                  \
     | FSEARCH_DATABASE_ENTRY_INFO_FLAG_ACCESS_TIME | FSEARCH_DATABASE_ENTRY_INFO_FLAG_CREATION_TIME                       \
     | FSEARCH_DATABASE_ENTRY_INFO_FLAG_OWNER | FSEARCH_DATABASE_ENTRY_INFO_FLAG_PERMISSIONS                               \
     | FSEARCH_DATABASE_ENTRY_INFO_FLAG_RUN_COUNT | FSEARCH_DATABASE_ENTRY_INFO_FLAG_LAST_RUN_TIME                         \
     | FSEARCH_DATABASE_ENTRY_INFO_FLAG_EXTENSION | FSEARCH_DATABASE_ENTRY_INFO_FLAG_HIGHLIGHTS)

GType
fsearch_database_entry_info_get_type(void);

FsearchDatabaseEntryInfo *
fsearch_database_entry_info_ref(FsearchDatabaseEntryInfo *info);

void
fsearch_database_entry_info_unref(FsearchDatabaseEntryInfo *info);

FsearchDatabaseEntryInfo *
fsearch_database_entry_info_new(FsearchDatabaseEntry *entry,
                                FsearchQuery *query,
                                uint32_t idx,
                                bool is_selected,
                                FsearchDatabaseEntryInfoFlags flags);

GString *
fsearch_database_entry_info_get_name(FsearchDatabaseEntryInfo *info);

GString *
fsearch_database_entry_info_get_path(FsearchDatabaseEntryInfo *info);

GString *
fsearch_database_entry_info_get_extension(FsearchDatabaseEntryInfo *info);

GString *
fsearch_database_entry_info_get_path_full(FsearchDatabaseEntryInfo *info);

time_t
fsearch_database_entry_info_get_mtime(FsearchDatabaseEntryInfo *info);

// The following properties are optional, these functions return -1 if they aren't indexed
int64_t
fsearch_database_entry_info_get_atime(FsearchDatabaseEntryInfo *info);

// 0 if the file system doesn't store it
int64_t
fsearch_database_entry_info_get_creation_time(FsearchDatabaseEntryInfo *info);

// User ID
int64_t
fsearch_database_entry_info_get_owner(FsearchDatabaseEntryInfo *info);

// 0 if it has never been opened
int64_t
fsearch_database_entry_info_get_run_count(FsearchDatabaseEntryInfo *info);

int64_t
fsearch_database_entry_info_get_last_run_time(FsearchDatabaseEntryInfo *info);

// Permission bits, including set-user-ID, set-group-ID and the sticky bit
int64_t
fsearch_database_entry_info_get_permissions(FsearchDatabaseEntryInfo *info);

off_t
fsearch_database_entry_info_get_size(FsearchDatabaseEntryInfo *info);

bool
fsearch_database_entry_info_get_selected(FsearchDatabaseEntryInfo *info);

uint32_t
fsearch_database_entry_info_get_index(FsearchDatabaseEntryInfo *info);

FsearchQueryHighlights *
fsearch_database_entry_info_get_highlights(FsearchDatabaseEntryInfo *info);

// Whether it comes from a file list, so the file itself is possibly not available
bool
fsearch_database_entry_info_is_in_file_list(FsearchDatabaseEntryInfo *info);

FsearchDatabaseEntryType
fsearch_database_entry_info_get_entry_type(FsearchDatabaseEntryInfo *info);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(FsearchDatabaseEntryInfo, fsearch_database_entry_info_unref)

G_END_DECLS