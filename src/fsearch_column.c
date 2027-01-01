#include "fsearch_column.h"

#include "fsearch_file_info.h"
#include "fsearch_file_utils.h"

#include <glib/gi18n.h>
#include <errno.h>
#include <pwd.h>
#include <stddef.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

// The name column can't be hidden
#define ALWAYS_VISIBLE SIZE_MAX

// In the default order
static const FsearchColumn columns[] = {
    {DATABASE_INDEX_PROPERTY_NAME, "name", DATABASE_INDEX_PROPERTY_NAME_STRING, N_("Name"), false, true, 230,
     ALWAYS_VISIBLE, offsetof(FsearchConfig, name_column_width)},
    {DATABASE_INDEX_PROPERTY_PATH, "path", DATABASE_INDEX_PROPERTY_PATH_STRING, N_("Path"), false, true, 230,
     offsetof(FsearchConfig, show_path_column), offsetof(FsearchConfig, path_column_width)},
    {DATABASE_INDEX_PROPERTY_EXTENSION, "extension", DATABASE_INDEX_PROPERTY_EXTENSION_STRING, N_("Extension"), false,
     false, 100, offsetof(FsearchConfig, show_extension_column), offsetof(FsearchConfig, extension_column_width)},
    {DATABASE_INDEX_PROPERTY_FILETYPE, "type", DATABASE_INDEX_PROPERTY_FILETYPE_STRING, N_("Type"), false, false, 100,
     offsetof(FsearchConfig, show_type_column), offsetof(FsearchConfig, type_column_width)},
    {DATABASE_INDEX_PROPERTY_SIZE, "size", DATABASE_INDEX_PROPERTY_SIZE_STRING, N_("Size"), true, true, 75,
     offsetof(FsearchConfig, show_size_column), offsetof(FsearchConfig, size_column_width)},
    {DATABASE_INDEX_PROPERTY_MODIFICATION_TIME, "modified", DATABASE_INDEX_PROPERTY_MODIFICATION_TIME_STRING,
     N_("Date Modified"), false, true, 125, offsetof(FsearchConfig, show_modified_column),
     offsetof(FsearchConfig, modified_column_width)},
    {DATABASE_INDEX_PROPERTY_CREATION_TIME, "created", DATABASE_INDEX_PROPERTY_CREATION_TIME_STRING, N_("Date Created"),
     false, true, 125, offsetof(FsearchConfig, show_created_column), offsetof(FsearchConfig, created_column_width)},
    {DATABASE_INDEX_PROPERTY_ACCESS_TIME, "accessed", DATABASE_INDEX_PROPERTY_ACCESS_TIME_STRING, N_("Date Accessed"),
     false, true, 125, offsetof(FsearchConfig, show_accessed_column), offsetof(FsearchConfig, accessed_column_width)},
    {DATABASE_INDEX_PROPERTY_OWNER, "owner", DATABASE_INDEX_PROPERTY_OWNER_STRING, N_("Owner"), false, true, 100,
     offsetof(FsearchConfig, show_owner_column), offsetof(FsearchConfig, owner_column_width)},
    {DATABASE_INDEX_PROPERTY_PERMISSIONS, "permissions", DATABASE_INDEX_PROPERTY_PERMISSIONS_STRING, N_("Permissions"),
     false, true, 100, offsetof(FsearchConfig, show_permissions_column),
     offsetof(FsearchConfig, permissions_column_width)},
    {DATABASE_INDEX_PROPERTY_RUN_COUNT, "runs", DATABASE_INDEX_PROPERTY_RUN_COUNT_STRING, N_("Run Count"), true, false,
     75, offsetof(FsearchConfig, show_runs_column), offsetof(FsearchConfig, runs_column_width)},
    {DATABASE_INDEX_PROPERTY_LAST_RUN_TIME, "last-run", DATABASE_INDEX_PROPERTY_LAST_RUN_TIME_STRING, N_("Date Run"),
     false, false, 125, offsetof(FsearchConfig, show_last_run_column), offsetof(FsearchConfig, last_run_column_width)},
};

