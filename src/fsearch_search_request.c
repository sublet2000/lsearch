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

#include "fsearch_search_request.h"

#include "fsearch_column.h"
#include "fsearch_file_tests.h"
#include "fsearch_query.h"

#include <glib/gi18n.h>
#include <stddef.h>

typedef struct {
    const char *name;
    size_t offset;
} OptionField;

static const OptionField string_options[] = {
    {"columns", offsetof(FsearchSearchRequest, columns)},
    {"filter", offsetof(FsearchSearchRequest, filter)},
    {"sort", offsetof(FsearchSearchRequest, sort)},
};

static const OptionField bool_options[] = {
    {"descending", offsetof(FsearchSearchRequest, descending)},
    {"header", offsetof(FsearchSearchRequest, header)},
    {"ignore-accents", offsetof(FsearchSearchRequest, ignore_accents)},
    {"match-case", offsetof(FsearchSearchRequest, match_case)},
    {"match-path", offsetof(FsearchSearchRequest, match_path)},
    {"regex", offsetof(FsearchSearchRequest, regex)},
    {"whole-word", offsetof(FsearchSearchRequest, whole_word)},
};

static const OptionField number_options[] = {
    {"limit", offsetof(FsearchSearchRequest, limit)},
    {"offset", offsetof(FsearchSearchRequest, offset)},
};

static const char *format_names[] = {
    [FSEARCH_EXPORT_FORMAT_TXT] = "txt",
    [FSEARCH_EXPORT_FORMAT_NUL] = "null",
    [FSEARCH_EXPORT_FORMAT_CSV] = "csv",
    [FSEARCH_EXPORT_FORMAT_FILE_LIST] = "efu",
};

#define FIELD(request, option, type) (*(type *)((char *)(request) + (option)->offset))

FsearchSearchRequest *
fsearch_search_request_new(const char *term) {
    FsearchSearchRequest *request = g_new0(FsearchSearchRequest, 1);
    request->term = g_strdup(term ? term : "");
    request->sort = g_strdup("name");
    request->columns = g_strdup("full-path");
    request->limit = -1;
    return request;
}

void
fsearch_search_request_free(FsearchSearchRequest *request) {
    g_return_if_fail(request);
    g_clear_pointer(&request->term, g_free);
    g_clear_pointer(&request->filter, g_free);
    g_clear_pointer(&request->sort, g_free);
    g_clear_pointer(&request->columns, g_free);
    g_free(request);
}

static const OptionField *
find_option(const OptionField *options, size_t num_options, const char *name) {
    for (size_t i = 0; i < num_options; ++i) {
        if (g_str_equal(options[i].name, name)) {
            return &options[i];
        }
    }
    return NULL;
}

// Other programs can't always choose the size of a number
static bool
get_number(GVariant *value, int64_t *number) {
    if (g_variant_is_of_type(value, G_VARIANT_TYPE_INT32)) {
        *number = g_variant_get_int32(value);
    }
    else if (g_variant_is_of_type(value, G_VARIANT_TYPE_UINT32)) {
        *number = g_variant_get_uint32(value);
    }
    else if (g_variant_is_of_type(value, G_VARIANT_TYPE_INT64)) {
        *number = g_variant_get_int64(value);
    }
    else {
        return false;
    }
    return true;
}

static bool
set_option(FsearchSearchRequest *request, const char *name, GVariant *value) {
    const OptionField *option = find_option(string_options, G_N_ELEMENTS(string_options), name);
    if (option && g_variant_is_of_type(value, G_VARIANT_TYPE_STRING)) {
        g_free(FIELD(request, option, char *));
        FIELD(request, option, char *) = g_variant_dup_string(value, NULL);
        return true;
    }
    option = find_option(bool_options, G_N_ELEMENTS(bool_options), name);
    if (option && g_variant_is_of_type(value, G_VARIANT_TYPE_BOOLEAN)) {
        FIELD(request, option, bool) = g_variant_get_boolean(value);
        return true;
    }
    option = find_option(number_options, G_N_ELEMENTS(number_options), name);
    if (option) {
        return get_number(value, &FIELD(request, option, int64_t));
    }
    if (g_str_equal(name, "format") && g_variant_is_of_type(value, G_VARIANT_TYPE_STRING)) {
        for (uint32_t i = 0; i < G_N_ELEMENTS(format_names); ++i) {
            if (g_str_equal(format_names[i], g_variant_get_string(value, NULL))) {
                request->format = i;
                return true;
            }
        }
    }
    return false;
}

