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

#include "fsearch_export.h"
#include "fsearch_column.h"
#include "fsearch_file_list.h"

#include <string.h>

#define FULL_PATH_ID "full-path"
#define BUFFER_SIZE (64 * 1024)

GArray *
fsearch_export_parse_columns(const char *ids, char **unknown) {
    g_autoptr(GArray) columns = g_array_new(FALSE, FALSE, sizeof(FsearchDatabaseIndexProperty));
    g_auto(GStrv) names = g_strsplit(ids, ",", -1);
    for (uint32_t i = 0; names[i]; ++i) {
        const char *name = g_strstrip(names[i]);
        const FsearchColumn *column = fsearch_column_get_for_id(name);
        if (!column && g_strcmp0(name, FULL_PATH_ID) != 0) {
            if (unknown) {
                *unknown = g_strdup(name);
            }
            return NULL;
        }
        const FsearchDatabaseIndexProperty property = column ? column->property : DATABASE_INDEX_PROPERTY_PATH_FULL;
        g_array_append_val(columns, property);
    }
    return g_steal_pointer(&columns);
}

FsearchDatabaseEntryInfoFlags
fsearch_export_get_info_flags(FsearchExportFormat format, GArray *columns) {
    if (format == FSEARCH_EXPORT_FORMAT_FILE_LIST) {
        return FSEARCH_DATABASE_ENTRY_INFO_FLAG_PATH_FULL | FSEARCH_DATABASE_ENTRY_INFO_FLAG_SIZE
             | FSEARCH_DATABASE_ENTRY_INFO_FLAG_MODIFICATION_TIME | FSEARCH_DATABASE_ENTRY_INFO_FLAG_CREATION_TIME;
    }
    FsearchDatabaseEntryInfoFlags flags = 0;
    for (uint32_t i = 0; i < columns->len; ++i) {
        flags |= fsearch_column_get_info_flags(g_array_index(columns, FsearchDatabaseIndexProperty, i));
    }
    return flags;
}

static void
append_csv_field(GString *out, const char *text) {
    if (!strpbrk(text, ",\"\r\n")) {
        g_string_append(out, text);
        return;
    }
    g_string_append_c(out, '"');
    for (const char *c = text; *c != '\0'; ++c) {
        if (*c == '"') {
            g_string_append_c(out, '"');
        }
        g_string_append_c(out, *c);
    }
    g_string_append_c(out, '"');
}

static void
append_row(GString *out, FsearchExportFormat format, GArray *columns, FsearchDatabaseEntryInfo *info) {
    for (uint32_t i = 0; i < columns->len; ++i) {
        const FsearchDatabaseIndexProperty property = g_array_index(columns, FsearchDatabaseIndexProperty, i);
        g_autofree char *text = NULL;
        if (info) {
            text = fsearch_column_get_raw_text(property, info);
        }
        else {
            // The ids instead of the titles, so that the output doesn't depend on the language
            text = g_strdup(property == DATABASE_INDEX_PROPERTY_PATH_FULL ? FULL_PATH_ID
                                                                          : fsearch_column_get_for_property(property)->id);
        }
        if (i > 0) {
            g_string_append_c(out, format == FSEARCH_EXPORT_FORMAT_CSV ? ',' : '\t');
        }
        if (format == FSEARCH_EXPORT_FORMAT_CSV) {
            append_csv_field(out, text);
        }
        else {
            g_string_append(out, text);
        }
    }
    g_string_append_c(out, format == FSEARCH_EXPORT_FORMAT_NUL ? '\0' : '\n');
}

void
fsearch_export_append_header(GString *out, FsearchExportFormat format, GArray *columns) {
    if (format == FSEARCH_EXPORT_FORMAT_FILE_LIST) {
        fsearch_file_list_append_header(out);
        return;
    }
    append_row(out, format, columns, NULL);
}

void
fsearch_export_append_entry(GString *out, FsearchExportFormat format, GArray *columns, FsearchDatabaseEntryInfo *info) {
    if (format == FSEARCH_EXPORT_FORMAT_FILE_LIST) {
        fsearch_file_list_append_row(out,
                                     fsearch_database_entry_info_get_path_full(info)->str,
                                     fsearch_database_entry_info_get_size(info),
                                     fsearch_database_entry_info_get_mtime(info),
                                     fsearch_database_entry_info_get_creation_time(info),
                                     fsearch_database_entry_info_get_entry_type(info) == DATABASE_ENTRY_TYPE_FOLDER);
        return;
    }
    append_row(out, format, columns, info);
}

static bool
write_buffer(GOutputStream *stream, GString *buffer, GCancellable *cancellable, GError **error) {
    const bool res = g_output_stream_write_all(stream, buffer->str, buffer->len, NULL, cancellable, error);
    g_string_truncate(buffer, 0);
    return res;
}

bool
fsearch_export_write(GOutputStream *stream,
                     FsearchDatabaseIndexStore *store,
                     uint32_t view_id,
                     FsearchExportFormat format,
                     GArray *columns,
                     bool with_header,
                     uint32_t start,
                     uint32_t num_entries,
                     GCancellable *cancellable,
                     GError **error) {
    const FsearchDatabaseEntryInfoFlags flags = fsearch_export_get_info_flags(format, columns);
    g_autoptr(GString) buffer = g_string_sized_new(BUFFER_SIZE);
    if (with_header) {
        fsearch_export_append_header(buffer, format, columns);
    }
    for (uint32_t i = 0; i < num_entries; ++i) {
        g_autoptr(FsearchDatabaseEntryInfo)
            info = fsearch_database_index_store_get_entry_info(store, start + i, view_id, flags);
        if (!info) {
            break;
        }
        fsearch_export_append_entry(buffer, format, columns, info);
        if (buffer->len >= BUFFER_SIZE && !write_buffer(stream, buffer, cancellable, error)) {
            return false;
        }
    }
    return write_buffer(stream, buffer, cancellable, error);
}