const FsearchColumn *
fsearch_column_get_for_property(FsearchDatabaseIndexProperty property) {
    for (uint32_t i = 0; i < G_N_ELEMENTS(columns); ++i) {
        if (columns[i].property == property) {
            return &columns[i];
        }
    }
    return NULL;
}

const FsearchColumn *
fsearch_column_get_for_id(const char *id) {
    for (uint32_t i = 0; i < G_N_ELEMENTS(columns); ++i) {
        if (g_strcmp0(columns[i].id, id) == 0) {
            return &columns[i];
        }
    }
    return NULL;
}

const FsearchColumn *
fsearch_column_get_for_sort_name(const char *sort_name) {
    for (uint32_t i = 0; i < G_N_ELEMENTS(columns); ++i) {
        if (g_strcmp0(columns[i].sort_name, sort_name) == 0) {
            return &columns[i];
        }
    }
    return NULL;
}

GPtrArray *
fsearch_column_get_all(const char *order) {
    GPtrArray *result = g_ptr_array_new();

    g_auto(GStrv) ids = g_strsplit(order ? order : "", ",", -1);
    for (uint32_t i = 0; ids[i]; ++i) {
        const FsearchColumn *column = fsearch_column_get_for_id(g_strstrip(ids[i]));
        if (column && !g_ptr_array_find(result, column, NULL)) {
            g_ptr_array_add(result, (gpointer)column);
        }
    }
    for (uint32_t i = 0; i < G_N_ELEMENTS(columns); ++i) {
        if (!g_ptr_array_find(result, &columns[i], NULL)) {
            g_ptr_array_add(result, (gpointer)&columns[i]);
        }
    }
    return result;
}

bool
fsearch_column_is_available(const FsearchColumn *column, FsearchDatabaseIndexPropertyFlags index_flags) {
    return !fsearch_database_index_property_is_set(DATABASE_INDEX_PROPERTY_FLAG_OPTIONAL, column->property)
        || fsearch_database_index_property_is_set(index_flags, column->property);
}

bool
fsearch_column_get_visible(const FsearchColumn *column, const FsearchConfig *config) {
    return column->config_visible_offset == ALWAYS_VISIBLE
        || G_STRUCT_MEMBER(bool, config, column->config_visible_offset);
}

void
fsearch_column_set_visible(const FsearchColumn *column, FsearchConfig *config, bool visible) {
    if (column->config_visible_offset != ALWAYS_VISIBLE) {
        G_STRUCT_MEMBER(bool, config, column->config_visible_offset) = visible;
    }
}

uint32_t
fsearch_column_get_width(const FsearchColumn *column, const FsearchConfig *config) {
    return G_STRUCT_MEMBER(uint32_t, config, column->config_width_offset);
}

void
fsearch_column_set_width(const FsearchColumn *column, FsearchConfig *config, uint32_t width) {
    G_STRUCT_MEMBER(uint32_t, config, column->config_width_offset) = width;
}

char *
fsearch_column_format_time(int64_t seconds, const char *format) {
    if (!format || !*format) {
        format = FSEARCH_COLUMN_DEFAULT_DATE_FORMAT;
    }
    const time_t time = seconds;
    struct tm tm = {};
    char text[200] = "";
    if (!localtime_r(&time, &tm) || strftime(text, sizeof(text), format, &tm) == 0) {
        return g_strdup("");
    }
    // The names of months and days are in the encoding of the locale
    return g_utf8_validate(text, -1, NULL) ? g_strdup(text) : g_locale_to_utf8(text, -1, NULL, NULL, NULL);
}

static char *
get_owner_text(uid_t uid) {
    // Looking up a user can be slow (e.g. with LDAP), and there are only a few different ones
    static GMutex mutex;
    static GHashTable *names = NULL;

    g_autoptr(GMutexLocker) locker = g_mutex_locker_new(&mutex);
    if (!names) {
        names = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL, g_free);
    }
    const char *name = g_hash_table_lookup(names, GUINT_TO_POINTER(uid));
    if (!name) {
        struct passwd pwd = {};
        struct passwd *found = NULL;
        g_autofree char *buffer = NULL;
        size_t size = 1024;
        int error = 0;
        do {
            size *= 2;
            buffer = g_realloc(buffer, size);
            error = getpwuid_r(uid, &pwd, buffer, size, &found);
        } while (error == ERANGE && size < 1024 * 1024);
        g_hash_table_insert(names,
                            GUINT_TO_POINTER(uid),
                            error == 0 && found ? g_filename_display_name(found->pw_name)
                                                : g_strdup_printf("%u", (unsigned int)uid));
        name = g_hash_table_lookup(names, GUINT_TO_POINTER(uid));
    }
    return g_strdup(name);
}

