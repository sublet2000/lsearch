#define G_LOG_DOMAIN "fsearch-database"

#ifdef HAVE_CONFIG_H
#include <config.h>
#endif

#include "fsearch_database.h"

#include "fsearch_database_entry.h"
#include "fsearch_database_entry_info.h"
#include "fsearch_database_exclude_manager.h"
#include "fsearch_database_file.h"
#include "fsearch_database_include_manager.h"
#include "fsearch_database_index.h"
#include "fsearch_database_index_properties.h"
#include "fsearch_database_index_store.h"
#include "fsearch_database_info.h"
#include "fsearch_database_rescan_manager.h"
#include "fsearch_database_search_info.h"
#include "fsearch_database_search_view.h"
#include "fsearch_database_work.h"
#include "fsearch_instance.h"
#include "fsearch_query.h"
#include "fsearch_result.h"
#include "fsearch_selection_type.h"

#include <config.h>
#ifdef HAVE_MALLOC_TRIM
#include <malloc.h>
#endif

#include <gio/gio.h>
#include <glib-object.h>
#include <glib.h>
#include <glib/gstdio.h>
#include <glib/gi18n.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>

struct _FsearchDatabase {
    GObject parent_instance;

    // The database will be loaded from and saved to this file
    GFile *file;
    // Where the index was before, NULL if there's nothing to delete
    char *previous_file_path;
    GMutex file_mutex;
    FsearchDatabaseIncludeManager *include_manager;
    FsearchDatabaseExcludeManager *exclude_manager;
    // The properties which new scans have to index. The current store can still have others, until its rescan is done.
    FsearchDatabaseIndexPropertyFlags index_flags;

    GThread *worker_thread;
    GMainContext *worker_ctx;
    GMainLoop *worker_loop;

    GThreadPool *io_pool;

    // Reads files for searches
    GThreadPool *read_pool;
    // Id of the view -> ReadFilesJob. Only used by the worker thread.
    GHashTable *read_jobs;

    GCancellable *cancellable;

    // Cancellable of the most recently queued scan
    GCancellable *scan_cancellable;
    GMutex scan_mutex;

    FsearchDatabaseIndexStore *store;
    FsearchDatabaseIndexStore *pending_store;
    FsearchDatabaseRescanManager *rescan_manager;

    GMutex mutex;

    bool disposed;
};

G_DEFINE_TYPE(FsearchDatabase, fsearch_database, G_TYPE_OBJECT)

enum { PROP_0, PROP_FILE, PROP_INCLUDE_MANAGER, PROP_EXCLUDE_MANAGER, PROP_INDEX_FLAGS, NUM_PROPERTIES };

static GParamSpec *properties[NUM_PROPERTIES];

typedef enum FsearchDatabaseSignalType {
    SIGNAL_LOAD_STARTED,
    SIGNAL_LOAD_FINISHED,
    SIGNAL_ITEM_INFO_READY,
    SIGNAL_SAVE_STARTED,
    SIGNAL_SAVE_FINISHED,
    SIGNAL_SCAN_STARTED,
    SIGNAL_SCAN_FINISHED,
    SIGNAL_SEARCH_STARTED,
    SIGNAL_SEARCH_FINISHED,
    SIGNAL_SEARCH_PROGRESS,
    SIGNAL_SORT_STARTED,
    SIGNAL_SORT_FINISHED,
    SIGNAL_SELECTION_CHANGED,
    SIGNAL_TOTAL_SIZE_READY,
    SIGNAL_EXPORT_FINISHED,
    SIGNAL_DATABASE_CHANGED,
    SIGNAL_DATABASE_PROGRESS,
    SIGNAL_APPLY_STARTED,
    SIGNAL_APPLY_FINISHED,
    NUM_DATABASE_SIGNALS,
} FsearchDatabaseSignalType;

static guint signals[NUM_DATABASE_SIGNALS];

static void
index_store_event_cb(FsearchDatabaseIndexStore *store,
                     FsearchDatabaseIndexStoreEventKind kind,
                     gpointer data,
                     gpointer user_data);

static void
on_index_scan_requested(const char *path, gpointer user_data);

// endregion

// region Signaling
typedef struct FsearchSignalEmitContext {
    // Weak, so queued emissions can't resurrect a database that's already being disposed
    GWeakRef db;
    FsearchDatabaseSignalType type;
    gpointer arg1;
    gpointer arg2;
    gpointer arg3;
    GDestroyNotify arg1_free_func;
    GDestroyNotify arg2_free_func;
    GDestroyNotify arg3_free_func;
    guint n_args;
} FsearchSignalEmitContext;

static void
signal_emit_context_free(FsearchSignalEmitContext *ctx) {
    if (ctx->arg1_free_func) {
        g_clear_pointer(&ctx->arg1, ctx->arg1_free_func);
    }
    if (ctx->arg2_free_func) {
        g_clear_pointer(&ctx->arg2, ctx->arg2_free_func);
    }
    if (ctx->arg3_free_func) {
        g_clear_pointer(&ctx->arg3, ctx->arg3_free_func);
    }
    g_weak_ref_clear(&ctx->db);
    g_clear_pointer(&ctx, free);
}

static FsearchSignalEmitContext *
signal_emit_context_new(FsearchDatabase *db,
                        FsearchDatabaseSignalType type,
                        gpointer arg1,
                        gpointer arg2,
                        gpointer arg3,
                        guint n_args,
                        GDestroyNotify arg1_free_func,
                        GDestroyNotify arg2_free_func,
                        GDestroyNotify arg3_free_func) {
    FsearchSignalEmitContext *ctx = calloc(1, sizeof(FsearchSignalEmitContext));
    g_assert(ctx != NULL);

    g_weak_ref_init(&ctx->db, db);
    ctx->type = type;
    ctx->arg1 = arg1;
    ctx->arg2 = arg2;
    ctx->arg3 = arg3;
    ctx->n_args = n_args;
    ctx->arg1_free_func = arg1_free_func;
    ctx->arg2_free_func = arg2_free_func;
    ctx->arg3_free_func = arg3_free_func;
    return ctx;
}

const char *
signal_type_to_name(FsearchDatabaseSignalType type) {
    switch (type) {
    case SIGNAL_LOAD_STARTED:
        return "SIGNAL_LOAD_STARTED";
    case SIGNAL_LOAD_FINISHED:
        return "SIGNAL_LOAD_FINISHED";
    case SIGNAL_ITEM_INFO_READY:
        return "SIGNAL_ITEM_INFO_READY";
    case SIGNAL_SAVE_STARTED:
        return "SIGNAL_SAVE_STARTED";
    case SIGNAL_SAVE_FINISHED:
        return "SIGNAL_SAVE_FINISHED";
    case SIGNAL_SCAN_STARTED:
        return "SIGNAL_SCAN_STARTED";
    case SIGNAL_SCAN_FINISHED:
        return "SIGNAL_SCAN_FINISHED";
    case SIGNAL_SEARCH_STARTED:
        return "SIGNAL_SEARCH_STARTED";
    case SIGNAL_SEARCH_FINISHED:
        return "SIGNAL_SEARCH_FINISHED";
    case SIGNAL_SEARCH_PROGRESS:
        return "SIGNAL_SEARCH_PROGRESS";
    case SIGNAL_SORT_STARTED:
        return "SIGNAL_SORT_STARTED";
    case SIGNAL_SORT_FINISHED:
        return "SIGNAL_SORT_FINISHED";
    case SIGNAL_SELECTION_CHANGED:
        return "SIGNAL_SELECTION_CHANGED";
    case SIGNAL_TOTAL_SIZE_READY:
        return "SIGNAL_TOTAL_SIZE_READY";
    case SIGNAL_EXPORT_FINISHED:
        return "SIGNAL_EXPORT_FINISHED";
    case SIGNAL_DATABASE_CHANGED:
        return "SIGNAL_DATABASE_CHANGED";
    case SIGNAL_DATABASE_PROGRESS:
        return "SIGNAL_DATABASE_PROGRESS";
    case SIGNAL_APPLY_STARTED:
        return "SIGNAL_APPLY_STARTED";
    case SIGNAL_APPLY_FINISHED:
        return "SIGNAL_APPLY_FINISHED";
    case NUM_DATABASE_SIGNALS:
        return "UNKNOWN";
    default:
        g_assert_not_reached();
    }
}

static gboolean
signal_emit_cb(gpointer user_data) {
    FsearchSignalEmitContext *ctx = user_data;

    g_autoptr(FsearchDatabase) db = g_weak_ref_get(&ctx->db);
    if (!db) {
        // The database is already gone, drop the emission
        g_clear_pointer(&ctx, signal_emit_context_free);
        return G_SOURCE_REMOVE;
    }

    switch (ctx->n_args) {
    case 0:
        g_signal_emit(db, signals[ctx->type], 0);
        break;
    case 1:
        g_signal_emit(db, signals[ctx->type], 0, ctx->arg1);
        break;
    case 2:
        g_signal_emit(db, signals[ctx->type], 0, ctx->arg1, ctx->arg2);
        break;
    case 3:
        g_signal_emit(db, signals[ctx->type], 0, ctx->arg1, ctx->arg2, ctx->arg3);
        break;
    default:
        g_assert_not_reached();
    }

    g_clear_pointer(&ctx, signal_emit_context_free);

    return G_SOURCE_REMOVE;
}

static void
signal_emit0(FsearchDatabase *self, FsearchDatabaseSignalType type) {
    if (g_cancellable_is_cancelled(self->cancellable)) {
        g_debug("signal_emit0: cancelling signal %s", signal_type_to_name(type));
        return;
    }
    g_idle_add(signal_emit_cb, signal_emit_context_new(self, type, NULL, NULL, NULL, 0, NULL, NULL, NULL));
}

