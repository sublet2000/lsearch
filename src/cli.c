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

// Searches the index of the app from the command line. If the app isn't running, the index is read from the file.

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
#include "fsearch_dbus.h"
#include "fsearch_export.h"
#include "fsearch_file_list.h"
#include "fsearch_search_request.h"

#include <glib/gi18n.h>
#include <locale.h>
#include <gio/gunixfdlist.h>
#include <gio/gunixinputstream.h>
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
    gboolean saved;
    gboolean version;
    gboolean whole_word;
    int64_t limit;
    int64_t offset;
} Options;

static FsearchSearchRequest *
get_request(const Options *options) {
    g_autofree char *term = options->terms ? g_strjoinv(" ", options->terms) : g_strdup("");
    FsearchSearchRequest *request = fsearch_search_request_new(term);
    request->filter = g_strdup(options->filter);
    if (options->sort) {
        g_free(request->sort);
        request->sort = g_strdup(options->sort);
    }
    if (options->columns) {
        g_free(request->columns);
        request->columns = g_strdup(options->columns);
    }
    request->format = options->csv         ? FSEARCH_EXPORT_FORMAT_CSV
                    : options->file_list ? FSEARCH_EXPORT_FORMAT_FILE_LIST
                    : options->null      ? FSEARCH_EXPORT_FORMAT_NUL
                                         : FSEARCH_EXPORT_FORMAT_TXT;
    request->header = options->header;
    request->descending = options->descending;
    request->ignore_accents = options->ignore_accents;
    request->match_case = options->match_case;
    request->match_path = options->match_path;
    request->regex = options->regex;
    request->whole_word = options->whole_word;
    request->limit = options->limit;
    request->offset = options->offset;
    return request;
}

static bool
print_output(int fd, GError **error) {
    g_autoptr(GInputStream) input = g_unix_input_stream_new(fd, TRUE);
    g_autoptr(GOutputStream) output = g_unix_output_stream_new(STDOUT_FILENO, FALSE);
    return g_output_stream_splice(output, input, G_OUTPUT_STREAM_SPLICE_NONE, NULL, error) >= 0;
}

// Only looks for a bus which is already there, GIO would start a new one if a display is available
static GDBusConnection *
get_session_bus(void) {
    if (!g_getenv("DBUS_SESSION_BUS_ADDRESS")) {
        g_autofree char *socket = g_build_filename(g_get_user_runtime_dir(), "bus", NULL);
        if (!g_file_test(socket, G_FILE_TEST_EXISTS)) {
            return NULL;
        }
    }
    return g_bus_get_sync(G_BUS_TYPE_SESSION, NULL, NULL);
}

// The running app knows about changes which aren't saved yet. Returns false if it isn't running or has no index.
static bool
search_in_app(FsearchSearchRequest *request, bool count, uint32_t *num_results, GError **error) {
    g_autoptr(GDBusConnection) connection = get_session_bus();
    if (!connection) {
        return false;
    }
    const int64_t limit = request->limit;
    if (count) {
        request->limit = 0;
    }
    g_autofree char *bus_name = fsearch_instance_get_bus_name(APP_ID);
    g_autofree char *object_path = fsearch_instance_get_object_path(bus_name);
    g_autoptr(GUnixFDList) fd_list = NULL;
    g_autoptr(GError) call_error = NULL;
    // Reading files can take any time
    g_autoptr(GVariant) reply = g_dbus_connection_call_with_unix_fd_list_sync(
        connection,
        bus_name,
        object_path,
        FSEARCH_DBUS_INTERFACE,
        "Export",
        g_variant_new("(s@a{sv})", request->term, fsearch_search_request_get_options(request)),
        G_VARIANT_TYPE("(uh)"),
        G_DBUS_CALL_FLAGS_NO_AUTO_START,
        G_MAXINT,
        NULL,
        &fd_list,
        NULL,
        &call_error);
    request->limit = limit;
    if (!reply) {
        if (g_error_matches(call_error, G_DBUS_ERROR, G_DBUS_ERROR_INVALID_ARGS)) {
            g_dbus_error_strip_remote_error(call_error);
            g_propagate_error(error, g_steal_pointer(&call_error));
            return true;
        }
        // Not running, not ready, or another version
        return false;
    }
    int32_t fd_idx = 0;
    g_variant_get(reply, "(uh)", num_results, &fd_idx);
    const int fd = g_unix_fd_list_get(fd_list, fd_idx, error);
    if (fd < 0) {
        return true;
    }
    if (count) {
        close(fd);
        return true;
    }
    print_output(fd, error);
    return true;
}

static int
finish(const Options *options, uint32_t num_results, const GError *error) {
    if (error) {
        g_printerr("%s\n", error->message);
        return EXIT_ERROR;
    }
    if (options->count) {
        g_print("%u\n", num_results);
    }
    return num_results > 0 ? EXIT_FOUND : EXIT_NOT_FOUND;
}

static int
run(const Options *options) {
    g_autoptr(FsearchSearchRequest) request = get_request(options);
    uint32_t num_results = 0;
    g_autoptr(GError) error = NULL;
    if (!options->saved && !options->database && search_in_app(request, options->count, &num_results, &error)) {
        return finish(options, num_results, error);
    }

    // The config is only needed for the filters and the place of the index
    g_autoptr(FsearchConfig) config = g_new0(FsearchConfig, 1);
    if (!config_load(config)) {
        config_load_default(config);
    }
    g_autofree char *state_dir = fsearch_file_utils_get_app_user_state_dir();
    g_autofree char *run_history_path = g_build_filename(state_dir, "run_history", NULL);
    fsearch_run_history_init(run_history_path);

    g_autofree char *database = options->database ? g_strdup(options->database)
                                                  : config_get_database_path(config);
    g_autoptr(FsearchDatabaseIndexStore) store = NULL;
    if (!fsearch_database_file_load(database, NULL, &store, NULL, NULL, NULL, NULL)) {
        g_printerr(_("Could not load the index %s. It can be created with: lsearch --update-database\n"), database);
        return EXIT_ERROR;
    }
    g_autoptr(GOutputStream) stream = g_unix_output_stream_new(STDOUT_FILENO, FALSE);
    fsearch_search_request_run(request,
                               store,
                               VIEW_ID,
                               config->filters,
                               options->count ? NULL : fsearch_search_request_write_to_stream,
                               stream,
                               &num_results,
                               NULL,
                               &error);
    return finish(options, num_results, error);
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
        {"saved", 0, 0, G_OPTION_ARG_NONE, &options.saved, N_("Use the saved index, even if the app is running"), NULL},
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
          "The search term has the same syntax as in the app. If the app is running, it\n"
          "answers the search. Otherwise the saved index is used: changes since the app or\n"
          "\"lsearch --update-database\" saved it last are missing.\n\n"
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