static char *
get_permissions_text(mode_t mode) {
    // The same as ls, without the file type
    char text[] = "rwxrwxrwx";
    for (uint32_t i = 0; i < 9; ++i) {
        if (!(mode & (0400 >> i))) {
            text[i] = '-';
        }
    }
    if (mode & S_ISUID) {
        text[2] = mode & S_IXUSR ? 's' : 'S';
    }
    if (mode & S_ISGID) {
        text[5] = mode & S_IXGRP ? 's' : 'S';
    }
    if (mode & S_ISVTX) {
        text[8] = mode & S_IXOTH ? 't' : 'T';
    }
    return g_strdup(text);
}

static char *
get_text(FsearchDatabaseIndexProperty property, FsearchDatabaseEntryInfo *info, const char *time_format) {
    switch (property) {
    case DATABASE_INDEX_PROPERTY_NAME:
        return g_filename_display_name(fsearch_database_entry_info_get_name(info)->str);
    case DATABASE_INDEX_PROPERTY_PATH:
        return g_filename_display_name(fsearch_database_entry_info_get_path(info)->str);
    case DATABASE_INDEX_PROPERTY_EXTENSION:
        return g_filename_display_name(fsearch_database_entry_info_get_extension(info)->str);
    case DATABASE_INDEX_PROPERTY_FILETYPE:
        return fsearch_file_utils_get_file_type(fsearch_database_entry_info_get_name(info)->str,
                                                fsearch_database_entry_info_get_entry_type(info)
                                                    == DATABASE_ENTRY_TYPE_FOLDER);
    case DATABASE_INDEX_PROPERTY_MODIFICATION_TIME:
        return fsearch_column_format_time(fsearch_database_entry_info_get_mtime(info), time_format);
    case DATABASE_INDEX_PROPERTY_ACCESS_TIME: {
        const int64_t time = fsearch_database_entry_info_get_atime(info);
        return time >= 0 ? fsearch_column_format_time(time, time_format) : g_strdup("");
    }
    case DATABASE_INDEX_PROPERTY_CREATION_TIME: {
        const int64_t time = fsearch_database_entry_info_get_creation_time(info);
        return time > 0 ? fsearch_column_format_time(time, time_format) : g_strdup("");
    }
    case DATABASE_INDEX_PROPERTY_OWNER: {
        const int64_t uid = fsearch_database_entry_info_get_owner(info);
        return uid >= 0 && uid != FSEARCH_FILE_INFO_UNKNOWN_USER ? get_owner_text(uid) : g_strdup("");
    }
    case DATABASE_INDEX_PROPERTY_PERMISSIONS: {
        const int64_t mode = fsearch_database_entry_info_get_permissions(info);
        return mode >= 0 ? get_permissions_text(mode) : g_strdup("");
    }
    case DATABASE_INDEX_PROPERTY_RUN_COUNT: {
        const int64_t count = fsearch_database_entry_info_get_run_count(info);
        return count > 0 ? g_strdup_printf("%" G_GINT64_FORMAT, (gint64)count) : g_strdup("");
    }
    case DATABASE_INDEX_PROPERTY_LAST_RUN_TIME: {
        const int64_t time = fsearch_database_entry_info_get_last_run_time(info);
        return time > 0 ? fsearch_column_format_time(time, time_format) : g_strdup("");
    }
    default:
        g_return_val_if_reached(g_strdup(""));
    }
}

