#include "fsearch_file_info.h"

#include <fcntl.h>
#include <glib.h>
#include <sys/stat.h>

bool
fsearch_file_info_get(int dir_fd, const char *name, FsearchDatabaseIndexPropertyFlags flags, FsearchFileInfo *info) {
    g_return_val_if_fail(name, false);
    g_return_val_if_fail(info, false);

    int stat_flags = AT_SYMLINK_NOFOLLOW;
#ifdef AT_NO_AUTOMOUNT
    stat_flags |= AT_NO_AUTOMOUNT;
#endif

    struct stat st;
    if (fstatat(dir_fd, name, &st, stat_flags)) {
        return false;
    }
    *info = (FsearchFileInfo){
        .size = st.st_size,
        .mtime = st.st_mtime,
        .atime = st.st_atime,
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
#define NUM_FILE_INFO_VALUES 2
static inline void
get_values(const FsearchFileInfo *info, FileInfoValue values[NUM_FILE_INFO_VALUES]) {
    values[0] = (FileInfoValue){DATABASE_INDEX_PROPERTY_MODIFICATION_TIME,
                                DATABASE_INDEX_PROPERTY_FLAG_MODIFICATION_TIME,
                                info->mtime};
    values[1] = (FileInfoValue){DATABASE_INDEX_PROPERTY_ACCESS_TIME,
                                DATABASE_INDEX_PROPERTY_FLAG_ACCESS_TIME,
                                info->atime};
}

static void
set_values(const FsearchFileInfo *info, FsearchDatabaseEntry *entry) {
    const FsearchDatabaseIndexPropertyFlags entry_flags = db_entry_get_attribute_flags(entry);
    FileInfoValue values[NUM_FILE_INFO_VALUES];
    get_values(info, values);
    for (uint32_t i = 0; i < G_N_ELEMENTS(values); ++i) {
        if (entry_flags & values[i].flag) {
            db_entry_set_attribute(entry, values[i].property, &values[i].value, sizeof(values[i].value));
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
        if (db_entry_get_attribute(entry, values[i].property, &old_value, sizeof(old_value))
            && old_value != values[i].value) {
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
