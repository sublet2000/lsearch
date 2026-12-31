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

#define FULL_PATH_ID "full-path"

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
fsearch_export_get_info_flags(GArray *columns) {
    FsearchDatabaseEntryInfoFlags flags = 0;
    for (uint32_t i = 0; i < columns->len; ++i) {
        flags |= fsearch_column_get_info_flags(g_array_index(columns, FsearchDatabaseIndexProperty, i));
    }
    return flags;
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
            g_string_append_c(out, '\t');
        }
        g_string_append(out, text);
    }
    g_string_append_c(out, format == FSEARCH_EXPORT_FORMAT_NUL ? '\0' : '\n');
}

void
fsearch_export_append_header(GString *out, FsearchExportFormat format, GArray *columns) {
    append_row(out, format, columns, NULL);
}

void
fsearch_export_append_entry(GString *out, FsearchExportFormat format, GArray *columns, FsearchDatabaseEntryInfo *info) {
    append_row(out, format, columns, info);
}
