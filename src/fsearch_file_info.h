#pragma once

#include "fsearch_database_entry.h"
#include "fsearch_database_index_properties.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

// Entries of file lists have no owner
#define FSEARCH_FILE_INFO_UNKNOWN_USER UINT32_MAX

// Everything the index stores about a file or folder besides its name. Both the scanner and the live updates get their
// data from here, so a new property only has to be added in one place.
typedef struct FsearchFileInfo {
    off_t size;
    int64_t mtime;
    int64_t atime;
    int64_t creation_time; // 0 if unknown, many file systems don't store it
    uint32_t uid;
    uint32_t mode;
    dev_t device;
    bool is_dir;
} FsearchFileInfo;

// `name` is relative to the folder `dir_fd`, or a full path. Symbolic links aren't followed.
// `flags`: properties the caller needs. The creation time is slower to get and only set if it's one of them.
bool
fsearch_file_info_get(int dir_fd, const char *name, FsearchDatabaseIndexPropertyFlags flags, FsearchFileInfo *info);

FsearchDatabaseEntry *
fsearch_file_info_new_entry(const FsearchFileInfo *info,
                            FsearchDatabaseIndexPropertyFlags flags,
                            const char *name,
                            size_t name_len,
                            FsearchDatabaseEntry *parent);

// The properties for which `entry` doesn't match `info` anymore
FsearchDatabaseIndexPropertyFlags
fsearch_file_info_get_changes(const FsearchFileInfo *info, FsearchDatabaseEntry *entry);

void
fsearch_file_info_update_entry(const FsearchFileInfo *info, FsearchDatabaseEntry *entry);