static void
signal_emit(FsearchDatabase *self,
            FsearchDatabaseSignalType type,
            gpointer arg1,
            gpointer arg2,
            guint n_args,
            GDestroyNotify arg1_free_func,
            GDestroyNotify arg2_free_func) {
    FsearchSignalEmitContext
        *ctx = signal_emit_context_new(self, type, arg1, arg2, NULL, n_args, arg1_free_func, arg2_free_func, NULL);
    if (g_cancellable_is_cancelled(self->cancellable)) {
        g_debug("signal_emit: cancelling signal %s", signal_type_to_name(type));
        // Still free the ownership-transferred args (worker thread keeps emitting until it joins)
        g_clear_pointer(&ctx, signal_emit_context_free);
        return;
    }
    g_idle_add(signal_emit_cb, ctx);
}

static void
signal_emit3(FsearchDatabase *self,
             FsearchDatabaseSignalType type,
             gpointer arg1,
             gpointer arg2,
             gpointer arg3,
             GDestroyNotify arg1_free_func,
             GDestroyNotify arg2_free_func,
             GDestroyNotify arg3_free_func) {
    FsearchSignalEmitContext
        *ctx = signal_emit_context_new(self, type, arg1, arg2, arg3, 3, arg1_free_func, arg2_free_func, arg3_free_func);
    if (g_cancellable_is_cancelled(self->cancellable)) {
        g_debug("signal_emit3: cancelling signal %s", signal_type_to_name(type));
        g_clear_pointer(&ctx, signal_emit_context_free);
        return;
    }
    g_idle_add(signal_emit_cb, ctx);
}

static void
signal_emit_item_info_ready(FsearchDatabase *self, guint id, guint idx, FsearchDatabaseEntryInfo *info) {
    // `info` may be NULL: the requested row no longer exists in the current search view (e.g. it
    // was replaced by a newer/cancelled search while this request was in flight). Emitting the
    // signal regardless of success lets callers clear any placeholder they cached for `idx`
    // instead of it being stuck unresolved until their whole cache is later reset wholesale.
    signal_emit3(self,
                 SIGNAL_ITEM_INFO_READY,
                 GUINT_TO_POINTER(id),
                 GUINT_TO_POINTER(idx),
                 info,
                 NULL,
                 NULL,
                 (GDestroyNotify)fsearch_database_entry_info_unref);
}

static void
signal_emit_search_finished(FsearchDatabase *self, guint id, FsearchDatabaseSearchInfo *info) {
    signal_emit(self,
                SIGNAL_SEARCH_FINISHED,
                GUINT_TO_POINTER(id),
                info,
                2,
                NULL,
                (GDestroyNotify)fsearch_database_search_info_unref);
}

static void
signal_emit_search_progress(FsearchDatabase *self, guint id, uint32_t num_read, uint32_t num_files) {
    signal_emit3(self,
                 SIGNAL_SEARCH_PROGRESS,
                 GUINT_TO_POINTER(id),
                 GUINT_TO_POINTER(num_read),
                 GUINT_TO_POINTER(num_files),
                 NULL,
                 NULL,
                 NULL);
}

static void
signal_emit_sort_finished(FsearchDatabase *self, guint id, FsearchDatabaseSearchInfo *info) {
    signal_emit(self,
                SIGNAL_SORT_FINISHED,
                GUINT_TO_POINTER(id),
                info,
                2,
                NULL,
                (GDestroyNotify)fsearch_database_search_info_unref);
}

static void
signal_emit_selection_changed(FsearchDatabase *self, FsearchDatabaseSearchInfo *info) {
    signal_emit(self,
                SIGNAL_SELECTION_CHANGED,
                GUINT_TO_POINTER(fsearch_database_search_info_get_id(info)),
                info,
                2,
                NULL,
                (GDestroyNotify)fsearch_database_search_info_unref);
}

static void
signal_emit_database_changed(FsearchDatabase *self, FsearchDatabaseInfo *info) {
    signal_emit(self, SIGNAL_DATABASE_CHANGED, info, NULL, 1, (GDestroyNotify)fsearch_database_info_unref, NULL);
}

static void
signal_emit_database_progress(FsearchDatabase *self, char *text) {
    signal_emit(self, SIGNAL_DATABASE_PROGRESS, text, NULL, 1, (GDestroyNotify)free, NULL);
}

static void
signal_emit_apply_started(FsearchDatabase *self) {
    signal_emit0(self, SIGNAL_APPLY_STARTED);
}

static void
signal_emit_apply_finished(FsearchDatabase *self) {
    signal_emit0(self, SIGNAL_APPLY_FINISHED);
}

// endregion

// region Database private
static FsearchDatabaseExcludeManager *
database_get_exclude_manager(FsearchDatabase *self) {
    if (self->exclude_manager) {
        return g_object_ref(self->exclude_manager);
    }
    return self->store ? fsearch_database_index_store_get_exclude_manager(self->store) : NULL;
}

static FsearchDatabaseIncludeManager *
database_get_include_manager(FsearchDatabase *self) {
    if (self->include_manager) {
        return g_object_ref(self->include_manager);
    }
    return self->store ? fsearch_database_index_store_get_include_manager(self->store) : NULL;
}

static uint32_t
database_get_num_files(FsearchDatabase *self) {
    return self->store ? fsearch_database_index_store_get_num_files(self->store) : 0;
}

static uint32_t
database_get_num_folders(FsearchDatabase *self) {
    return self->store ? fsearch_database_index_store_get_num_folders(self->store) : 0;
}

static FsearchDatabaseInfo *
database_get_info(FsearchDatabase *self) {
    g_return_val_if_fail(self, NULL);
    g_autoptr(FsearchDatabaseIncludeManager) include_manager = database_get_include_manager(self);
    g_autoptr(FsearchDatabaseExcludeManager) exclude_manager = database_get_exclude_manager(self);
    return fsearch_database_info_new(include_manager,
                                     exclude_manager,
                                     database_get_num_files(self),
                                     database_get_num_folders(self));
}

static GFile *
database_get_file_default() {
    return g_file_new_build_filename(g_get_user_data_dir(), fsearch_instance_get_folder_name(), APP_DIR_NAME ".db", NULL);
}

static FsearchResult
database_get_entry_info_non_blocking(FsearchDatabase *self,
                                     FsearchDatabaseWork *work,
                                     FsearchDatabaseEntryInfo **info_out) {
    g_return_val_if_fail(self, FSEARCH_RESULT_FAILED);
    g_return_val_if_fail(work, FSEARCH_RESULT_FAILED);
    g_return_val_if_fail(info_out, FSEARCH_RESULT_FAILED);

    const uint32_t idx = fsearch_database_work_item_info_get_index(work);
    const uint32_t id = fsearch_database_work_get_view_id(work);
    const FsearchDatabaseEntryInfoFlags flags = fsearch_database_work_item_info_get_flags(work);

    *info_out = fsearch_database_index_store_get_entry_info(self->store, idx, id, flags);
    return FSEARCH_RESULT_SUCCESS;
}

static FsearchResult
database_get_entry_info(FsearchDatabase *self, FsearchDatabaseWork *work, FsearchDatabaseEntryInfo **info_out) {
    // DB must be locked
    g_autoptr(GMutexLocker) locker = fsearch_database_index_store_get_locker(self->store);
    g_assert_nonnull(locker);
    return database_get_entry_info_non_blocking(self, work, info_out);
}

static void
database_sort(FsearchDatabase *self, FsearchDatabaseWork *work) {
    // DB must be locked
    g_return_if_fail(self);
    g_return_if_fail(self->store);

    const uint32_t id = fsearch_database_work_get_view_id(work);
    const FsearchDatabaseIndexProperty sort_order = fsearch_database_work_sort_get_sort_order(work);
    const FsearchSortDirection sort_direction = fsearch_database_work_sort_get_sort_direction(work);
    g_autoptr(GCancellable) cancellable = fsearch_database_work_get_cancellable(work);

    signal_emit(self, SIGNAL_SORT_STARTED, GUINT_TO_POINTER(id), NULL, 1, NULL, NULL);

    g_autoptr(GMutexLocker) locker = fsearch_database_index_store_get_locker(self->store);
    g_assert_nonnull(locker);

    fsearch_database_index_store_sort_results(self->store, id, sort_order, sort_direction, cancellable);

    signal_emit_sort_finished(self, id, fsearch_database_index_store_get_search_info(self->store, id));
}

// region Reading files
// Don't start with every key press
#define READ_FILES_DELAY (250 * G_TIME_SPAN_MILLISECOND)
#define READ_FILES_PROGRESS_INTERVAL (150 * G_TIME_SPAN_MILLISECOND)
#define READ_FILES_UPDATE_INTERVAL (300 * G_TIME_SPAN_MILLISECOND)

// Reads files for the results of a view, see fsearch_file_tests.h
typedef struct {
    FsearchDatabase *db;
    guint view_id;
    FsearchQuery *query;
    GCancellable *cancellable;
    int64_t start_time;

    GMutex mutex;
    uint32_t num_threads;
    int64_t next_progress_time;
    int64_t next_update_time;
    bool has_new_results;
    // The worker thread already knows that it has to update the results
    bool update_queued;

    volatile gint ref_count;
} ReadFilesJob;

static void
read_files_job_unref(ReadFilesJob *job) {
    if (g_atomic_int_dec_and_test(&job->ref_count)) {
        g_clear_pointer(&job->query, fsearch_query_unref);
        g_clear_object(&job->cancellable);
        g_mutex_clear(&job->mutex);
        g_free(job);
    }
}

static void
read_files_job_cancel_and_unref(ReadFilesJob *job) {
    g_cancellable_cancel(job->cancellable);
    read_files_job_unref(job);
}

