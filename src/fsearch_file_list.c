/*
   LSearch - A fast file search utility
   Copyright © 2026 LSearch contributors

   This program is free software; you can redistribute it and/or modify
   it under the terms of the GNU General Public License as published by
   the Free Software Foundation; either version 2 of the License, or
   (at your option) any later version.

   This program is distributed in the hope that it will be useful,
   but WITHOUT ANY WARRANTY; without even the implied warranty of
   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
   GNU General Public License for more details.

   You should have received a copy of the GNU General Public License
   along with this program; if not, see <http://www.gnu.org/licenses/>.
   */

#include "fsearch_file_list.h"

#include "fsearch_database_entry.h"
#include "fsearch_database_exclude_manager.h"
#include "fsearch_database_scan.h"
#include "fsearch_file_info.h"

#include <fcntl.h>
#include <glib/gi18n.h>
#include <limits.h>
#include <string.h>

#define FILE_LIST_EXTENSION ".efu"

// Windows counts in steps of 100 ns since 1601
#define FILE_TIME_PER_SECOND 10000000
#define FILE_TIME_UNIX_EPOCH INT64_C(11644473600)

#define ATTRIBUTE_FOLDER 0x10
#define ATTRIBUTE_NORMAL 0x80

#define BUFFER_SIZE (64 * 1024)
#define CANCEL_CHECK_INTERVAL 1024

typedef enum {
    COLUMN_FILENAME,
    COLUMN_SIZE,
    COLUMN_DATE_MODIFIED,
    COLUMN_DATE_CREATED,
    COLUMN_ATTRIBUTES,
    NUM_COLUMNS,
} Column;

static const char *column_names[NUM_COLUMNS] = {"Filename", "Size", "Date Modified", "Date Created", "Attributes"};

typedef struct {
    char *path;
    FsearchFileInfo info;
} Row;

typedef struct {
    FsearchDatabaseIndexPropertyFlags flags;
    FsearchDatabaseEntry *root;
    // Path to entry
    GHashTable *folder_table;
    DynamicArray *folders;
    // Folder which contains everything. Not split into its parents, like the root of an indexed folder. Can be NULL.
    char *top_folder;
} LoadContext;

bool
fsearch_file_list_is_file_list(const char *path) {
    const size_t len = path ? strlen(path) : 0;
    const size_t extension_len = strlen(FILE_LIST_EXTENSION);
    return len > extension_len && path[len - extension_len - 1] != G_DIR_SEPARATOR
        && g_ascii_strcasecmp(path + len - extension_len, FILE_LIST_EXTENSION) == 0;
}

bool
fsearch_file_list_is_root_available(const char *path) {
    return g_file_test(path, fsearch_file_list_is_file_list(path) ? G_FILE_TEST_IS_REGULAR : G_FILE_TEST_IS_DIR);
}

// region Reading

// Reads one line of a CSV file, quoted fields can contain line breaks. Returns false at the end of the file.
static bool
read_fields(const char **pos, const char *end, GPtrArray *fields) {
    g_ptr_array_set_size(fields, 0);
    const char *c = *pos;
    if (c >= end) {
        return false;
    }
    g_autoptr(GString) field = g_string_new(NULL);
    bool quoted = false;
    for (; c < end; ++c) {
        if (quoted) {
            if (*c != '"') {
                g_string_append_c(field, *c);
            }
            else if (c + 1 < end && c[1] == '"') {
                g_string_append_c(field, '"');
                ++c;
            }
            else {
                quoted = false;
            }
        }
        else if (*c == '"') {
            quoted = true;
        }
        else if (*c == ',') {
            g_ptr_array_add(fields, g_strndup(field->str, field->len));
            g_string_truncate(field, 0);
        }
        else if (*c == '\n') {
            ++c;
            break;
        }
        else if (*c != '\r') {
            g_string_append_c(field, *c);
        }
    }
    g_ptr_array_add(fields, g_strndup(field->str, field->len));
    *pos = c;
    return true;
}

