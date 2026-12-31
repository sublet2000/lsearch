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

// Searches the index of the app from the command line. The index is read from the file, so the app doesn't have to run.

#ifdef HAVE_CONFIG_H
#include <config.h>
#endif

#include "fsearch_file_utils.h"
#include "fsearch_run_history.h"
#include "fsearch_column.h"
#include "fsearch_config.h"
#include "fsearch_instance.h"
#include "fsearch_database_file.h"
#include "fsearch_database_index_store.h"
#include "fsearch_export.h"
#include "fsearch_file_list.h"
#include "fsearch_query.h"

#include <glib/gi18n.h>
#include <locale.h>
#include <gio/gunixoutputstream.h>
#include <unistd.h>

// Same as grep
#define EXIT_FOUND 0
#define EXIT_NOT_FOUND 1
#define EXIT_ERROR 2

#define VIEW_ID 1

typedef struct {
    char *columns;
    char *create_file_list;
    char *database;
    char *filter;
    char *instance;
    char *sort;
    char **terms;
    gboolean count;
    gboolean csv;
    gboolean descending;
    gboolean file_list;
    gboolean header;
    gboolean ignore_accents;
    gboolean match_case;
    gboolean match_path;
    gboolean null;
    gboolean regex;
    gboolean version;
    gboolean whole_word;
    int64_t limit;
    int64_t offset;
} Options;

static bool
print_results(FsearchDatabaseIndexStore *store,
              const Options *options,
              GArray *columns,
              uint32_t num_results,
              GError **error) {
    const uint32_t start = MIN(options->offset, num_results);
    uint32_t num_entries = num_results - start;
    if (options->limit >= 0) {
        num_entries = MIN(options->limit, num_entries);
    }
    const FsearchExportFormat format = options->csv         ? FSEARCH_EXPORT_FORMAT_CSV
                                     : options->file_list ? FSEARCH_EXPORT_FORMAT_FILE_LIST
                                     : options->null      ? FSEARCH_EXPORT_FORMAT_NUL
                                                          : FSEARCH_EXPORT_FORMAT_TXT;
    g_autoptr(GOutputStream) stream = g_unix_output_stream_new(STDOUT_FILENO, FALSE);
    return fsearch_export_write(stream,
                                store,
                                VIEW_ID,
                                format,
                                columns,
                                options->header || options->csv || options->file_list,
                                start,
                                num_entries,
                                NULL,
                                error);
}

static FsearchQueryFlags
get_query_flags(const Options *options) {
    // The same as in the app: a term with a slash is searched in the path, one with an upper case letter matches case
    FsearchQueryFlags flags = QUERY_FLAG_AUTO_SEARCH_IN_PATH | QUERY_FLAG_AUTO_MATCH_CASE;
    flags |= options->ignore_accents ? QUERY_FLAG_IGNORE_ACCENTS : 0;
    flags |= options->match_case ? QUERY_FLAG_MATCH_CASE : 0;
    flags |= options->match_path ? QUERY_FLAG_SEARCH_IN_PATH : 0;
    flags |= options->regex ? QUERY_FLAG_REGEX : 0;
    flags |= options->whole_word ? QUERY_FLAG_WHOLE_WORD : 0;
    return flags;
}