static void
read_files_job_queue_update_locked(ReadFilesJob *job) {
    if (!job->update_queued) {
        job->update_queued = true;
        g_autoptr(FsearchDatabaseWork) work = fsearch_database_work_new_files_read(job->view_id, job->query);
        fsearch_database_queue_work(job->db, work);
    }
}

static void
read_files_cb(gpointer data, gpointer user_data) {
    ReadFilesJob *job = data;
    FsearchFileTests *tests = job->query->file_tests;

    while (!g_cancellable_is_cancelled(job->cancellable) && g_get_monotonic_time() < job->start_time) {
        g_usleep(10 * G_TIME_SPAN_MILLISECOND);
    }

    g_autoptr(FsearchContentReader) reader = fsearch_content_reader_new();
    bool matched = false;
    while (!g_cancellable_is_cancelled(job->cancellable)
           && fsearch_file_tests_read_next(tests, reader, &matched, job->cancellable)) {
        g_autoptr(GMutexLocker) locker = g_mutex_locker_new(&job->mutex);
        job->has_new_results |= matched || job->query->has_inverted_file_tests;

        const int64_t now = g_get_monotonic_time();
        if (now >= job->next_progress_time) {
            job->next_progress_time = now + READ_FILES_PROGRESS_INTERVAL;
            uint32_t num_read = 0;
            uint32_t num_files = 0;
            fsearch_file_tests_get_progress(tests, &num_read, &num_files);
            signal_emit_search_progress(job->db, job->view_id, num_read, num_files);
        }
        if (job->has_new_results && now >= job->next_update_time) {
            read_files_job_queue_update_locked(job);
        }
    }

    g_mutex_lock(&job->mutex);
    job->num_threads--;
    // The other threads might still need a while for big files
    if (job->num_threads == 0 || job->has_new_results) {
        read_files_job_queue_update_locked(job);
    }
    g_mutex_unlock(&job->mutex);

    read_files_job_unref(job);
}

static void
read_files_job_start_threads(FsearchDatabase *self, ReadFilesJob *job) {
    g_autoptr(GMutexLocker) locker = g_mutex_locker_new(&job->mutex);
    for (; job->num_threads < FSEARCH_FILE_TESTS_NUM_THREADS; ++job->num_threads) {
        g_atomic_int_inc(&job->ref_count);
        g_thread_pool_push(self->read_pool, job, NULL);
    }
}

// `cancellable` can be NULL
static void
database_read_files(FsearchDatabase *self, guint view_id, FsearchQuery *query, int64_t delay, GCancellable *cancellable) {
    const ReadFilesJob *old_job = g_hash_table_lookup(self->read_jobs, GUINT_TO_POINTER(view_id));
    if (old_job && old_job->query == query) {
        // It'll also find those files which were added in the meantime
        return;
    }
    g_hash_table_remove(self->read_jobs, GUINT_TO_POINTER(view_id));
    if (!query->file_tests || !fsearch_file_tests_has_unread_files(query->file_tests)) {
        return;
    }

    ReadFilesJob *job = g_new0(ReadFilesJob, 1);
    job->db = self;
    job->view_id = view_id;
    job->query = fsearch_query_ref(query);
    job->cancellable = cancellable ? g_object_ref(cancellable) : g_cancellable_new();
    job->start_time = g_get_monotonic_time() + delay;
    job->ref_count = 1;
    g_mutex_init(&job->mutex);
    g_hash_table_insert(self->read_jobs, GUINT_TO_POINTER(view_id), job);
    read_files_job_start_threads(self, job);
}

static void
database_start_reading_files(FsearchDatabase *self, FsearchDatabaseWork *work) {
    if (!self->store) {
        return;
    }
    g_autoptr(FsearchQuery) query = fsearch_database_work_search_get_query(work);
    const guint view_id = fsearch_database_work_get_view_id(work);

    g_autoptr(GMutexLocker) locker = fsearch_database_index_store_get_locker(self->store);
    FsearchDatabaseSearchView *view = fsearch_database_index_store_get_search_view(self->store, view_id);
    g_autoptr(FsearchQuery) view_query = view ? fsearch_database_search_view_get_query(view) : NULL;
    if (view_query == query) {
        database_read_files(self, view_id, query, 0, NULL);
    }
}

static void
database_files_read(FsearchDatabase *self, FsearchDatabaseWork *work) {
    g_autoptr(FsearchQuery) query = fsearch_database_work_search_get_query(work);
    const guint view_id = fsearch_database_work_get_view_id(work);
    ReadFilesJob *job = g_hash_table_lookup(self->read_jobs, GUINT_TO_POINTER(view_id));
    if (!job || job->query != query) {
        // There's a new search by now
        return;
    }

    g_mutex_lock(&job->mutex);
    const bool is_done = job->num_threads == 0;
    job->update_queued = false;
    job->has_new_results = false;
    g_mutex_unlock(&job->mutex);

    const bool is_cancelled = g_cancellable_is_cancelled(job->cancellable);
    if (is_cancelled) {
        fsearch_file_tests_stop(query->file_tests);
    }

    g_autoptr(GMutexLocker) locker = fsearch_database_index_store_get_locker(self->store);
    const int64_t start_time = g_get_monotonic_time();
    // What's known so far is still worth to be shown after it was cancelled
    if (!fsearch_database_index_store_repeat_search_locked(self->store, view_id, query, NULL)) {
        g_hash_table_remove(self->read_jobs, GUINT_TO_POINTER(view_id));
        return;
    }
    signal_emit_selection_changed(self, fsearch_database_index_store_get_search_info(self->store, view_id));

    if (is_done) {
        if (!is_cancelled && fsearch_file_tests_has_unread_files(query->file_tests)) {
            // Some files have changed, or there were too many
            read_files_job_start_threads(self, job);
            return;
        }
        g_hash_table_remove(self->read_jobs, GUINT_TO_POINTER(view_id));
        signal_emit_search_progress(self, view_id, 0, 0);
        return;
    }

    // Most of the time should be left for others if there are many results
    const int64_t now = g_get_monotonic_time();
    g_autoptr(GMutexLocker) job_locker = g_mutex_locker_new(&job->mutex);
    job->next_update_time = now + MAX(READ_FILES_UPDATE_INTERVAL, 4 * (now - start_time));
}

static void
queue_read_files(uint32_t view_id, FsearchQuery *query, gpointer user_data) {
    g_autoptr(FsearchDatabaseWork) work = fsearch_database_work_new_read_files(view_id, query);
    fsearch_database_queue_work(user_data, work);
}
// endregion

static bool
database_search(FsearchDatabase *self, FsearchDatabaseWork *work) {
    // DB must be locked
    g_return_val_if_fail(self, false);
    g_return_val_if_fail(self->store, false);

    const uint32_t id = fsearch_database_work_get_view_id(work);

    g_autoptr(FsearchQuery) query = fsearch_database_work_search_get_query(work);
    FsearchDatabaseIndexProperty sort_order = fsearch_database_work_search_get_sort_order(work);
    const FsearchSortDirection sort_direction = fsearch_database_work_search_get_sort_direction(work);
    g_autoptr(GCancellable) cancellable = fsearch_database_work_get_cancellable(work);

    signal_emit(self, SIGNAL_SEARCH_STARTED, GUINT_TO_POINTER(id), NULL, 1, NULL, NULL);

    g_autoptr(GMutexLocker) locker = fsearch_database_index_store_get_locker(self->store);
    g_assert_nonnull(locker);

    const bool result = fsearch_database_index_store_search(self->store, id, query, sort_order, sort_direction, cancellable);
    // Properties without a sorted index come back sorted by name. Sorting by type is too slow to do it for every search.
    if (result && sort_order != DATABASE_INDEX_PROPERTY_FILETYPE) {
        fsearch_database_index_store_sort_results(self->store, id, sort_order, sort_direction, cancellable);
    }

    signal_emit_search_finished(self, id, fsearch_database_index_store_get_search_info(self->store, id));

    // Whatever was read for the previous search of this view isn't needed anymore
    g_hash_table_remove(self->read_jobs, GUINT_TO_POINTER(id));
    if (result) {
        database_read_files(self, id, query, READ_FILES_DELAY, cancellable);
    }

    return result;
}

static void
index_store_event_cb(FsearchDatabaseIndexStore *store,
                     FsearchDatabaseIndexStoreEventKind kind,
                     gpointer data,
                     gpointer user_data) {
    g_assert(user_data);
    FsearchDatabase *self = FSEARCH_DATABASE(user_data);

    switch (kind) {
    case FSEARCH_DATABASE_INDEX_STORE_EVENT_CONTENT_CHANGED:
        signal_emit_database_changed(self, database_get_info(self));
        fsearch_database_index_store_foreach_view_with_unread_files_locked(store, queue_read_files, self);
        break;
    case FSEARCH_DATABASE_INDEX_STORE_EVENT_PROGRESS:
        signal_emit_database_progress(self, (char *)data);
        break;
    case FSEARCH_DATABASE_INDEX_STORE_EVENT_VIEW_CHANGED:
        signal_emit_selection_changed(self, (FsearchDatabaseSearchInfo *)data);
        break;
    case FSEARCH_DATABASE_INDEX_STORE_EVENT_APPLY_STARTED:
        signal_emit_apply_started(self);
        break;
    case FSEARCH_DATABASE_INDEX_STORE_EVENT_APPLY_FINISHED:
        signal_emit_apply_finished(self);
        break;
    case FSEARCH_DATABASE_INDEX_STORE_EVENT_RESCAN_NEEDED: {
        g_autofree char *path = data;
        on_index_scan_requested(path, self);
        break;
    }
    default:
        g_assert_not_reached();
    }
}

