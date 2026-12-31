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

#include "fsearch_dbus_service.h"

#include "fsearch.h"
#include "fsearch_column.h"
#include "fsearch_dbus.h"
#include "fsearch_search_request.h"

#include <errno.h>
#include <gio/gunixfdlist.h>
#include <gio/gunixoutputstream.h>
#include <sys/mman.h>
#include <unistd.h>

// Views with lower ids belong to windows
#define FIRST_VIEW_ID 0x80000000
// Keeps the messages far below the limit of D-Bus. There's no limit for Export.
#define DEFAULT_ROW_LIMIT 1000
#define MAX_ROW_LIMIT 100000
#define NUM_THREADS 2

struct FsearchDbusService {
    GDBusConnection *connection;
    guint registration_id;
    GThreadPool *pool;
    // Cancels everything when the app quits
    GCancellable *cancellable;
};

typedef struct {
    GDBusMethodInvocation *invocation;
    FsearchDatabase *db;
    FsearchFilterManager *filters;
    FsearchSearchRequest *request;
    GCancellable *cancellable;
    GCancellable *service_cancellable;
    gulong service_cancelled_id;
    // Cancels the search when nobody waits for it anymore
    guint watch_id;
    bool export;
} Job;

static const char introspection_xml[] =
    "<node>"
    "  <interface name='" FSEARCH_DBUS_INTERFACE "'>"
    "    <method name='Search'>"
    "      <arg name='term' type='s' direction='in'/>"
    "      <arg name='options' type='a{sv}' direction='in'/>"
    "      <arg name='total' type='u' direction='out'/>"
    "      <arg name='rows' type='aas' direction='out'/>"
    "    </method>"
    "    <method name='Export'>"
    "      <annotation name='org.gtk.GDBus.C.UnixFD' value='true'/>"
    "      <arg name='term' type='s' direction='in'/>"
    "      <arg name='options' type='a{sv}' direction='in'/>"
    "      <arg name='total' type='u' direction='out'/>"
    "      <arg name='output' type='h' direction='out'/>"
    "    </method>"
    "    <method name='UpdateIndex'/>"
    "    <property name='State' type='s' access='read'>"
    "      <annotation name='org.freedesktop.DBus.Property.EmitsChangedSignal' value='false'/>"
    "    </property>"
    "    <property name='NumFiles' type='u' access='read'>"
    "      <annotation name='org.freedesktop.DBus.Property.EmitsChangedSignal' value='false'/>"
    "    </property>"
    "    <property name='NumFolders' type='u' access='read'>"
    "      <annotation name='org.freedesktop.DBus.Property.EmitsChangedSignal' value='false'/>"
    "    </property>"
    "  </interface>"
    "</node>";

static void
job_free(Job *job) {
    g_cancellable_disconnect(job->service_cancellable, job->service_cancelled_id);
    g_clear_object(&job->service_cancellable);
    if (job->watch_id) {
        g_bus_unwatch_name(job->watch_id);
    }
    g_clear_object(&job->invocation);
    g_clear_object(&job->db);
    g_clear_object(&job->cancellable);
    g_clear_pointer(&job->filters, fsearch_filter_manager_unref);
    g_clear_pointer(&job->request, fsearch_search_request_free);
    g_free(job);
}

static gboolean
job_free_idle(gpointer user_data) {
    job_free(user_data);
    return G_SOURCE_REMOVE;
}

static bool
append_rows(FsearchDatabaseIndexStore *store,
            uint32_t view_id,
            const FsearchSearchRequest *request,
            GArray *columns,
            uint32_t start,
            uint32_t num_entries,
            gpointer user_data,
            GCancellable *cancellable,
            GError **error) {
    GVariantBuilder *rows = user_data;
    const FsearchDatabaseEntryInfoFlags flags = fsearch_export_get_info_flags(FSEARCH_EXPORT_FORMAT_TXT, columns);
    for (uint32_t i = 0; i < num_entries; ++i) {
        g_autoptr(FsearchDatabaseEntryInfo)
            info = fsearch_database_index_store_get_entry_info(store, start + i, view_id, flags);
        if (!info) {
            break;
        }
        g_variant_builder_open(rows, G_VARIANT_TYPE_STRING_ARRAY);
        for (uint32_t c = 0; c < columns->len; ++c) {
            const FsearchDatabaseIndexProperty property = g_array_index(columns, FsearchDatabaseIndexProperty, c);
            g_autofree char *text = fsearch_column_get_raw_text(property, info);
            // File names can contain anything, but D-Bus only accepts UTF-8
            g_variant_builder_add_value(rows, g_variant_new_take_string(g_utf8_make_valid(text, -1)));
        }
        g_variant_builder_close(rows);
    }
    return true;
}