static int
run(const Options *options) {
    g_autofree char *unknown = NULL;
    g_autoptr(GArray) columns = fsearch_export_parse_columns(options->columns ? options->columns : "full-path", &unknown);
    if (!columns) {
        g_printerr(_("Unknown column: %s\n"), unknown);
        return EXIT_ERROR;
    }

    const FsearchColumn *sort_column = fsearch_column_get_for_id(options->sort ? options->sort : "name");
    if (!sort_column) {
        g_printerr(_("Unknown column: %s\n"), options->sort);
        return EXIT_ERROR;
    }

    // The config is only needed for the filters
    g_autoptr(FsearchConfig) config = g_new0(FsearchConfig, 1);
    if (!config_load(config)) {
        config_load_default(config);
    }
    g_autofree char *state_dir = fsearch_file_utils_get_app_user_state_dir();
    g_autofree char *run_history_path = g_build_filename(state_dir, "run_history", NULL);
    fsearch_run_history_init(run_history_path);

    g_autoptr(FsearchFilter) filter = NULL;
    if (options->filter) {
        filter = fsearch_filter_manager_get_filter_for_name(config->filters, options->filter);
        if (!filter) {
            g_printerr(_("Unknown filter: %s\n"), options->filter);
            return EXIT_ERROR;
        }
    }

    g_autofree char *database = options->database ? g_strdup(options->database)
                                                  : config_get_database_path(config);
    g_autoptr(FsearchDatabaseIndexStore) store = NULL;
    if (!fsearch_database_file_load(database, NULL, &store, NULL, NULL, NULL, NULL)) {
        g_printerr(_("Could not load the index %s. It can be created with: lsearch --update-database\n"), database);
        return EXIT_ERROR;
    }

    const FsearchDatabaseIndexPropertyFlags index_flags = fsearch_database_index_store_get_flags(store);
    if (!fsearch_column_is_available(sort_column, index_flags)) {
        g_printerr(_("Not part of the index: %s\n"), sort_column->id);
        return EXIT_ERROR;
    }
    for (uint32_t i = 0; i < columns->len; ++i) {
        const FsearchColumn *column =
            fsearch_column_get_for_property(g_array_index(columns, FsearchDatabaseIndexProperty, i));
        if (column && !fsearch_column_is_available(column, index_flags)) {
            g_printerr(_("Not part of the index: %s\n"), column->id);
            return EXIT_ERROR;
        }
    }

    g_autofree char *term = options->terms ? g_strjoinv(" ", options->terms) : g_strdup("");
    g_autoptr(FsearchQuery) query = fsearch_query_new(term, filter, config->filters, get_query_flags(options), "cli");
    g_autoptr(GCancellable) cancellable = g_cancellable_new();
    const FsearchSortDirection direction = options->descending ? FSEARCH_SORT_DIRECTION_DESCENDING
                                                               : FSEARCH_SORT_DIRECTION_ASCENDING;
    uint32_t num_results = 0;
    bool has_results =
        fsearch_database_index_store_search(store, VIEW_ID, query, sort_column->property, direction, cancellable);
    while (has_results && query->file_tests && fsearch_file_tests_has_unread_files(query->file_tests)) {
        fsearch_file_tests_read_all(query->file_tests, cancellable);
        has_results =
            fsearch_database_index_store_search(store, VIEW_ID, query, sort_column->property, direction, cancellable);
    }
    if (has_results) {
        // Does nothing if the search could already use this order
        fsearch_database_index_store_sort_results(store, VIEW_ID, sort_column->property, direction, cancellable);
        g_autoptr(FsearchDatabaseSearchInfo) info = fsearch_database_index_store_get_search_info(store, VIEW_ID);
        num_results = fsearch_database_search_info_get_num_entries(info);
    }

    g_autoptr(GError) error = NULL;
    if (options->count) {
        g_print("%u\n", num_results);
    }
    else if (!print_results(store, options, columns, num_results, &error)) {
        g_printerr(_("Could not write the results: %s\n"), error->message);
        return EXIT_ERROR;
    }
    return num_results > 0 ? EXIT_FOUND : EXIT_NOT_FOUND;
}

static int
create_file_list(const Options *options) {
    if (!options->terms || g_strv_length(options->terms) != 1) {
        g_printerr("%s\n", _("--create-file-list needs exactly one folder"));
        return EXIT_ERROR;
    }
    if (!fsearch_file_list_is_file_list(options->create_file_list)) {
        // It couldn't be added to the index
        g_printerr("%s\n", _("The name of a file list has to end with .efu"));
        return EXIT_ERROR;
    }
    g_autoptr(GFile) file = g_file_new_for_commandline_arg(options->create_file_list);
    g_autoptr(GError) error = NULL;
    if (!fsearch_file_list_create(options->terms[0], file, NULL, &error)) {
        g_printerr(_("Could not write the file list: %s\n"), error->message);
        return EXIT_ERROR;
    }
    return EXIT_FOUND;
}