static bool
read_header(const char **pos, const char *end, GPtrArray *fields, int32_t columns[NUM_COLUMNS]) {
    for (uint32_t i = 0; i < NUM_COLUMNS; ++i) {
        columns[i] = -1;
    }
    if (!read_fields(pos, end, fields)) {
        return false;
    }
    for (uint32_t f = 0; f < fields->len; ++f) {
        for (uint32_t i = 0; i < NUM_COLUMNS; ++i) {
            if (columns[i] < 0 && g_ascii_strcasecmp(g_ptr_array_index(fields, f), column_names[i]) == 0) {
                columns[i] = (int32_t)f;
            }
        }
    }
    return columns[COLUMN_FILENAME] >= 0;
}

static const char *
get_field(GPtrArray *fields, const int32_t columns[NUM_COLUMNS], Column column) {
    const int32_t idx = columns[column];
    return idx >= 0 && (uint32_t)idx < fields->len ? g_ptr_array_index(fields, idx) : "";
}

// A Windows file time, or a date like 2026-12-31T20:15:00
static int64_t
parse_time(const char *text) {
    if (*text == '\0') {
        return 0;
    }
    uint64_t file_time = 0;
    if (g_ascii_string_to_unsigned(text, 10, 0, G_MAXUINT64, &file_time, NULL)) {
        const int64_t time = (int64_t)(file_time / FILE_TIME_PER_SECOND) - FILE_TIME_UNIX_EPOCH;
        // 0 and the highest number both mean that the date is unknown
        return file_time == 0 || file_time >= G_MAXINT64 ? 0 : time;
    }
    g_autoptr(GTimeZone) time_zone = g_time_zone_new_local();
    g_autoptr(GDateTime) date_time = g_date_time_new_from_iso8601(text, time_zone);
    return date_time ? g_date_time_to_unix(date_time) : 0;
}

static bool
is_windows_path(const char *path) {
    return (g_ascii_isalpha(path[0]) && path[1] == ':' && (path[2] == '\\' || path[2] == '/' || path[2] == '\0'))
        || (path[0] == '\\' && path[1] == '\\');
}

// Returns an absolute path without a separator at the end and without empty parts. C:\Folder becomes C:/Folder.
static char *
get_normalized_path(const char *path, const char *base_folder) {
    const bool is_windows = is_windows_path(path);
    const bool is_share = is_windows && path[0] == '\\';
    g_autofree char *absolute = is_windows || g_path_is_absolute(path) ? g_strdup(path)
                                                                       : g_build_filename(base_folder, path, NULL);
    if (is_windows) {
        g_strdelimit(absolute, "\\", G_DIR_SEPARATOR);
    }
    g_autoptr(GString) normalized = g_string_new(is_share ? G_DIR_SEPARATOR_S : NULL);
    for (const char *c = absolute; *c != '\0'; ++c) {
        if (*c != G_DIR_SEPARATOR || c[1] != G_DIR_SEPARATOR) {
            g_string_append_c(normalized, *c);
        }
    }
    if (normalized->len > 1 && normalized->str[normalized->len - 1] == G_DIR_SEPARATOR) {
        g_string_truncate(normalized, normalized->len - 1);
    }
    return g_string_free(g_steal_pointer(&normalized), FALSE);
}

// Returns false if the row has to be skipped
static bool
read_row(GPtrArray *fields, const int32_t columns[NUM_COLUMNS], const char *base_folder, Row *row) {
    *row = (Row){};
    const char *filename = get_field(fields, columns, COLUMN_FILENAME);
    const size_t len = strlen(filename);
    if (len == 0 || len >= PATH_MAX) {
        return false;
    }
    const char *attributes = get_field(fields, columns, COLUMN_ATTRIBUTES);
    uint64_t attribute_bits = 0;
    if (!g_ascii_string_to_unsigned(attributes, 10, 0, G_MAXUINT64, &attribute_bits, NULL)) {
        // Written as letters, D is a folder
        attribute_bits = strchr(attributes, 'D') ? ATTRIBUTE_FOLDER : 0;
    }
    uint64_t size = 0;
    g_ascii_string_to_unsigned(get_field(fields, columns, COLUMN_SIZE), 10, 0, G_MAXINT64, &size, NULL);

    row->path = get_normalized_path(filename, base_folder);
    row->info.is_dir = (attribute_bits & ATTRIBUTE_FOLDER) != 0 || filename[len - 1] == G_DIR_SEPARATOR
                    || filename[len - 1] == '\\';
    row->info.size = (off_t)size;
    row->info.mtime = parse_time(get_field(fields, columns, COLUMN_DATE_MODIFIED));
    row->info.uid = FSEARCH_FILE_INFO_UNKNOWN_USER;
    row->info.creation_time = parse_time(get_field(fields, columns, COLUMN_DATE_CREATED));
    return true;
}