static bool
run_search(Job *job, FsearchDatabaseIndexStore *store, uint32_t view_id, GError **error) {
    if (job->request->limit < 0) {
        job->request->limit = DEFAULT_ROW_LIMIT;
    }
    job->request->limit = MIN(job->request->limit, MAX_ROW_LIMIT);
    g_autoptr(GVariantBuilder) rows = g_variant_builder_new(G_VARIANT_TYPE("aas"));
    uint32_t total = 0;
    if (!fsearch_search_request_run(job->request,
                                    store,
                                    view_id,
                                    job->filters,
                                    append_rows,
                                    rows,
                                    &total,
                                    job->cancellable,
                                    error)) {
        return false;
    }
    g_dbus_method_invocation_return_value(g_steal_pointer(&job->invocation), g_variant_new("(uaas)", total, rows));
    return true;
}

// The output goes to a file in memory. If it was written directly to a pipe of the other program, everybody would have
// to wait as long as that doesn't read.
static bool
run_export(Job *job, FsearchDatabaseIndexStore *store, uint32_t view_id, GError **error) {
    const int fd = memfd_create("lsearch-export", MFD_CLOEXEC);
    if (fd < 0) {
        const int errsv = errno;
        g_set_error_literal(error, G_IO_ERROR, g_io_error_from_errno(errsv), g_strerror(errsv));
        return false;
    }
    g_autoptr(GOutputStream) stream = g_unix_output_stream_new(fd, TRUE);
    uint32_t total = 0;
    if (!fsearch_search_request_run(job->request,
                                    store,
                                    view_id,
                                    job->filters,
                                    fsearch_search_request_write_to_stream,
                                    stream,
                                    &total,
                                    job->cancellable,
                                    error)) {
        return false;
    }
    // The other program shares the position with us
    lseek(fd, 0, SEEK_SET);
    g_autoptr(GUnixFDList) fd_list = g_unix_fd_list_new();
    const int fd_idx = g_unix_fd_list_append(fd_list, fd, error);
    if (fd_idx < 0) {
        return false;
    }
    g_dbus_method_invocation_return_value_with_unix_fd_list(g_steal_pointer(&job->invocation),
                                                            g_variant_new("(uh)", total, fd_idx),
                                                            fd_list);
    return true;
}

static void
run_job(gpointer data, gpointer user_data) {
    static volatile gint num_jobs = 0;
    Job *job = data;
    const uint32_t view_id = FIRST_VIEW_ID + ((uint32_t)g_atomic_int_add(&num_jobs, 1) & 0xFFFF);

    g_autoptr(FsearchDatabaseIndexStore) store = fsearch_database_get_store(job->db);
    g_autoptr(GError) error = NULL;
    if (!store) {
        g_dbus_method_invocation_return_dbus_error(g_steal_pointer(&job->invocation),
                                                   FSEARCH_DBUS_ERROR_NOT_READY,
                                                   "There is no index yet");
    }
    else if (!(job->export ? run_export(job, store, view_id, &error) : run_search(job, store, view_id, &error))) {
        if (g_error_matches(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT)) {
            g_dbus_method_invocation_return_error_literal(g_steal_pointer(&job->invocation),
                                                          G_DBUS_ERROR,
                                                          G_DBUS_ERROR_INVALID_ARGS,
                                                          error->message);
        }
        else {
            g_dbus_method_invocation_return_gerror(g_steal_pointer(&job->invocation), error);
        }
    }
    // The app waits for this thread and saves the index when it quits, which needs the last reference
    g_clear_object(&job->db);
    // The name has to be unwatched in the thread which watches it
    g_idle_add(job_free_idle, job);
}

static void
on_caller_vanished(GDBusConnection *connection, const char *name, gpointer user_data) {
    g_cancellable_cancel(user_data);
}

static void
on_service_cancelled(GCancellable *service_cancellable, gpointer user_data) {
    g_cancellable_cancel(user_data);
}