int
main(int argc, char *argv[]) {
    setlocale(LC_ALL, "");
    bindtextdomain(GETTEXT_PACKAGE, LOCALEDIR);
    bind_textdomain_codeset(GETTEXT_PACKAGE, "UTF-8");
    textdomain(GETTEXT_PACKAGE);

    Options options = {.limit = -1};
    const GOptionEntry entries[] = {
        {"match-case", 'i', 0, G_OPTION_ARG_NONE, &options.match_case, N_("Match case"), NULL},
        {"match-path", 'p', 0, G_OPTION_ARG_NONE, &options.match_path, N_("Search in the whole path"), NULL},
        {"whole-word", 'w', 0, G_OPTION_ARG_NONE, &options.whole_word, N_("Match whole words"), NULL},
        {"ignore-accents", 'a', 0, G_OPTION_ARG_NONE, &options.ignore_accents, N_("Ignore accents"), NULL},
        {"regex", 'x', 0, G_OPTION_ARG_NONE, &options.regex, N_("The search term is a regular expression"), NULL},
        {"filter", 'f', 0, G_OPTION_ARG_STRING, &options.filter, N_("Use a filter of the app"), N_("NAME")},
        {"sort", 's', 0, G_OPTION_ARG_STRING, &options.sort, N_("Sort by this column (default: name)"), N_("COLUMN")},
        {"descending", 'd', 0, G_OPTION_ARG_NONE, &options.descending, N_("Sort in descending order"), NULL},
        {"limit", 'n', 0, G_OPTION_ARG_INT64, &options.limit, N_("Print no more than this many results"), N_("NUMBER")},
        {"offset", 'o', 0, G_OPTION_ARG_INT64, &options.offset, N_("Skip this many results"), N_("NUMBER")},
        {"columns", 'c', 0, G_OPTION_ARG_STRING, &options.columns, N_("Columns to print (default: full-path)"),
         N_("COLUMN,…")},
        {"header", 0, 0, G_OPTION_ARG_NONE, &options.header, N_("Print the names of the columns first"), NULL},
        {"null", '0', 0, G_OPTION_ARG_NONE, &options.null, N_("End each result with a NUL byte, for xargs -0"), NULL},
        {"csv", 0, 0, G_OPTION_ARG_NONE, &options.csv, N_("Print comma separated values with a header"), NULL},
        {"efu", 0, 0, G_OPTION_ARG_NONE, &options.file_list, N_("Print a file list, which can be indexed like a folder"), NULL},
        {"create-file-list", 0, 0, G_OPTION_ARG_FILENAME, &options.create_file_list,
         N_("Write a file list (*.efu) of the folder FOLDER instead of searching"), N_("FILE FOLDER")},
        {"count", 0, 0, G_OPTION_ARG_NONE, &options.count, N_("Only print the number of results"), NULL},
        {"database", 0, 0, G_OPTION_ARG_FILENAME, &options.database, N_("Use another index file"), N_("FILE")},
        {"instance", 0, 0, G_OPTION_ARG_STRING, &options.instance, N_("Use the index of a separate instance of the app"), N_("NAME")},
        {"version", 'v', 0, G_OPTION_ARG_NONE, &options.version, N_("Print version information and exit"), NULL},
        {G_OPTION_REMAINING, 0, 0, G_OPTION_ARG_STRING_ARRAY, &options.terms, NULL, NULL},
        {NULL}};

    g_autoptr(GOptionContext) context = g_option_context_new(_("[SEARCH TERM…]"));
    g_option_context_add_main_entries(context, entries, GETTEXT_PACKAGE);
    g_option_context_set_summary(context, _("Search files and folders in the index of LSearch"));
    g_option_context_set_description(
        context,
        _("Columns: full-path, name, path, extension, type, size, modified, created, accessed, owner, permissions,\n  runs, last-run\n\n"
          "The search term has the same syntax as in the app. Results are taken from the saved index: changes since the\n"
          "app or \"lsearch --update-database\" saved it last are missing.\n\n"
          "Exit status: 0 with results, 1 without results, 2 after an error"));

    g_autoptr(GError) error = NULL;
    int status = EXIT_ERROR;
    if (!fsearch_instance_init(argc, argv, &error) || !g_option_context_parse(context, &argc, &argv, &error)) {
        g_printerr("%s\n", error->message);
    }
    else if (options.version) {
        g_print("lsearch-cli %s\n", PACKAGE_VERSION);
        status = 0;
    }
    else if (options.csv + options.null + options.file_list > 1) {
        g_printerr("%s\n", _("Only one of --csv, --efu and --null can be used"));
    }
    else if (options.create_file_list) {
        status = create_file_list(&options);
    }
    else if (options.offset < 0 || options.limit < -1) {
        g_printerr("%s\n", _("Numbers must not be negative"));
    }
    else {
        status = run(&options);
    }

    g_free(options.columns);
    g_free(options.create_file_list);
    g_free(options.database);
    g_free(options.filter);
    g_free(options.instance);
    g_free(options.sort);
    g_strfreev(options.terms);
    return status;
}