static void
database_modify_selection(FsearchDatabase *self, FsearchDatabaseWork *work) {
    // DB must be locked
    g_return_if_fail(self);
    g_return_if_fail(self->store);
    g_return_if_fail(work);
    const uint32_t view_id = fsearch_database_work_get_view_id(work);
    const FsearchSelectionType type = fsearch_database_work_modify_selection_get_type(work);
    const int32_t start_idx = fsearch_database_work_modify_selection_get_start_idx(work);
    const int32_t end_idx = fsearch_database_work_modify_selection_get_end_idx(work);

    g_autoptr(GMutexLocker) locker = fsearch_database_index_store_get_locker(self->store);
    g_assert_nonnull(locker);

    fsearch_database_index_store_modify_selection(self->store, view_id, type, start_idx, end_idx);

    FsearchDatabaseSearchInfo *info = fsearch_database_index_store_get_search_info(self->store, view_id);
    if (!info) {
        // No search view for this id (e.g. the search matched nothing) - nothing was selected
        return;
    }
    signal_emit_selection_changed(self, info);
}

static void
database_get_total_size(FsearchDatabase *self, FsearchDatabaseWork *work) {
    // DB must be locked
    g_return_if_fail(self);
    g_return_if_fail(self->store);

    const uint32_t id = fsearch_database_work_get_view_id(work);
    g_autoptr(GCancellable) cancellable = fsearch_database_work_get_cancellable(work);
    if (g_cancellable_is_cancelled(cancellable)) {
        return;
    }

    g_autoptr(GMutexLocker) locker = fsearch_database_index_store_get_locker(self->store);
    g_assert_nonnull(locker);

    FsearchDatabaseSearchInfo *info = fsearch_database_index_store_get_search_info_with_sizes(self->store, id, cancellable);
    if (info) {
        signal_emit(self,
                    SIGNAL_TOTAL_SIZE_READY,
                    GUINT_TO_POINTER(id),
                    info,
                    2,
                    NULL,
                    (GDestroyNotify)fsearch_database_search_info_unref);
    }
}

static bool
export_results(FsearchDatabase *self, FsearchDatabaseWork *work, GError **error) {
    const uint32_t id = fsearch_database_work_get_view_id(work);
    g_autoptr(GFile) file = fsearch_database_work_export_get_file(work);
    g_autoptr(GArray) columns = fsearch_database_work_export_get_columns(work);
    g_autoptr(GCancellable) cancellable = fsearch_database_work_get_cancellable(work);
    const FsearchExportFormat format = fsearch_database_work_export_get_format(work);

    // An existing file is only replaced once everything is written
    g_autoptr(GFileOutputStream) stream =
        g_file_replace(file, NULL, FALSE, G_FILE_CREATE_REPLACE_DESTINATION, cancellable, error);
    if (!stream) {
        return false;
    }

    g_autoptr(GMutexLocker) locker = fsearch_database_index_store_get_locker(self->store);
    g_assert_nonnull(locker);
    g_autoptr(FsearchDatabaseSearchInfo) info = fsearch_database_index_store_get_search_info(self->store, id);
    const uint32_t num_entries = info ? fsearch_database_search_info_get_num_entries(info) : 0;

    if (!fsearch_export_write(G_OUTPUT_STREAM(stream),
                              self->store,
                              id,
                              format,
                              columns,
                              format == FSEARCH_EXPORT_FORMAT_CSV || format == FSEARCH_EXPORT_FORMAT_FILE_LIST,
                              0,
                              num_entries,
                              cancellable,
                              error)) {
        // Closing it with a cancelled cancellable keeps the existing file
        g_autoptr(GCancellable) cancelled = g_cancellable_new();
        g_cancellable_cancel(cancelled);
        g_output_stream_close(G_OUTPUT_STREAM(stream), cancelled, NULL);
        return false;
    }
    return g_output_stream_close(G_OUTPUT_STREAM(stream), cancellable, error);
}

static void
database_export(FsearchDatabase *self, FsearchDatabaseWork *work) {
    // DB must be locked
    g_return_if_fail(self);
    g_return_if_fail(self->store);

    g_autoptr(GError) error = NULL;
    export_results(self, work, &error);
    signal_emit(self,
                SIGNAL_EXPORT_FINISHED,
                GUINT_TO_POINTER(fsearch_database_work_get_view_id(work)),
                error ? g_strdup(error->message) : NULL,
                2,
                NULL,
                g_free);
}

void
fsearch_database_move_file(FsearchDatabase *self, const char *path) {
    g_return_if_fail(self);
    g_return_if_fail(path);

    g_mutex_lock(&self->file_mutex);
    g_autofree char *current_path = g_file_get_path(self->file);
    const bool is_different = g_strcmp0(current_path, path) != 0;
    if (is_different) {
        // If the last one was never written, the one before is still there
        if (!self->previous_file_path) {
            self->previous_file_path = g_steal_pointer(&current_path);
        }
        if (g_strcmp0(self->previous_file_path, path) == 0) {
            g_clear_pointer(&self->previous_file_path, g_free);
        }
        g_clear_object(&self->file);
        self->file = g_file_new_for_path(path);
    }
    g_mutex_unlock(&self->file_mutex);

    if (is_different) {
        g_autoptr(FsearchDatabaseWork) work = fsearch_database_work_new_save();
        fsearch_database_queue_work(self, work);
    }
}

static void
database_save(FsearchDatabase *self, gboolean notify) {
    // DB must be locked
    g_return_if_fail(self);
    g_return_if_fail(self->file);
    g_return_if_fail(self->store);

    if (notify) {
        signal_emit0(self, SIGNAL_SAVE_STARTED);
    }

    g_mutex_lock(&self->file_mutex);
    g_autofree char *file_path = g_file_get_path(self->file);
    g_autofree char *previous_file_path = g_strdup(self->previous_file_path);
    g_mutex_unlock(&self->file_mutex);

    g_autoptr(GMutexLocker) locker = fsearch_database_index_store_get_locker(self->store);
    g_assert_nonnull(locker);
    if (fsearch_database_file_save(self->store, file_path) && previous_file_path) {
        g_unlink(previous_file_path);
        g_autoptr(GMutexLocker) file_locker = g_mutex_locker_new(&self->file_mutex);
        // It can have changed in the meantime
        if (g_strcmp0(self->previous_file_path, previous_file_path) == 0) {
            g_clear_pointer(&self->previous_file_path, g_free);
        }
    }

    if (notify) {
        signal_emit0(self, SIGNAL_SAVE_FINISHED);
    }
}

static void
on_index_scan_requested(const char *path, gpointer user_data) {
    FsearchDatabase *self = FSEARCH_DATABASE(user_data);
    g_autoptr(FsearchDatabaseWork) work = fsearch_database_work_new_rescan_index(path);
    fsearch_database_queue_work(self, work);
}

static void
on_full_scan_requested(gpointer user_data) {
    FsearchDatabase *self = FSEARCH_DATABASE(user_data);
    g_autoptr(FsearchDatabaseWork) work = fsearch_database_work_new_rescan();
    fsearch_database_queue_work(self, work);
}

static void
io_thread_cb(gpointer data, gpointer user_data) {
    g_autoptr(FsearchDatabaseWork) work = data;
    FsearchDatabase *db = user_data;
    g_return_if_fail(work);
    g_return_if_fail(db);

    bool queue_work = false;

    FsearchDatabaseWorkKind kind = fsearch_database_work_get_kind(work);
    switch (kind) {
    case FSEARCH_DATABASE_WORK_SCAN_FINISHED: {
        g_autoptr(FsearchDatabaseIndexStore) store = fsearch_database_work_scan_finished_get_index_store(work);
        g_autoptr(GCancellable) cancellable = fsearch_database_work_get_cancellable(work);
        fsearch_database_index_store_start(store, cancellable);
        queue_work = true;
        break;
    }
    case FSEARCH_DATABASE_WORK_RESCAN_INDEX_FINISHED: {
        g_autoptr(FsearchDatabaseIndex) new_index = fsearch_database_work_rescan_index_finished_get_index(work);
        g_autoptr(GCancellable) cancellable = fsearch_database_work_get_cancellable(work);
        // The worker thread also has to know when it failed or was cancelled
        fsearch_database_index_scan(new_index, cancellable);
        queue_work = true;
        break;
    }
    default:
        g_assert_not_reached();
    }
    if (queue_work && !g_cancellable_is_cancelled(db->cancellable)) {
        fsearch_database_queue_work(db, work);
    }
}

static void
database_set_store(FsearchDatabase *self, FsearchDatabaseIndexStore *store) {
    g_return_if_fail(self);

    g_clear_pointer(&self->store, fsearch_database_index_store_unref);
    self->store = store ? fsearch_database_index_store_ref(store) : NULL;

    g_autoptr(FsearchDatabaseIncludeManager) include_manager = fsearch_database_index_store_get_include_manager(
        self->store);
    g_set_object(&self->include_manager, include_manager);

    g_autoptr(FsearchDatabaseExcludeManager) exclude_manager = fsearch_database_index_store_get_exclude_manager(
        self->store);
    g_set_object(&self->exclude_manager, exclude_manager);

    if (self->rescan_manager) {
        fsearch_database_rescan_manager_notify_new_config(self->rescan_manager, include_manager);
    }
}

static void
database_apply_run_history(FsearchDatabase *self) {
    // DB must be locked
    g_return_if_fail(self);

    g_autoptr(GMutexLocker) locker = fsearch_database_index_store_get_locker(self->store);
    g_assert_nonnull(locker);

    fsearch_database_index_store_apply_run_history_locked(self->store);
}