static void
start_job(FsearchDbusService *self, GVariant *parameters, GDBusMethodInvocation *invocation, bool export) {
    FsearchApplication *app = FSEARCH_APPLICATION_DEFAULT;
    if (!fsearch_application_has_index(app)) {
        g_dbus_method_invocation_return_dbus_error(invocation, FSEARCH_DBUS_ERROR_NOT_READY, "There is no index yet");
        return;
    }
    const char *term = NULL;
    g_autoptr(GVariant) options = NULL;
    g_variant_get(parameters, "(&s@a{sv})", &term, &options);
    g_autoptr(GError) error = NULL;
    FsearchSearchRequest *request = fsearch_search_request_new_from_options(term, options, &error);
    if (!request) {
        g_dbus_method_invocation_return_error_literal(invocation,
                                                      G_DBUS_ERROR,
                                                      G_DBUS_ERROR_INVALID_ARGS,
                                                      error->message);
        return;
    }
    Job *job = g_new0(Job, 1);
    job->invocation = invocation;
    job->request = request;
    job->export = export;
    job->db = fsearch_application_get_db(app);
    // The filters can be changed in the preferences meanwhile
    job->filters = fsearch_filter_manager_copy(fsearch_application_get_config(app)->filters);
    job->cancellable = g_cancellable_new();
    job->service_cancellable = g_object_ref(self->cancellable);
    job->service_cancelled_id = g_cancellable_connect(self->cancellable,
                                                      G_CALLBACK(on_service_cancelled),
                                                      g_object_ref(job->cancellable),
                                                      g_object_unref);
    const char *sender = g_dbus_method_invocation_get_sender(invocation);
    if (sender) {
        job->watch_id = g_bus_watch_name_on_connection(self->connection,
                                                       sender,
                                                       G_BUS_NAME_WATCHER_FLAGS_NONE,
                                                       NULL,
                                                       on_caller_vanished,
                                                       g_object_ref(job->cancellable),
                                                       g_object_unref);
    }
    g_thread_pool_push(self->pool, job, NULL);
}

static void
on_method_call(GDBusConnection *connection,
               const char *sender,
               const char *object_path,
               const char *interface_name,
               const char *method_name,
               GVariant *parameters,
               GDBusMethodInvocation *invocation,
               gpointer user_data) {
    if (g_str_equal(method_name, "UpdateIndex")) {
        g_action_group_activate_action(G_ACTION_GROUP(FSEARCH_APPLICATION_DEFAULT), "update_database", NULL);
        g_dbus_method_invocation_return_value(invocation, NULL);
        return;
    }
    start_job(user_data, parameters, invocation, g_str_equal(method_name, "Export"));
}

static GVariant *
on_get_property(GDBusConnection *connection,
                const char *sender,
                const char *object_path,
                const char *interface_name,
                const char *property_name,
                GError **error,
                gpointer user_data) {
    FsearchApplication *app = FSEARCH_APPLICATION_DEFAULT;
    if (g_str_equal(property_name, "NumFiles")) {
        return g_variant_new_uint32(fsearch_application_get_num_db_files(app));
    }
    if (g_str_equal(property_name, "NumFolders")) {
        return g_variant_new_uint32(fsearch_application_get_num_db_folders(app));
    }
    switch (fsearch_application_get_db_state(app)) {
    case FSEARCH_DATABASE_STATE_SCANNING:
        return g_variant_new_string("scanning");
    case FSEARCH_DATABASE_STATE_LOADING:
        return g_variant_new_string("loading");
    default:
        return g_variant_new_string(fsearch_application_has_index(app) ? "idle" : "loading");
    }
}

FsearchDbusService *
fsearch_dbus_service_new(GDBusConnection *connection, const char *object_path, GError **error) {
    g_return_val_if_fail(connection, NULL);
    static const GDBusInterfaceVTable vtable = {.method_call = on_method_call, .get_property = on_get_property};

    g_autoptr(GDBusNodeInfo) info = g_dbus_node_info_new_for_xml(introspection_xml, error);
    if (!info) {
        return NULL;
    }
    FsearchDbusService *self = g_new0(FsearchDbusService, 1);
    self->registration_id =
        g_dbus_connection_register_object(connection, object_path, info->interfaces[0], &vtable, self, NULL, error);
    if (self->registration_id == 0) {
        g_free(self);
        return NULL;
    }
    self->connection = g_object_ref(connection);
    self->cancellable = g_cancellable_new();
    self->pool = g_thread_pool_new(run_job, self, NUM_THREADS, FALSE, NULL);
    return self;
}

void
fsearch_dbus_service_free(FsearchDbusService *self) {
    g_return_if_fail(self);
    g_dbus_connection_unregister_object(self->connection, self->registration_id);
    g_cancellable_cancel(self->cancellable);
    g_thread_pool_free(self->pool, FALSE, TRUE);
    g_clear_object(&self->cancellable);
    g_clear_object(&self->connection);
    g_free(self);
}