FsearchSearchRequest *
fsearch_search_request_new_from_options(const char *term, GVariant *options, GError **error) {
    g_return_val_if_fail(options, NULL);
    g_autoptr(FsearchSearchRequest) request = fsearch_search_request_new(term);
    GVariantIter iter;
    g_variant_iter_init(&iter, options);
    const char *name = NULL;
    GVariant *value = NULL;
    while (g_variant_iter_loop(&iter, "{&sv}", &name, &value)) {
        if (!set_option(request, name, value)) {
            g_set_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT, _("Invalid option: %s"), name);
            g_variant_unref(value);
            return NULL;
        }
    }
    return g_steal_pointer(&request);
}

GVariant *
fsearch_search_request_get_options(const FsearchSearchRequest *request) {
    g_return_val_if_fail(request, NULL);
    GVariantBuilder builder;
    g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
    for (uint32_t i = 0; i < G_N_ELEMENTS(string_options); ++i) {
        const char *text = FIELD(request, &string_options[i], char *);
        if (text) {
            g_variant_builder_add(&builder, "{sv}", string_options[i].name, g_variant_new_string(text));
        }
    }
    for (uint32_t i = 0; i < G_N_ELEMENTS(bool_options); ++i) {
        const bool enabled = FIELD(request, &bool_options[i], bool);
        g_variant_builder_add(&builder, "{sv}", bool_options[i].name, g_variant_new_boolean(enabled));
    }
    for (uint32_t i = 0; i < G_N_ELEMENTS(number_options); ++i) {
        const int64_t number = FIELD(request, &number_options[i], int64_t);
        g_variant_builder_add(&builder, "{sv}", number_options[i].name, g_variant_new_int64(number));
    }
    g_variant_builder_add(&builder, "{sv}", "format", g_variant_new_string(format_names[request->format]));
    return g_variant_builder_end(&builder);
}

static FsearchQueryFlags
get_query_flags(const FsearchSearchRequest *request) {
    // The same as in the app: a term with a slash is searched in the path, one with an upper case letter matches case
    FsearchQueryFlags flags = QUERY_FLAG_AUTO_SEARCH_IN_PATH | QUERY_FLAG_AUTO_MATCH_CASE;
    flags |= request->ignore_accents ? QUERY_FLAG_IGNORE_ACCENTS : 0;
    flags |= request->match_case ? QUERY_FLAG_MATCH_CASE : 0;
    flags |= request->match_path ? QUERY_FLAG_SEARCH_IN_PATH : 0;
    flags |= request->regex ? QUERY_FLAG_REGEX : 0;
    flags |= request->whole_word ? QUERY_FLAG_WHOLE_WORD : 0;
    return flags;
}

static bool
check_column(const FsearchColumn *column, FsearchDatabaseIndexPropertyFlags index_flags, GError **error) {
    if (!column || fsearch_column_is_available(column, index_flags)) {
        return true;
    }
    g_set_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT, _("Not part of the index: %s"), column->id);
    return false;
}

bool
fsearch_search_request_write_to_stream(FsearchDatabaseIndexStore *store,
                                       uint32_t view_id,
                                       const FsearchSearchRequest *request,
                                       GArray *columns,
                                       uint32_t start,
                                       uint32_t num_entries,
                                       gpointer user_data,
                                       GCancellable *cancellable,
                                       GError **error) {
    const bool with_header = request->header || request->format == FSEARCH_EXPORT_FORMAT_CSV
                          || request->format == FSEARCH_EXPORT_FORMAT_FILE_LIST;
    return fsearch_export_write(G_OUTPUT_STREAM(user_data),
                                store,
                                view_id,
                                request->format,
                                columns,
                                with_header,
                                start,
                                num_entries,
                                cancellable,
                                error);
}