// The length of the path without its last part. -1 if there's nothing above it.
static ssize_t
get_parent_len(const char *path) {
    const char *separator = strrchr(path, G_DIR_SEPARATOR);
    if (!separator || path[1] == '\0') {
        return -1;
    }
    const ssize_t len = separator - path;
    if (len == 0) {
        return 1;
    }
    // The name of a computer: //server
    return len == 1 && path[0] == G_DIR_SEPARATOR ? -1 : len;
}

static bool
is_in_folder(const char *path, const char *folder, size_t folder_len) {
    if (strncmp(path, folder, folder_len) != 0) {
        return false;
    }
    return path[folder_len] == '\0' || path[folder_len] == G_DIR_SEPARATOR
        || (folder_len > 0 && folder[folder_len - 1] == G_DIR_SEPARATOR);
}

// Shortens the top folder until it also contains this row. It becomes empty if there's no such folder.
static void
update_top_folder(char **top_folder, const Row *row) {
    if (!*top_folder) {
        const ssize_t len = row->info.is_dir ? (ssize_t)strlen(row->path) : get_parent_len(row->path);
        *top_folder = len > 0 ? g_strndup(row->path, len) : g_strdup("");
        return;
    }
    while (**top_folder != '\0') {
        const size_t len = strlen(*top_folder);
        if (is_in_folder(row->path, *top_folder, len) && (row->info.is_dir || row->path[len] != '\0')) {
            return;
        }
        const ssize_t parent_len = get_parent_len(*top_folder);
        (*top_folder)[MAX(parent_len, 0)] = '\0';
    }
}

static FsearchDatabaseEntry *
add_folder(LoadContext *ctx, const char *path, const FsearchFileInfo *info) {
    FsearchDatabaseEntry *folder = g_hash_table_lookup(ctx->folder_table, path);
    if (folder) {
        if (info) {
            // It was added for something in it, now its own row follows
            fsearch_file_info_update_entry(info, folder);
        }
        return folder;
    }
    const ssize_t parent_len = g_strcmp0(path, ctx->top_folder) == 0 ? -1 : get_parent_len(path);
    FsearchDatabaseEntry *parent = ctx->root;
    const char *name = path;
    if (parent_len > 0) {
        g_autofree char *parent_path = g_strndup(path, parent_len);
        parent = add_folder(ctx, parent_path, NULL);
        name = strrchr(path, G_DIR_SEPARATOR) + 1;
    }
    const FsearchFileInfo unknown = {.is_dir = true, .uid = FSEARCH_FILE_INFO_UNKNOWN_USER};
    folder = fsearch_file_info_new_entry(info ? info : &unknown, ctx->flags, name, strlen(name), parent);
    g_hash_table_insert(ctx->folder_table, g_strdup(path), folder);
    darray_add_item(ctx->folders, folder);
    return folder;
}

static void
add_file(LoadContext *ctx, const Row *row, DynamicArray *files) {
    const ssize_t parent_len = get_parent_len(row->path);
    FsearchDatabaseEntry *parent = ctx->root;
    const char *name = row->path;
    if (parent_len > 0) {
        g_autofree char *parent_path = g_strndup(row->path, parent_len);
        parent = add_folder(ctx, parent_path, NULL);
        name = strrchr(row->path, G_DIR_SEPARATOR) + 1;
    }
    darray_add_item(files, fsearch_file_info_new_entry(&row->info, ctx->flags, name, strlen(name), parent));
}

static int32_t
compare_files(void *a, void *b, void *data) {
    return db_entry_compare_entries_by_full_path(a, b);
}

// The index relies on unique paths, but a list can contain a file more than once
static void
remove_duplicates(DynamicArray *files, GCancellable *cancellable) {
    darray_sort_multi_threaded(files, compare_files, cancellable, NULL);
    if (g_cancellable_is_cancelled(cancellable)) {
        return;
    }
    g_autoptr(DynamicArray) unique = darray_new(MAX(darray_get_num_items(files), 1));
    FsearchDatabaseEntry *previous = NULL;
    for (uint32_t i = 0; i < darray_get_num_items(files); ++i) {
        FsearchDatabaseEntry *file = darray_get_item(files, i);
        if (previous && db_entry_is_sibling(previous, file)
            && strcmp(db_entry_get_name_raw(previous), db_entry_get_name_raw(file)) == 0) {
            db_entry_free(file);
            continue;
        }
        darray_add_item(unique, file);
        previous = file;
    }
    if (darray_get_num_items(unique) < darray_get_num_items(files)) {
        darray_drop(files, 0, darray_get_num_items(files));
        darray_add_array(files, unique);
    }
}