char *
fsearch_column_get_text(FsearchDatabaseIndexProperty property,
                        FsearchDatabaseEntryInfo *info,
                        FsearchSizeFormat size_format,
                        const char *date_format) {
    if (property == DATABASE_INDEX_PROPERTY_SIZE) {
        return fsearch_file_utils_get_size_formatted(fsearch_database_entry_info_get_size(info), size_format);
    }
    return get_text(property, info, date_format);
}

char *
fsearch_column_get_raw_text(FsearchDatabaseIndexProperty property, FsearchDatabaseEntryInfo *info) {
    switch (property) {
    case DATABASE_INDEX_PROPERTY_SIZE:
        return g_strdup_printf("%" G_GINT64_FORMAT, (gint64)fsearch_database_entry_info_get_size(info));
    case DATABASE_INDEX_PROPERTY_PATH_FULL:
        return g_strdup(fsearch_database_entry_info_get_path_full(info)->str);
    case DATABASE_INDEX_PROPERTY_NAME: {
        // The name itself is only available for display
        const char *path = fsearch_database_entry_info_get_path_full(info)->str;
        const bool is_root = fsearch_database_entry_info_get_path(info)->len == 0;
        const char *separator = strrchr(path, G_DIR_SEPARATOR);
        return g_strdup(!is_root && separator ? separator + 1 : path);
    }
    case DATABASE_INDEX_PROPERTY_PATH:
        return g_strdup(fsearch_database_entry_info_get_path(info)->str);
    case DATABASE_INDEX_PROPERTY_EXTENSION:
        return g_strdup(fsearch_database_entry_info_get_extension(info)->str);
    default:
        return get_text(property, info, "%Y-%m-%d %H:%M:%S");
    }
}

FsearchDatabaseEntryInfoFlags
fsearch_column_get_info_flags(FsearchDatabaseIndexProperty property) {
    switch (property) {
    case DATABASE_INDEX_PROPERTY_NAME:
        return FSEARCH_DATABASE_ENTRY_INFO_FLAG_NAME | FSEARCH_DATABASE_ENTRY_INFO_FLAG_PATH
             | FSEARCH_DATABASE_ENTRY_INFO_FLAG_PATH_FULL;
    case DATABASE_INDEX_PROPERTY_FILETYPE:
        return FSEARCH_DATABASE_ENTRY_INFO_FLAG_NAME;
    case DATABASE_INDEX_PROPERTY_PATH:
        return FSEARCH_DATABASE_ENTRY_INFO_FLAG_PATH;
    case DATABASE_INDEX_PROPERTY_PATH_FULL:
        return FSEARCH_DATABASE_ENTRY_INFO_FLAG_PATH_FULL;
    case DATABASE_INDEX_PROPERTY_EXTENSION:
        return FSEARCH_DATABASE_ENTRY_INFO_FLAG_EXTENSION;
    case DATABASE_INDEX_PROPERTY_SIZE:
        return FSEARCH_DATABASE_ENTRY_INFO_FLAG_SIZE;
    case DATABASE_INDEX_PROPERTY_MODIFICATION_TIME:
        return FSEARCH_DATABASE_ENTRY_INFO_FLAG_MODIFICATION_TIME;
    case DATABASE_INDEX_PROPERTY_ACCESS_TIME:
        return FSEARCH_DATABASE_ENTRY_INFO_FLAG_ACCESS_TIME;
    case DATABASE_INDEX_PROPERTY_CREATION_TIME:
        return FSEARCH_DATABASE_ENTRY_INFO_FLAG_CREATION_TIME;
    case DATABASE_INDEX_PROPERTY_OWNER:
        return FSEARCH_DATABASE_ENTRY_INFO_FLAG_OWNER;
    case DATABASE_INDEX_PROPERTY_PERMISSIONS:
        return FSEARCH_DATABASE_ENTRY_INFO_FLAG_PERMISSIONS;
    case DATABASE_INDEX_PROPERTY_RUN_COUNT:
        return FSEARCH_DATABASE_ENTRY_INFO_FLAG_RUN_COUNT;
    case DATABASE_INDEX_PROPERTY_LAST_RUN_TIME:
        return FSEARCH_DATABASE_ENTRY_INFO_FLAG_LAST_RUN_TIME;
    default:
        g_return_val_if_reached(0);
    }
}