bool
fsearch_search_request_run(const FsearchSearchRequest *request,
                           FsearchDatabaseIndexStore *store,
                           uint32_t view_id,
                           FsearchFilterManager *filters,
                           FsearchSearchRequestWriteFunc write_func,
                           gpointer user_data,
                           uint32_t *num_results,
                           GCancellable *cancellable,
                           GError **error) {
    g_return_val_if_fail(request, false);
    g_return_val_if_fail(store, false);

    if (request->offset < 0 || request->limit < -1) {
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT, _("Numbers must not be negative"));
        return false;
    }
    g_autofree char *unknown = NULL;
    g_autoptr(GArray) columns = fsearch_export_parse_columns(request->columns, &unknown);
    if (!columns) {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT, _("Unknown column: %s"), unknown);
        return false;
    }
    const FsearchColumn *sort_column = fsearch_column_get_for_id(request->sort);
    if (!sort_column) {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT, _("Unknown column: %s"), request->sort);
        return false;
    }
    const FsearchDatabaseIndexPropertyFlags index_flags = fsearch_database_index_store_get_flags(store);
    if (!check_column(sort_column, index_flags, error)) {
        return false;
    }
    for (uint32_t i = 0; i < columns->len; ++i) {
        const FsearchDatabaseIndexProperty property = g_array_index(columns, FsearchDatabaseIndexProperty, i);
        if (!check_column(fsearch_column_get_for_property(property), index_flags, error)) {
            return false;
        }
    }
    g_autoptr(FsearchFilter) filter = NULL;
    if (request->filter) {
        filter = fsearch_filter_manager_get_filter_for_name(filters, request->filter);
        if (!filter) {
            g_set_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT, _("Unknown filter: %s"), request->filter);
            return false;
        }
    }

    g_autoptr(FsearchQuery) query = fsearch_query_new(request->term, filter, filters, get_query_flags(request), "request");
    g_autoptr(GCancellable) search_cancellable = cancellable ? g_object_ref(cancellable) : g_cancellable_new();
    const FsearchSortDirection direction = request->descending ? FSEARCH_SORT_DIRECTION_DESCENDING
                                                               : FSEARCH_SORT_DIRECTION_ASCENDING;
    const FsearchDatabaseIndexProperty sort_order = sort_column->property;

    while (true) {
        g_autoptr(GMutexLocker) locker = fsearch_database_index_store_get_locker(store);
        const bool found =
            fsearch_database_index_store_search(store, view_id, query, sort_order, direction, search_cancellable);
        if (g_cancellable_set_error_if_cancelled(search_cancellable, error)) {
            fsearch_database_index_store_remove_search_locked(store, view_id);
            return false;
        }
        if (found && query->file_tests && fsearch_file_tests_has_unread_files(query->file_tests)) {
            // This can take a while and nobody else should have to wait for it
            fsearch_database_index_store_remove_search_locked(store, view_id);
            g_clear_pointer(&locker, g_mutex_locker_free);
            fsearch_file_tests_read_all(query->file_tests, search_cancellable);
            continue;
        }

        *num_results = 0;
        if (found) {
            // Does nothing if the search could already use this order
            fsearch_database_index_store_sort_results(store, view_id, sort_order, direction, search_cancellable);
            g_autoptr(FsearchDatabaseSearchInfo) info = fsearch_database_index_store_get_search_info(store, view_id);
            *num_results = info ? fsearch_database_search_info_get_num_entries(info) : 0;
        }
        const uint32_t start = MIN(request->offset, *num_results);
        const uint32_t num_left = *num_results - start;
        const uint32_t num_entries = request->limit < 0 ? num_left : MIN(request->limit, num_left);
        const bool success =
            !write_func
            || write_func(store, view_id, request, columns, start, num_entries, user_data, search_cancellable, error);
        fsearch_database_index_store_remove_search_locked(store, view_id);
        return success;
    }
}