static void
database_remove_items(FsearchDatabase *self, FsearchDatabaseWork *work) {
    // DB must be locked
    g_return_if_fail(self);
    g_return_if_fail(work);

    g_autoptr(DynamicArray) item_paths = fsearch_database_work_notify_items_removed_get_item_paths(work);
    g_return_if_fail(item_paths);

    g_autoptr(GMutexLocker) locker = fsearch_database_index_store_get_locker(self->store);
    g_assert_nonnull(locker);

    fsearch_database_index_store_remove_paths_locked(self->store, item_paths, self->rescan_manager);

    g_autoptr(DynamicArray) new_item_paths = fsearch_database_work_notify_items_removed_get_new_item_paths(work);
    if (new_item_paths) {
        fsearch_database_index_store_add_paths_locked(self->store, new_item_paths);
    }
}

// Clears self->scan_cancellable, unless a newer scan has already replaced it.
static void
database_clear_scan_cancellable_if_current(FsearchDatabase *self, FsearchDatabaseWork *work) {
    g_autoptr(GCancellable) cancellable = fsearch_database_work_get_cancellable(work);
    g_autoptr(GMutexLocker) locker = g_mutex_locker_new(&self->scan_mutex);
    if (self->scan_cancellable == cancellable) {
        g_clear_object(&self->scan_cancellable);
    }
}

static void
database_scan_finished(FsearchDatabase *self, FsearchDatabaseWork *work) {
    // DB must be locked
    g_return_if_fail(self);
    g_return_if_fail(work);

    g_autoptr(FsearchDatabaseIndexStore) store = fsearch_database_work_scan_finished_get_index_store(work);

    if (store == self->pending_store) {
        g_clear_pointer(&self->pending_store, fsearch_database_index_store_unref);
    }

    // If the scan was cancelled, fsearch_database_index_store_start() never finished building
    // `store`. leave the current, still-intact store in place.
    if (fsearch_database_index_store_is_running(store)) {
        database_set_store(self, store);

        g_autoptr(GMutexLocker) locker = fsearch_database_index_store_get_locker(self->store);
        g_assert_nonnull(locker);

        fsearch_database_index_store_start_monitoring(self->store);

#ifdef HAVE_MALLOC_TRIM
        malloc_trim(0);
#endif
    }
    else if (self->rescan_manager) {
        fsearch_database_rescan_manager_notify_full_scan_cancelled(self->rescan_manager);
    }

    database_clear_scan_cancellable_if_current(self, work);

    signal_emit(self,
                SIGNAL_SCAN_FINISHED,
                database_get_info(self),
                NULL,
                1,
                (GDestroyNotify)fsearch_database_info_unref,
                NULL);
}

static void
database_rescan_sync(FsearchDatabase *db,
                     FsearchDatabaseIncludeManager *include_manager,
                     FsearchDatabaseExcludeManager *exclude_manager,
                     FsearchDatabaseIndexPropertyFlags flags) {
    // DB must be locked
    g_autoptr(FsearchDatabaseIndexStore) store = fsearch_database_index_store_new(include_manager,
                                                                                  exclude_manager,
                                                                                  flags,
                                                                                  index_store_event_cb,
                                                                                  db);
    g_return_if_fail(store);

    database_set_store(db, store);
    g_clear_pointer(&db->pending_store, fsearch_database_index_store_unref);

    fsearch_database_index_store_start(store, NULL);
}

static void
database_rescan(FsearchDatabase *self, FsearchDatabaseWork *work) {
    // DB must be locked
    g_return_if_fail(self);
    g_return_if_fail(work);
    g_return_if_fail(self->store || self->pending_store);

    // Shutting down: don't push a scan the io pool would have to finish before it can be freed
    if (g_cancellable_is_cancelled(self->cancellable)) {
        return;
    }

    signal_emit0(self, SIGNAL_SCAN_STARTED);

    g_autoptr(GCancellable) cancellable = fsearch_database_work_get_cancellable(work);

    g_autoptr(FsearchDatabaseIncludeManager) include_manager = NULL;
    g_autoptr(FsearchDatabaseExcludeManager) exclude_manager = NULL;

    // If there is already another scan running, we must use the index store config of the pending store
    // This ensures that the rescan we are about to queue uses this new config instead of the current one.
    FsearchDatabaseIndexStore *source_store = self->pending_store ? self->pending_store : self->store;

    g_autoptr(GMutexLocker) locker = fsearch_database_index_store_get_locker(source_store);
    g_assert_nonnull(locker);
    include_manager = fsearch_database_index_store_get_include_manager(source_store);
    exclude_manager = fsearch_database_index_store_get_exclude_manager(source_store);

    g_autoptr(FsearchDatabaseIndexStore) store = fsearch_database_index_store_new(include_manager,
                                                                                  exclude_manager,
                                                                                  self->index_flags,
                                                                                  index_store_event_cb,
                                                                                  self);
    g_return_if_fail(store);

    g_clear_pointer(&self->pending_store, fsearch_database_index_store_unref);
    self->pending_store = fsearch_database_index_store_ref(store);

    // The IO thread is expecting work objects -> use scan_finished kind to wrap the index store
    g_autoptr(FsearchDatabaseWork) new_work = fsearch_database_work_new_scan_finished(
        store,
        (void *(*)(void *))fsearch_database_index_store_ref,
        (GDestroyNotify)fsearch_database_index_store_unref,
        cancellable);

    g_thread_pool_push(self->io_pool, g_steal_pointer(&new_work), NULL);
}

static void
database_rescan_index(FsearchDatabase *self, FsearchDatabaseWork *work) {
    // DB must be locked
    g_return_if_fail(self);
    g_return_if_fail(self->store);
    g_return_if_fail(work);

    // Shutting down: don't push a scan the io pool would have to finish before it can be freed
    if (g_cancellable_is_cancelled(self->cancellable)) {
        return;
    }

    const char *path = fsearch_database_work_rescan_index_get_path(work);

    g_autoptr(FsearchDatabaseIndex) new_index = fsearch_database_index_store_create_index_for_rescan(self->store, path);

    if (!new_index) {
        g_warning("[db] rescan_index: failed to create index for rescan: %s", path);
        database_clear_scan_cancellable_if_current(self, work);
        return;
    }

    signal_emit0(self, SIGNAL_SCAN_STARTED);

    g_autoptr(GCancellable) cancellable = fsearch_database_work_get_cancellable(work);

    // Push to the IO pool to perform the actual scan
    g_autoptr(FsearchDatabaseWork) new_work = fsearch_database_work_new_rescan_index_finished(new_index, cancellable);
    g_thread_pool_push(self->io_pool, g_steal_pointer(&new_work), NULL);
}

static void
database_rescan_index_finished(FsearchDatabase *self, FsearchDatabaseWork *work) {
    // DB must be locked
    g_return_if_fail(self);
    g_return_if_fail(work);

    g_autoptr(FsearchDatabaseIndex) new_index = fsearch_database_work_rescan_index_finished_get_index(work);

    if (!self->store) {
        // The store was fully replaced by a concurrent full rescan - nothing to do.
        return;
    }

    // If cancelled or failed, don't apply `new_index` -- but always emit SIGNAL_SCAN_FINISHED below so the
    // UI's cancel state clears.
    g_autoptr(GCancellable) cancellable = fsearch_database_work_get_cancellable(work);
    const char *path = fsearch_database_index_get_path(new_index);
    const bool is_offline = fsearch_database_index_wants_root_reappear_poll(new_index);
    if (is_offline) {
        g_debug("[db] index rescan failed: %s", path);
    }
    else if (!g_cancellable_is_cancelled(cancellable)) {
        signal_emit_database_progress(self, g_strdup(_("Index rescan: applying changes…")));

        signal_emit_apply_started(self);
        const bool replaced = fsearch_database_index_store_replace_index(self->store, new_index);
        signal_emit_apply_finished(self);

        if (replaced) {
#ifdef HAVE_MALLOC_TRIM
            malloc_trim(0);
#endif
        }
    }

    if (self->rescan_manager) {
        if (is_offline) {
            fsearch_database_rescan_manager_notify_index_offline(self->rescan_manager, path);
        }
        else {
            fsearch_database_rescan_manager_notify_index_finished(self->rescan_manager, path);
        }
    }

    database_clear_scan_cancellable_if_current(self, work);

    g_autoptr(GMutexLocker) store_locker = fsearch_database_index_store_get_locker(self->store);
    g_assert_nonnull(store_locker);

    signal_emit(self,
                SIGNAL_SCAN_FINISHED,
                database_get_info(self),
                NULL,
                1,
                (GDestroyNotify)fsearch_database_info_unref,
                NULL);
}

static void
database_scan(FsearchDatabase *self, FsearchDatabaseWork *work) {
    // DB must be locked
    g_return_if_fail(self);
    g_return_if_fail(work);

    // Shutting down: don't push a scan the io pool would have to finish before it can be freed
    if (g_cancellable_is_cancelled(self->cancellable)) {
        return;
    }

    g_autoptr(FsearchDatabaseIncludeManager) include_manager = fsearch_database_work_scan_get_include_manager(work);
    g_autoptr(FsearchDatabaseExcludeManager) exclude_manager = fsearch_database_work_scan_get_exclude_manager(work);
    const FsearchDatabaseIndexPropertyFlags flags = fsearch_database_work_scan_get_flags(work);

    g_autoptr(GMutexLocker) locker = fsearch_database_index_store_get_locker(self->store);
    g_assert_nonnull(locker);

    self->index_flags = flags;

    if (self->store && fsearch_database_index_store_get_flags(self->store) == flags
        && fsearch_database_include_manager_equal(database_get_include_manager(self), include_manager)
        && fsearch_database_exclude_manager_equal(database_get_exclude_manager(self), exclude_manager)) {
        g_debug("[scan] new config is identical to the current one. No scan necessary.");
        database_clear_scan_cancellable_if_current(self, work);
        return;
    }

    g_clear_pointer(&locker, g_mutex_locker_free);

    signal_emit0(self, SIGNAL_SCAN_STARTED);

    g_autoptr(GCancellable) cancellable = fsearch_database_work_get_cancellable(work);

    g_autoptr(FsearchDatabaseIndexStore) store = fsearch_database_index_store_new(include_manager,
                                                                                  exclude_manager,
                                                                                  flags,
                                                                                  index_store_event_cb,
                                                                                  self);
    g_return_if_fail(store);

    g_clear_pointer(&self->pending_store, fsearch_database_index_store_unref);
    self->pending_store = fsearch_database_index_store_ref(store);

    // The IO thread is expecting work objects -> use scan_finished kind to wrap the index store
    g_autoptr(FsearchDatabaseWork) new_work = fsearch_database_work_new_scan_finished(
        store,
        (void *(*)(void *))fsearch_database_index_store_ref,
        (GDestroyNotify)fsearch_database_index_store_unref,
        cancellable);

    g_thread_pool_push(self->io_pool, g_steal_pointer(&new_work), NULL);
}

