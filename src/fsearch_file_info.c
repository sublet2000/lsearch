#include "fsearch_file_info.h"

#include <config.h>
#include <errno.h>
#include <fcntl.h>
#include <glib.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>

#ifdef HAVE_STATX
static bool
get_with_statx(int dir_fd, const char *name, int stat_flags, FsearchFileInfo *info) {
    struct statx stx;
    if (statx(dir_fd, name, stat_flags, STATX_BASIC_STATS | STATX_BTIME, &stx)) {
        return false;
    }
    *info = (FsearchFileInfo){
        .size = (off_t)stx.stx_size,
        .mtime = stx.stx_mtime.tv_sec,
        .atime = stx.stx_atime.tv_sec,
        .creation_time = stx.stx_mask & STATX_BTIME ? stx.stx_btime.tv_sec : 0,
        .uid = stx.stx_uid,
        .mode = stx.stx_mode,
        .device = makedev(stx.stx_dev_major, stx.stx_dev_minor),
        .is_dir = S_ISDIR(stx.stx_mode),
    };
    return true;
}
#endif

bool
fsearch_file_info_get(int dir_fd, const char *name, FsearchDatabaseIndexPropertyFlags flags, FsearchFileInfo *info) {
    g_return_val_if_fail(name, false);
    g_return_val_if_fail(info, false);

    int stat_flags = AT_SYMLINK_NOFOLLOW;
#ifdef AT_NO_AUTOMOUNT
    stat_flags |= AT_NO_AUTOMOUNT;
#endif

#ifdef HAVE_STATX
    if (flags & DATABASE_INDEX_PROPERTY_FLAG_CREATION_TIME) {
        if (get_with_statx(dir_fd, name, stat_flags, info)) {
            return true;
        }
        if (errno != ENOSYS && errno != EPERM) {
            return false;
        }
        // An old kernel or a sandbox without statx, use the normal way
    }
#endif

    struct stat st;
    if (fstatat(dir_fd, name, &st, stat_flags)) {
        return false;
    }
    *info = (FsearchFileInfo){
        .size = st.st_size,
        .mtime = st.st_mtime,
        .atime = st.st_atime,
        .uid = st.st_uid,
        .mode = st.st_mode,
        .device = st.st_dev,
        .is_dir = S_ISDIR(st.st_mode),
    };
    return true;
}

typedef struct {
    FsearchDatabaseIndexProperty property;
    FsearchDatabaseIndexPropertyFlags flag;
    int64_t value;
} FileInfoValue;

// The values which are stored as they are. The size is missing, because it also affects the parent folders.
#define NUM_FILE_INFO_VALUES 5
static inline void
get_values(const FsearchFileInfo *info, FileInfoValue values[NUM_FILE_INFO_VALUES]) {
    values[0] = (FileInfoValue){DATABASE_INDEX_PROPERTY_MODIFICATION_TIME,
                                DATABASE_INDEX_PROPERTY_FLAG_MODIFICATION_TIME,
                                info->mtime};
    values[1] = (FileInfoValue){DATABASE_INDEX_PROPERTY_ACCESS_TIME,
                                DATABASE_INDEX_PROPERTY_FLAG_ACCESS_TIME,
                                info->atime};
    values[2] = (FileInfoValue){DATABASE_INDEX_PROPERTY_CREATION_TIME,
                                DATABASE_INDEX_PROPERTY_FLAG_CREATION_TIME,
                                info->creation_time};
    values[3] = (FileInfoValue){DATABASE_INDEX_PROPERTY_OWNER, DATABASE_INDEX_PROPERTY_FLAG_OWNER, info->uid};
    values[4] = (FileInfoValue){DATABASE_INDEX_PROPERTY_PERMISSIONS,
                                DATABASE_INDEX_PROPERTY_FLAG_PERMISSIONS,
                                info->mode & 07777};
}

static void
set_values(const FsearchFileInfo *info, FsearchDatabaseEntry *entry) {
    const FsearchDatabaseIndexPropertyFlags entry_flags = db_entry_get_attribute_flags(entry);
    FileInfoValue values[NUM_FILE_INFO_VALUES];
    get_values(info, values);
    for (uint32_t i = 0; i < G_N_ELEMENTS(values); ++i) {
        if (entry_flags & values[i].flag) {
            db_entry_set_number(entry, values[i].property, values[i].value);
        }
    }
}

FsearchDatabaseEntry *
fsearch_file_info_new_entry(const FsearchFileInfo *info,
                            FsearchDatabaseIndexPropertyFlags flags,
                            const char *name,
                            size_t name_len,
                            FsearchDatabaseEntry *parent) {
    FsearchDatabaseEntry *entry = db_entry_new_with_name_len(flags,
                                                             name,
                                                             name_len,
                                                             NULL,
                                                             info->is_dir ? DATABASE_ENTRY_TYPE_FOLDER
                                                                          : DATABASE_ENTRY_TYPE_FILE);
    set_values(info, entry);
    if (!info->is_dir) {
        // The size of a folder is the sum of everything below it, not the size which the file system reports
        db_entry_set_size(entry, info->size);
    }
    if (parent) {
        // Last, because this adds the size of the entry to its parents
        db_entry_set_parent(entry, parent);
    }
    return entry;
}

FsearchDatabaseIndexPropertyFlags
fsearch_file_info_get_changes(const FsearchFileInfo *info, FsearchDatabaseEntry *entry) {
    FsearchDatabaseIndexPropertyFlags changes = DATABASE_INDEX_PROPERTY_FLAG_NONE;

    FileInfoValue values[NUM_FILE_INFO_VALUES];
    get_values(info, values);
    for (uint32_t i = 0; i < G_N_ELEMENTS(values); ++i) {
        int64_t old_value = 0;
        if (db_entry_get_number(entry, values[i].property, &old_value) && old_value != values[i].value) {
            changes |= values[i].flag;
        }
    }
    if (!info->is_dir && db_entry_get_size(entry) != info->size) {
        changes |= DATABASE_INDEX_PROPERTY_FLAG_SIZE;
    }
    return changes;
}

void
fsearch_file_info_update_entry(const FsearchFileInfo *info, FsearchDatabaseEntry *entry) {
    set_values(info, entry);
    if (!info->is_dir) {
        db_entry_set_size(entry, info->size);
    }
}