static void
discard_entries(DynamicArray *entries) {
    for (uint32_t i = 0; i < darray_get_num_items(entries); ++i) {
        db_entry_free_no_unparent(darray_get_item(entries, i));
    }
    darray_drop(entries, 0, darray_get_num_items(entries));
}

bool
fsearch_file_list_load(const char *path,
                       DynamicArray *folders,
                       DynamicArray *files,
                       FsearchDatabaseIndexPropertyFlags flags,
                       GCancellable *cancellable,
                       GError **error) {
    g_return_val_if_fail(path, false);
    g_return_val_if_fail(folders, false);
    g_return_val_if_fail(files, false);

    FsearchFileInfo root_info = {};
    g_autofree char *contents = NULL;
    gsize len = 0;
    if (!g_file_get_contents(path, &contents, &len, error)) {
        return false;
    }
    fsearch_file_info_get(AT_FDCWD, path, flags, &root_info);
    root_info.is_dir = true;

    const char *start = contents;
    const char *end = contents + len;
    if (g_str_has_prefix(start, "\xEF\xBB\xBF")) {
        start += 3;
    }

    int32_t columns[NUM_COLUMNS];
    g_autoptr(GPtrArray) fields = g_ptr_array_new_with_free_func(g_free);
    if (!read_header(&start, end, fields, columns)) {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA, _("“%s” is not a file list"), path);
        return false;
    }

    g_autofree char *base_folder = g_path_get_dirname(path);
    g_autofree char *top_folder = NULL;
    uint32_t num_rows = 0;
    for (const char *pos = start; read_fields(&pos, end, fields);) {
        Row row;
        if (read_row(fields, columns, base_folder, &row)) {
            update_top_folder(&top_folder, &row);
            g_free(row.path);
        }
        if (++num_rows % CANCEL_CHECK_INTERVAL == 0 && g_cancellable_set_error_if_cancelled(cancellable, error)) {
            return false;
        }
    }

    g_autoptr(GHashTable) folder_table = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
    LoadContext ctx = {
        .flags = flags,
        .root = fsearch_file_info_new_entry(&root_info, flags, path, strlen(path), NULL),
        .folder_table = folder_table,
        .folders = folders,
        .top_folder = top_folder,
    };
    db_entry_set_file_list(ctx.root);
    darray_add_item(folders, ctx.root);

    num_rows = 0;
    for (const char *pos = start; read_fields(&pos, end, fields);) {
        Row row;
        if (read_row(fields, columns, base_folder, &row)) {
            if (row.info.is_dir) {
                add_folder(&ctx, row.path, &row.info);
            }
            else {
                add_file(&ctx, &row, files);
            }
            g_free(row.path);
        }
        if (++num_rows % CANCEL_CHECK_INTERVAL == 0 && g_cancellable_is_cancelled(cancellable)) {
            break;
        }
    }
    remove_duplicates(files, cancellable);
    if (g_cancellable_set_error_if_cancelled(cancellable, error)) {
        discard_entries(files);
        discard_entries(folders);
        return false;
    }
    return true;
}

// endregion

// region Writing

void
fsearch_file_list_append_header(GString *out) {
    for (uint32_t i = 0; i < NUM_COLUMNS; ++i) {
        g_string_append(out, column_names[i]);
        g_string_append(out, i + 1 < NUM_COLUMNS ? "," : "\r\n");
    }
}

static void
append_time(GString *out, int64_t time) {
    if (time > 0) {
        g_string_append_printf(out, "%" G_GINT64_FORMAT, (time + FILE_TIME_UNIX_EPOCH) * FILE_TIME_PER_SECOND);
    }
    g_string_append_c(out, ',');
}