static void
database_load(FsearchDatabase *self) {
    // DB must be locked
    g_return_if_fail(self);
    g_return_if_fail(self->file);

    signal_emit0(self, SIGNAL_LOAD_STARTED);

    g_autoptr(FsearchDatabaseIndexStore) store = NULL;
    g_mutex_lock(&self->file_mutex);
    g_autofree char *file_path = g_file_get_path(self->file);
    g_mutex_unlock(&self->file_mutex);
    g_autoptr(FsearchDatabaseIncludeManager) include_manager = database_get_include_manager(self);
    g_autoptr(FsearchDatabaseExcludeManager) exclude_manager = database_get_exclude_manager(self);
    if (!include_manager) {
        include_manager = fsearch_database_include_manager_new_with_defaults();
    }
    if (!exclude_manager) {
        exclude_manager = fsearch_database_exclude_manager_new_with_defaults();
    }

    const bool res = fsearch_database_file_load(file_path,
                                                NULL,
                                                &store,
                                                include_manager,
                                                exclude_manager,
                                                index_store_event_cb,
                                                self);

    if (!res) {
        store = fsearch_database_index_store_new(include_manager,
                                                 exclude_manager,
                                                 self->index_flags,
                                                 index_store_event_cb,
                                                 self);
    }

    database_set_store(self, store);
    g_clear_pointer(&self->pending_store, fsearch_database_index_store_unref);

    if (self->rescan_manager) {
        // The old index stays usable until the scan with the new set of properties is done
        if (!res || fsearch_database_index_store_get_flags(store) != self->index_flags) {
            fsearch_database_rescan_manager_request_full_scan(self->rescan_manager);
        }
        else {
            fsearch_database_rescan_manager_trigger_startup_scans(self->rescan_manager);
        }
    }

    signal_emit(self,
                SIGNAL_LOAD_FINISHED,
                database_get_info(self),
                NULL,
                1,
                (GDestroyNotify)fsearch_database_info_unref,
                NULL);
}

// region DatabaseWorkWrapper
typedef struct {
    FsearchDatabase *db;
    FsearchDatabaseWork *work;
} DatabaseWorkWrapper;

static DatabaseWorkWrapper *
db_work_wrapper_new(FsearchDatabase *db, FsearchDatabaseWork *work) {
    DatabaseWorkWrapper *wrapper = g_new0(DatabaseWorkWrapper, 1);
    wrapper->db = db;
    wrapper->work = fsearch_database_work_ref(work);
    return wrapper;
}

static void
db_work_wrapper_free(DatabaseWorkWrapper *wrapper) {
    g_return_if_fail(wrapper);
    g_clear_pointer(&wrapper->work, fsearch_database_work_unref);
    g_free(wrapper);
}

// endregion
//
static gboolean
handle_work_in_worker_thread_cb(gpointer user_data) {
    DatabaseWorkWrapper *wrapper = user_data;
    FsearchDatabase *self = wrapper->db;
    FsearchDatabaseWork *work = wrapper->work;

    g_autoptr(GTimer) timer = g_timer_new();
    bool quit = false;

    g_autoptr(GMutexLocker) locker = g_mutex_locker_new(&self->mutex);
    g_assert_nonnull(locker);

    switch (fsearch_database_work_get_kind(work)) {
    case FSEARCH_DATABASE_WORK_QUIT:
        database_save(self, FALSE);
        quit = true;
        break;
    case FSEARCH_DATABASE_WORK_SAVE_TO_FILE:
        database_save(self, TRUE);
        break;
    case FSEARCH_DATABASE_WORK_LOAD_FROM_FILE:
        database_load(self);
        break;
    case FSEARCH_DATABASE_WORK_RESCAN:
        database_rescan(self, work);
        break;
    case FSEARCH_DATABASE_WORK_RESCAN_INDEX:
        database_rescan_index(self, work);
        break;
    case FSEARCH_DATABASE_WORK_RESCAN_INDEX_FINISHED:
        database_rescan_index_finished(self, work);
        break;
    case FSEARCH_DATABASE_WORK_SCAN:
        database_scan(self, work);
        break;
    case FSEARCH_DATABASE_WORK_SCAN_FINISHED:
        database_scan_finished(self, work);
        break;
    case FSEARCH_DATABASE_WORK_NOTIFY_ITEMS_REMOVED:
        database_remove_items(self, work);
        break;
    case FSEARCH_DATABASE_WORK_NOTIFY_RUN_HISTORY_CHANGED:
        database_apply_run_history(self);
        break;
    case FSEARCH_DATABASE_WORK_SEARCH:
        database_search(self, work);
        break;
    case FSEARCH_DATABASE_WORK_READ_FILES:
        database_start_reading_files(self, work);
        break;
    case FSEARCH_DATABASE_WORK_FILES_READ:
        database_files_read(self, work);
        break;
    case FSEARCH_DATABASE_WORK_SORT:
        database_sort(self, work);
        break;
    case FSEARCH_DATABASE_WORK_MODIFY_SELECTION:
        database_modify_selection(self, work);
        break;
    case FSEARCH_DATABASE_WORK_GET_TOTAL_SIZE:
        database_get_total_size(self, work);
        break;
    case FSEARCH_DATABASE_WORK_EXPORT:
        database_export(self, work);
        break;
    case FSEARCH_DATABASE_WORK_GET_ITEM_INFO: {
        FsearchDatabaseEntryInfo *info = NULL;
        database_get_entry_info(self, work, &info);
        // Emit regardless of whether info was found: a NULL result (e.g. the row no longer
        // exists in the current search view) still needs to reach the caller so it can stop
        // treating this index as "pending" and retry later instead of getting stuck.
        signal_emit_item_info_ready(self,
                                    fsearch_database_work_get_view_id(work),
                                    fsearch_database_work_item_info_get_index(work),
                                    g_steal_pointer(&info));
        break;
    }
    default:
        g_assert_not_reached();
    }

    if (quit) {
        g_main_loop_quit(self->worker_loop);
    }

    return G_SOURCE_REMOVE;
}

static gpointer
database_worker_thread(gpointer data) {
    FsearchDatabase *self = FSEARCH_DATABASE(data);
    g_main_context_push_thread_default(self->worker_ctx);
    g_main_loop_run(self->worker_loop);
    g_main_context_pop_thread_default(self->worker_ctx);
    return NULL;
}

// endregion

// region Database GObject
static void
fsearch_database_constructed(GObject *object) {
    FsearchDatabase *self = (FsearchDatabase *)object;

    g_assert(FSEARCH_IS_DATABASE(self));

    G_OBJECT_CLASS(fsearch_database_parent_class)->constructed(object);

    if (self->file == NULL) {
        self->file = database_get_file_default();
    }
}

static void
fsearch_database_dispose(GObject *object) {
    FsearchDatabase *self = (FsearchDatabase *)object;

    // Dispose can run more than once
    if (self->disposed) {
        G_OBJECT_CLASS(fsearch_database_parent_class)->dispose(object);
        return;
    }
    self->disposed = true;

    // Cancel ongoing work
    g_cancellable_cancel(self->cancellable);
    fsearch_database_cancel_scan(self);

    // Notify worker  thread to exit itself
    g_autoptr(FsearchDatabaseWork) quit_work = fsearch_database_work_new_quit();
    fsearch_database_queue_work(self, quit_work);

    // Wait for the worker thread to exit
    if (self->worker_thread) {
        g_thread_join(g_steal_pointer(&self->worker_thread));
    }

    g_clear_pointer(&self->rescan_manager, fsearch_database_rescan_manager_free);

    // Exit io thread pool
    if (self->io_pool) {
        g_thread_pool_free(g_steal_pointer(&self->io_pool), TRUE, TRUE);
    }

    // This cancels all jobs
    g_clear_pointer(&self->read_jobs, g_hash_table_unref);
    if (self->read_pool) {
        // The jobs still have to be released
        g_thread_pool_free(g_steal_pointer(&self->read_pool), FALSE, TRUE);
    }

    // Don't use g_clear_pointer here since index_store_unref will access self->store while terminating
    fsearch_database_index_store_unref(self->store);
    self->store = NULL;

    if (self->pending_store) {
        fsearch_database_index_store_unref(self->pending_store);
        self->pending_store = NULL;
    }

    // Clean up the worker loop and context. The stores can still queue work until they're gone.
    g_clear_pointer(&self->worker_loop, g_main_loop_unref);
    g_clear_pointer(&self->worker_ctx, g_main_context_unref);

    G_OBJECT_CLASS(fsearch_database_parent_class)->dispose(object);
}

static void
fsearch_database_finalize(GObject *object) {
    FsearchDatabase *self = (FsearchDatabase *)object;

    g_clear_object(&self->include_manager);
    g_clear_object(&self->exclude_manager);
    g_clear_object(&self->file);
    g_clear_pointer(&self->previous_file_path, g_free);

    g_clear_object(&self->cancellable);
    g_clear_object(&self->scan_cancellable);

    g_mutex_clear(&self->mutex);
    g_mutex_clear(&self->scan_mutex);

    G_OBJECT_CLASS(fsearch_database_parent_class)->finalize(object);
}

static void
fsearch_database_get_property(GObject *object, guint prop_id, GValue *value, GParamSpec *pspec) {
    FsearchDatabase *self = FSEARCH_DATABASE(object);

    switch (prop_id) {
    case PROP_FILE:
        g_value_set_object(value, self->file);
        break;
    case PROP_INCLUDE_MANAGER:
        g_value_set_object(value, self->include_manager);
        break;
    case PROP_EXCLUDE_MANAGER:
        g_value_set_object(value, self->exclude_manager);
        break;
    case PROP_INDEX_FLAGS:
        g_value_set_uint(value, self->index_flags);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
fsearch_database_set_property(GObject *object, guint prop_id, const GValue *value, GParamSpec *pspec) {
    FsearchDatabase *self = FSEARCH_DATABASE(object);

    switch (prop_id) {
    case PROP_FILE:
        self->file = g_value_get_object(value);
        break;
    case PROP_INCLUDE_MANAGER:
        self->include_manager = g_value_dup_object(value);
        break;
    case PROP_EXCLUDE_MANAGER:
        self->exclude_manager = g_value_dup_object(value);
        break;
    case PROP_INDEX_FLAGS:
        self->index_flags = g_value_get_uint(value);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
fsearch_database_class_init(FsearchDatabaseClass *klass) {
    GObjectClass *object_class = G_OBJECT_CLASS(klass);

    object_class->constructed = fsearch_database_constructed;
    object_class->dispose = fsearch_database_dispose;
    object_class->finalize = fsearch_database_finalize;
    object_class->set_property = fsearch_database_set_property;
    object_class->get_property = fsearch_database_get_property;

    properties[PROP_FILE] = g_param_spec_object("file",
                                                "File",
                                                "The file where the database will be loaded from or saved to by "
                                                "default",
                                                G_TYPE_FILE,
                                                G_PARAM_READWRITE | G_PARAM_CONSTRUCT_ONLY | G_PARAM_STATIC_STRINGS);
    properties[PROP_INCLUDE_MANAGER] = g_param_spec_object("include-manager",
                                                           "Include Manager",
                                                           "The list of includes this database is initialized with",
                                                           FSEARCH_TYPE_DATABASE_INCLUDE_MANAGER,
                                                           G_PARAM_READWRITE | G_PARAM_CONSTRUCT_ONLY
                                                               | G_PARAM_STATIC_STRINGS);
    properties[PROP_EXCLUDE_MANAGER] = g_param_spec_object("exclude-manager",
                                                           "Exclude Manager",
                                                           "The list of excludes this database is initialized with",
                                                           FSEARCH_TYPE_DATABASE_EXCLUDE_MANAGER,
                                                           G_PARAM_READWRITE | G_PARAM_CONSTRUCT_ONLY
                                                               | G_PARAM_STATIC_STRINGS);
    properties[PROP_INDEX_FLAGS] = g_param_spec_uint("index-flags",
                                                     "Index Flags",
                                                     "The properties this database is initialized with",
                                                     0,
                                                     G_MAXUINT,
                                                     DATABASE_INDEX_PROPERTY_FLAG_DEFAULT,
                                                     G_PARAM_READWRITE | G_PARAM_CONSTRUCT_ONLY
                                                         | G_PARAM_STATIC_STRINGS);

    g_object_class_install_properties(object_class, NUM_PROPERTIES, properties);

    signals[SIGNAL_LOAD_STARTED] =
        g_signal_new("load-started", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 0);
    signals[SIGNAL_LOAD_FINISHED] = g_signal_new("load-finished",
                                                 G_TYPE_FROM_CLASS(klass),
                                                 G_SIGNAL_RUN_LAST,
                                                 0,
                                                 NULL,
                                                 NULL,
                                                 NULL,
                                                 G_TYPE_NONE,
                                                 1,
                                                 FSEARCH_TYPE_DATABASE_INFO);
    signals[SIGNAL_SAVE_STARTED] =
        g_signal_new("save-started", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 0);
    signals[SIGNAL_SAVE_FINISHED] =
        g_signal_new("save-finished", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 0);
    signals[SIGNAL_SCAN_STARTED] =
        g_signal_new("scan-started", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 0);
    signals[SIGNAL_SCAN_FINISHED] = g_signal_new("scan-finished",
                                                 G_TYPE_FROM_CLASS(klass),
                                                 G_SIGNAL_RUN_LAST,
                                                 0,
                                                 NULL,
                                                 NULL,
                                                 NULL,
                                                 G_TYPE_NONE,
                                                 1,
                                                 FSEARCH_TYPE_DATABASE_INFO);
    signals[SIGNAL_SEARCH_STARTED] = g_signal_new("search-started",
                                                  G_TYPE_FROM_CLASS(klass),
                                                  G_SIGNAL_RUN_LAST,
                                                  0,
                                                  NULL,
                                                  NULL,
                                                  NULL,
                                                  G_TYPE_NONE,
                                                  1,
                                                  G_TYPE_UINT);
    signals[SIGNAL_SEARCH_FINISHED] = g_signal_new("search-finished",
                                                   G_TYPE_FROM_CLASS(klass),
                                                   G_SIGNAL_RUN_LAST,
                                                   0,
                                                   NULL,
                                                   NULL,
                                                   NULL,
                                                   G_TYPE_NONE,
                                                   2,
                                                   G_TYPE_UINT,
                                                   FSEARCH_TYPE_DATABASE_SEARCH_INFO);
    signals[SIGNAL_SORT_STARTED] = g_signal_new("sort-started",
                                                G_TYPE_FROM_CLASS(klass),
                                                G_SIGNAL_RUN_LAST,
                                                0,
                                                NULL,
                                                NULL,
                                                NULL,
                                                G_TYPE_NONE,
                                                1,
                                                G_TYPE_UINT);
    signals[SIGNAL_SORT_FINISHED] = g_signal_new("sort-finished",
                                                 G_TYPE_FROM_CLASS(klass),
                                                 G_SIGNAL_RUN_LAST,
                                                 0,
                                                 NULL,
                                                 NULL,
                                                 NULL,
                                                 G_TYPE_NONE,
                                                 2,
                                                 G_TYPE_UINT,
                                                 FSEARCH_TYPE_DATABASE_SEARCH_INFO);
    signals[SIGNAL_DATABASE_PROGRESS] = g_signal_new("database-progress",
                                                     G_TYPE_FROM_CLASS(klass),
                                                     G_SIGNAL_RUN_LAST,
                                                     0,
                                                     NULL,
                                                     NULL,
                                                     NULL,
                                                     G_TYPE_NONE,
                                                     1,
                                                     G_TYPE_STRING);
    signals[SIGNAL_DATABASE_CHANGED] = g_signal_new("database-changed",
                                                    G_TYPE_FROM_CLASS(klass),
                                                    G_SIGNAL_RUN_LAST,
                                                    0,
                                                    NULL,
                                                    NULL,
                                                    NULL,
                                                    G_TYPE_NONE,
                                                    1,
                                                    FSEARCH_TYPE_DATABASE_INFO);
    signals[SIGNAL_SELECTION_CHANGED] = g_signal_new("selection-changed",
                                                     G_TYPE_FROM_CLASS(klass),
                                                     G_SIGNAL_RUN_LAST,
                                                     0,
                                                     NULL,
                                                     NULL,
                                                     NULL,
                                                     G_TYPE_NONE,
                                                     2,
                                                     G_TYPE_UINT,
                                                     FSEARCH_TYPE_DATABASE_SEARCH_INFO);
    signals[SIGNAL_TOTAL_SIZE_READY] = g_signal_new("total-size-ready",
                                                     G_TYPE_FROM_CLASS(klass),
                                                     G_SIGNAL_RUN_LAST,
                                                     0,
                                                     NULL,
                                                     NULL,
                                                     NULL,
                                                     G_TYPE_NONE,
                                                     2,
                                                     G_TYPE_UINT,
                                                     FSEARCH_TYPE_DATABASE_SEARCH_INFO);
    // View id, number of files which were read and which have to be read for its results. Both are 0 when it's done.
    signals[SIGNAL_SEARCH_PROGRESS] = g_signal_new("search-progress",
                                                   G_TYPE_FROM_CLASS(klass),
                                                   G_SIGNAL_RUN_LAST,
                                                   0,
                                                   NULL,
                                                   NULL,
                                                   NULL,
                                                   G_TYPE_NONE,
                                                   3,
                                                   G_TYPE_UINT,
                                                   G_TYPE_UINT,
                                                   G_TYPE_UINT);
    // The message of the error, or NULL if everything is written
    signals[SIGNAL_EXPORT_FINISHED] = g_signal_new("export-finished",
                                                   G_TYPE_FROM_CLASS(klass),
                                                   G_SIGNAL_RUN_LAST,
                                                   0,
                                                   NULL,
                                                   NULL,
                                                   NULL,
                                                   G_TYPE_NONE,
                                                   2,
                                                   G_TYPE_UINT,
                                                   G_TYPE_STRING);
    signals[SIGNAL_ITEM_INFO_READY] = g_signal_new("item-info-ready",
                                                   G_TYPE_FROM_CLASS(klass),
                                                   G_SIGNAL_RUN_LAST,
                                                   0,
                                                   NULL,
                                                   NULL,
                                                   NULL,
                                                   G_TYPE_NONE,
                                                   3,
                                                   G_TYPE_UINT,
                                                   G_TYPE_UINT,
                                                   FSEARCH_TYPE_DATABASE_ENTRY_INFO);
    signals[SIGNAL_APPLY_STARTED] =
        g_signal_new("apply-started", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 0);
    signals[SIGNAL_APPLY_FINISHED] =
        g_signal_new("apply-finished", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 0);
}

static void
fsearch_database_init(FsearchDatabase *self) {
    g_mutex_init(&self->mutex);
    g_mutex_init(&self->scan_mutex);
    self->cancellable = g_cancellable_new();
    self->io_pool = g_thread_pool_new_full(io_thread_cb, self, (GDestroyNotify)fsearch_database_work_unref, 1, TRUE, NULL);
    self->read_pool = g_thread_pool_new(read_files_cb, self, FSEARCH_FILE_TESTS_NUM_THREADS, FALSE, NULL);
    self->read_jobs = g_hash_table_new_full(NULL, NULL, NULL, (GDestroyNotify)read_files_job_cancel_and_unref);
    self->worker_ctx = g_main_context_new();
    self->worker_loop = g_main_loop_new(self->worker_ctx, FALSE);
    self->worker_thread = g_thread_new("FsearchDatabaseWorker", database_worker_thread, self);

    self->rescan_manager = fsearch_database_rescan_manager_new(NULL,
                                                               on_index_scan_requested,
                                                               on_full_scan_requested,
                                                               self,
                                                               self->worker_ctx);
}

FsearchDatabase *
fsearch_database_new(GFile *file,
                     FsearchDatabaseIncludeManager *include_manager,
                     FsearchDatabaseExcludeManager *exclude_manager,
                     FsearchDatabaseIndexPropertyFlags index_flags) {
    return g_object_new(FSEARCH_TYPE_DATABASE,
                        "file",
                        file,
                        "include_manager",
                        include_manager,
                        "exclude_manager",
                        exclude_manager,
                        "index-flags",
                        (guint)index_flags,
                        NULL);
}

// endregion

// region Database public
void
fsearch_database_queue_work(FsearchDatabase *self, FsearchDatabaseWork *work) {
    g_return_if_fail(self);
    g_return_if_fail(work);

    // Publish scan cancellables at queue time, so cancel_scan() also reaches scans still waiting
    // in the work queue.
    const FsearchDatabaseWorkKind kind = fsearch_database_work_get_kind(work);
    if (kind == FSEARCH_DATABASE_WORK_SCAN || kind == FSEARCH_DATABASE_WORK_RESCAN
        || kind == FSEARCH_DATABASE_WORK_RESCAN_INDEX) {
        g_autoptr(GCancellable) cancellable = fsearch_database_work_get_cancellable(work);
        g_autoptr(GMutexLocker) locker = g_mutex_locker_new(&self->scan_mutex);
        g_set_object(&self->scan_cancellable, cancellable);
    }

    DatabaseWorkWrapper *wrapper = db_work_wrapper_new(self, work);

    g_autoptr(GSource) idle_source = g_idle_source_new();
    g_source_set_priority(idle_source, G_PRIORITY_DEFAULT);
    g_source_set_callback(idle_source, handle_work_in_worker_thread_cb, wrapper, (GDestroyNotify)db_work_wrapper_free);
    g_source_attach(idle_source, self->worker_ctx);
}

void
fsearch_database_cancel_scan(FsearchDatabase *self) {
    g_return_if_fail(self);

    g_autoptr(GMutexLocker) locker = g_mutex_locker_new(&self->scan_mutex);

    if (self->scan_cancellable) {
        g_cancellable_cancel(self->scan_cancellable);
    }
}

FsearchResult
fsearch_database_try_get_search_info(FsearchDatabase *self, uint32_t view_id, FsearchDatabaseSearchInfo **info_out) {
    g_return_val_if_fail(self, FSEARCH_RESULT_FAILED);
    g_return_val_if_fail(info_out, FSEARCH_RESULT_FAILED);

    g_autoptr(GMutexLocker) locker = g_mutex_locker_new(&self->mutex);
    g_assert_nonnull(locker);

    g_return_val_if_fail(self->store, FSEARCH_RESULT_FAILED);

    if (!fsearch_database_index_store_trylock(self->store)) {
        return FSEARCH_RESULT_DB_BUSY;
    }

    FsearchResult res = FSEARCH_RESULT_FAILED;
    g_autoptr(FsearchDatabaseSearchInfo) info = fsearch_database_index_store_get_search_info(self->store, view_id);
    if (!info) {
        res = FSEARCH_RESULT_DB_UNKNOWN_SEARCH_VIEW;
    }
    else {
        *info_out = g_steal_pointer(&info);
        res = FSEARCH_RESULT_SUCCESS;
    }

    fsearch_database_index_store_unlock(self->store);

    return res;
}

FsearchResult
fsearch_database_try_get_item_info(FsearchDatabase *self,
                                   uint32_t view_id,
                                   uint32_t idx,
                                   FsearchDatabaseEntryInfoFlags flags,
                                   FsearchDatabaseEntryInfo **info_out) {
    g_return_val_if_fail(self, FSEARCH_RESULT_FAILED);
    g_return_val_if_fail(info_out, FSEARCH_RESULT_FAILED);

    if (!g_mutex_trylock(&self->mutex)) {
        return FSEARCH_RESULT_DB_BUSY;
    }

    g_return_val_if_fail(self->store, FSEARCH_RESULT_FAILED);

    if (!fsearch_database_index_store_trylock(self->store)) {
        g_mutex_unlock(&self->mutex);
        return FSEARCH_RESULT_DB_BUSY;
    }

    g_autoptr(FsearchDatabaseWork) work = fsearch_database_work_new_get_item_info(view_id, idx, flags);
    FsearchResult res = database_get_entry_info_non_blocking(self, work, info_out);

    fsearch_database_index_store_unlock(self->store);
    g_mutex_unlock(&self->mutex);

    return res;
}

FsearchResult
fsearch_database_try_get_database_info(FsearchDatabase *self, FsearchDatabaseInfo **info_out) {
    g_return_val_if_fail(self, FSEARCH_RESULT_FAILED);
    g_return_val_if_fail(info_out, FSEARCH_RESULT_FAILED);

    if (!g_mutex_trylock(&self->mutex)) {
        return FSEARCH_RESULT_DB_BUSY;
    }

    g_return_val_if_fail(self->store, FSEARCH_RESULT_FAILED);

    if (!fsearch_database_index_store_trylock(self->store)) {
        g_mutex_unlock(&self->mutex);
        return FSEARCH_RESULT_DB_BUSY;
    }

    *info_out = database_get_info(self);

    fsearch_database_index_store_unlock(self->store);
    g_mutex_unlock(&self->mutex);

    return FSEARCH_RESULT_SUCCESS;
}

FsearchDatabaseIndexStore *
fsearch_database_get_store(FsearchDatabase *self) {
    g_return_val_if_fail(self, NULL);
    g_autoptr(GMutexLocker) locker = g_mutex_locker_new(&self->mutex);
    return self->store ? fsearch_database_index_store_ref(self->store) : NULL;
}

FsearchResult
fsearch_database_rescan_blocking(FsearchDatabase *self) {
    g_return_val_if_fail(self, FSEARCH_RESULT_FAILED);

    g_autoptr(GMutexLocker) locker = g_mutex_locker_new(&self->mutex);
    g_assert_nonnull(locker);
    database_rescan_sync(self, self->include_manager, self->exclude_manager, self->index_flags);

    return FSEARCH_RESULT_SUCCESS;
}

typedef struct {
    FsearchDatabaseForeachFunc func;
    gpointer user_data;
} FsearchDatabaseSelectionForeachContext;

static void
selection_foreach_cb(gpointer key, gpointer value, gpointer user_data) {
    FsearchDatabaseEntry *entry = value;
    if (G_UNLIKELY(!entry)) {
        return;
    }
    FsearchDatabaseSelectionForeachContext *ctx = user_data;
    ctx->func(entry, ctx->user_data);
}

void
fsearch_database_selection_foreach(FsearchDatabase *self,
                                   uint32_t view_id,
                                   FsearchDatabaseForeachFunc func,
                                   gpointer user_data) {
    g_return_if_fail(FSEARCH_IS_DATABASE(self));
    g_return_if_fail(func);

    g_autoptr(GMutexLocker) locker = g_mutex_locker_new(&self->mutex);
    g_assert_nonnull(locker);

    g_return_if_fail(self->store);

    g_autoptr(GMutexLocker) store_locker = fsearch_database_index_store_get_locker(self->store);
    g_assert_nonnull(store_locker);

    FsearchDatabaseSelectionForeachContext ctx = {.func = func, .user_data = user_data};

    fsearch_database_index_store_selection_foreach(self->store, view_id, selection_foreach_cb, &ctx);
}

int64_t
fsearch_database_find_result(FsearchDatabase *self, uint32_t view_id, const char *name_prefix, uint32_t start_idx) {
    g_return_val_if_fail(FSEARCH_IS_DATABASE(self), -1);

    g_autoptr(GMutexLocker) locker = g_mutex_locker_new(&self->mutex);
    g_assert_nonnull(locker);
    if (!self->store) {
        return -1;
    }
    g_autoptr(GMutexLocker) store_locker = fsearch_database_index_store_get_locker(self->store);
    g_assert_nonnull(store_locker);

    FsearchDatabaseSearchView *view = fsearch_database_index_store_get_search_view(self->store, view_id);
    if (!view) {
        return -1;
    }
    return name_prefix ? fsearch_database_search_view_find_name(view, name_prefix, start_idx)
                       : fsearch_database_search_view_find_most_opened(view);
}

// endregion