void
fsearch_file_list_append_row(GString *out,
                             const char *path,
                             int64_t size,
                             int64_t mtime,
                             int64_t creation_time,
                             bool is_folder) {
    g_string_append_c(out, '"');
    for (const char *c = path; *c != '\0'; ++c) {
        if (*c == '"') {
            g_string_append_c(out, '"');
        }
        g_string_append_c(out, *c);
    }
    g_string_append(out, "\",");
    if (!is_folder) {
        g_string_append_printf(out, "%" G_GINT64_FORMAT, size);
    }
    g_string_append_c(out, ',');
    append_time(out, mtime);
    append_time(out, creation_time);
    g_string_append_printf(out, "%d\r\n", is_folder ? ATTRIBUTE_FOLDER : ATTRIBUTE_NORMAL);
}

static bool
write_entries(GOutputStream *stream, DynamicArray *entries, GCancellable *cancellable, GError **error) {
    g_autoptr(GString) buffer = g_string_sized_new(BUFFER_SIZE);
    g_autoptr(GString) path = g_string_new(NULL);
    for (uint32_t i = 0; i < darray_get_num_items(entries); ++i) {
        FsearchDatabaseEntry *entry = darray_get_item(entries, i);
        int64_t creation_time = 0;
        db_entry_get_number(entry, DATABASE_INDEX_PROPERTY_CREATION_TIME, &creation_time);
        g_string_truncate(path, 0);
        db_entry_append_full_path(entry, path);
        fsearch_file_list_append_row(buffer,
                                     path->str,
                                     db_entry_get_size(entry),
                                     db_entry_get_mtime(entry),
                                     creation_time,
                                     db_entry_is_folder(entry));
        if (buffer->len >= BUFFER_SIZE) {
            if (!g_output_stream_write_all(stream, buffer->str, buffer->len, NULL, cancellable, error)) {
                return false;
            }
            g_string_truncate(buffer, 0);
        }
    }
    return g_output_stream_write_all(stream, buffer->str, buffer->len, NULL, cancellable, error);
}

bool
fsearch_file_list_create(const char *folder, GFile *file, GCancellable *cancellable, GError **error) {
    g_return_val_if_fail(folder, false);
    g_return_val_if_fail(file, false);

    g_autofree char *folder_path = g_canonicalize_filename(folder, NULL);
    g_autoptr(DynamicArray) folders = darray_new(1024);
    g_autoptr(DynamicArray) files = darray_new(1024);
    g_autoptr(FsearchDatabaseExcludeManager) no_excludes = fsearch_database_exclude_manager_new();
    const FsearchDatabaseIndexPropertyFlags flags = DATABASE_INDEX_PROPERTY_FLAG_SIZE
                                                  | DATABASE_INDEX_PROPERTY_FLAG_MODIFICATION_TIME
                                                  | DATABASE_INDEX_PROPERTY_FLAG_CREATION_TIME;
    if (!db_scan_folder(folder_path, NULL, folders, files, flags, no_excludes, NULL, NULL, false, cancellable, NULL, NULL)) {
        if (!g_cancellable_set_error_if_cancelled(cancellable, error)) {
            g_set_error(error, G_IO_ERROR, G_IO_ERROR_FAILED, _("Could not read the folder “%s”"), folder_path);
        }
        return false;
    }
    darray_sort_multi_threaded(folders, compare_files, cancellable, NULL);
    darray_sort_multi_threaded(files, compare_files, cancellable, NULL);

    g_autoptr(GString) header = g_string_new(NULL);
    fsearch_file_list_append_header(header);
    // An existing file is only replaced once the new one is complete
    g_autoptr(GFileOutputStream) stream = g_file_replace(file, NULL, FALSE, G_FILE_CREATE_REPLACE_DESTINATION, cancellable, error);
    bool res = false;
    if (stream) {
        GOutputStream *out = G_OUTPUT_STREAM(stream);
        res = g_output_stream_write_all(out, header->str, header->len, NULL, cancellable, error)
           && write_entries(out, folders, cancellable, error) && write_entries(out, files, cancellable, error);
        if (res) {
            res = g_output_stream_close(out, cancellable, error);
        }
        else {
            // Closing with a cancelled cancellable keeps the old file
            g_autoptr(GCancellable) cancelled = g_cancellable_new();
            g_cancellable_cancel(cancelled);
            g_output_stream_close(out, cancelled, NULL);
        }
    }
    discard_entries(files);
    discard_entries(folders);
    return res;
}

// endregion
