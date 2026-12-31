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

#define G_LOG_DOMAIN "fsearch-thumbnails"

#include "fsearch_thumbnails.h"

#include "fsearch_image.h"

#include <gdk/gdk.h>
#include <gio/gio.h>
#include <stdbool.h>
#include <string.h>

#define MAX_RUNNING 3
// More than fit on a screen. The oldest ones were scrolled out of view, they're requested again if they come back.
#define MAX_WAITING 300
#define MAX_CACHE_SIZE ((size_t)96 * 1024 * 1024)

typedef struct {
    char *path;
    int64_t mtime;
    // NULL if the file doesn't have one
    cairo_surface_t *surface;
    size_t size;
    // In `used`
    GList *link;
} Thumbnail;

typedef struct {
    // NULL if it was cancelled
    FsearchThumbnails *owner;
    char *path;
    int64_t mtime;
    int size;
    int scale_factor;
    GCancellable *cancellable;
} Request;

struct FsearchThumbnails {
    // path -> Thumbnail
    GHashTable *thumbnails;
    // The ones which were used last are at the front
    GQueue used;
    size_t cache_size;
    int size;
    int scale_factor;

    // The newest request is at the front and gets loaded first
    GQueue waiting;
    // path -> Request, the ones which are waiting and the running ones
    GHashTable *requests;
    // Request, including the cancelled ones
    uint32_t num_running;

    // Shared with the running tasks, they can outlive the rest
    FsearchThumbnailsReadyFunc ready_func;
    gpointer user_data;
    bool is_freed;
};

static void
thumbnail_free(Thumbnail *thumbnail) {
    g_clear_pointer(&thumbnail->path, g_free);
    g_clear_pointer(&thumbnail->surface, cairo_surface_destroy);
    g_free(thumbnail);
}

static void
request_free(Request *request) {
    g_clear_pointer(&request->path, g_free);
    g_clear_object(&request->cancellable);
    g_free(request);
}

static void
remove_thumbnail(FsearchThumbnails *self, Thumbnail *thumbnail) {
    self->cache_size -= thumbnail->size;
    g_queue_delete_link(&self->used, thumbnail->link);
    // Frees it
    g_hash_table_remove(self->thumbnails, thumbnail->path);
}

static void
add_thumbnail(FsearchThumbnails *self, const Request *request, cairo_surface_t *surface) {
    Thumbnail *previous = g_hash_table_lookup(self->thumbnails, request->path);
    if (previous) {
        remove_thumbnail(self, previous);
    }
    Thumbnail *thumbnail = g_new0(Thumbnail, 1);
    thumbnail->path = g_strdup(request->path);
    thumbnail->mtime = request->mtime;
    thumbnail->surface = surface;
    thumbnail->size = sizeof(Thumbnail) + strlen(request->path);
    if (surface) {
        thumbnail->size += (size_t)cairo_image_surface_get_stride(surface) * cairo_image_surface_get_height(surface);
    }
    g_queue_push_head(&self->used, thumbnail);
    thumbnail->link = self->used.head;
    self->cache_size += thumbnail->size;
    g_hash_table_insert(self->thumbnails, thumbnail->path, thumbnail);

    while (self->cache_size > MAX_CACHE_SIZE && self->used.tail != thumbnail->link) {
        remove_thumbnail(self, self->used.tail->data);
    }
}

static void
load_thumbnail(GTask *task, gpointer source, gpointer task_data, GCancellable *cancellable) {
    const Request *request = task_data;
    g_autoptr(GdkPixbuf) pixbuf =
        fsearch_image_load_thumbnail(request->path, request->size * request->scale_factor, cancellable);
    cairo_surface_t *surface = pixbuf ? gdk_cairo_surface_create_from_pixbuf(pixbuf, request->scale_factor, NULL) : NULL;
    g_task_return_pointer(task, surface, (GDestroyNotify)cairo_surface_destroy);
}

static void
start_requests(FsearchThumbnails *self);

static void
on_thumbnail_loaded(GObject *source, GAsyncResult *result, gpointer user_data) {
    FsearchThumbnails *self = user_data;
    Request *request = g_task_get_task_data(G_TASK(result));
    g_autoptr(GError) error = NULL;
    cairo_surface_t *surface = g_task_propagate_pointer(G_TASK(result), &error);

    self->num_running--;
    if (request->owner && !error) {
        add_thumbnail(self, request, g_steal_pointer(&surface));
        g_hash_table_remove(self->requests, request->path);
        self->ready_func(self->user_data);
    }
    g_clear_pointer(&surface, cairo_surface_destroy);

    if (!self->is_freed) {
        start_requests(self);
    }
    else if (self->num_running == 0) {
        g_free(self);
    }
}

static void
start_requests(FsearchThumbnails *self) {
    while (self->num_running < MAX_RUNNING && !g_queue_is_empty(&self->waiting)) {
        Request *request = g_queue_pop_head(&self->waiting);
        self->num_running++;
        g_autoptr(GTask) task = g_task_new(NULL, request->cancellable, on_thumbnail_loaded, self);
        g_task_set_task_data(task, request, (GDestroyNotify)request_free);
        g_task_run_in_thread(task, load_thumbnail);
    }
}

static void
cancel_requests(FsearchThumbnails *self) {
    GHashTableIter iter;
    gpointer value = NULL;
    g_hash_table_iter_init(&iter, self->requests);
    while (g_hash_table_iter_next(&iter, NULL, &value)) {
        Request *request = value;
        request->owner = NULL;
        g_cancellable_cancel(request->cancellable);
    }
    g_hash_table_remove_all(self->requests);
    g_queue_clear_full(&self->waiting, (GDestroyNotify)request_free);
}

static void
clear_cache(FsearchThumbnails *self) {
    g_hash_table_remove_all(self->thumbnails);
    g_queue_clear(&self->used);
    self->cache_size = 0;
}

static void
queue_request(FsearchThumbnails *self, const char *path, int64_t mtime) {
    if (g_hash_table_contains(self->requests, path)) {
        return;
    }
    Request *request = g_new0(Request, 1);
    request->owner = self;
    request->path = g_strdup(path);
    request->mtime = mtime;
    request->size = self->size;
    request->scale_factor = self->scale_factor;
    request->cancellable = g_cancellable_new();
    g_hash_table_insert(self->requests, request->path, request);
    g_queue_push_head(&self->waiting, request);

    if (g_queue_get_length(&self->waiting) > MAX_WAITING) {
        Request *oldest = g_queue_pop_tail(&self->waiting);
        g_hash_table_remove(self->requests, oldest->path);
        request_free(oldest);
    }
    start_requests(self);
}

cairo_surface_t *
fsearch_thumbnails_get(FsearchThumbnails *self, const char *path, int64_t mtime, int size, int scale_factor) {
    g_return_val_if_fail(self, NULL);
    g_return_val_if_fail(path, NULL);

    if (size != self->size || scale_factor != self->scale_factor) {
        cancel_requests(self);
        clear_cache(self);
        self->size = size;
        self->scale_factor = scale_factor;
    }

    Thumbnail *thumbnail = g_hash_table_lookup(self->thumbnails, path);
    if (!thumbnail || thumbnail->mtime != mtime) {
        // The old image is shown until the new one is ready
        queue_request(self, path, mtime);
    }
    if (!thumbnail) {
        return NULL;
    }
    g_queue_unlink(&self->used, thumbnail->link);
    g_queue_push_head_link(&self->used, thumbnail->link);
    return thumbnail->surface;
}

FsearchThumbnails *
fsearch_thumbnails_new(FsearchThumbnailsReadyFunc ready_func, gpointer user_data) {
    FsearchThumbnails *self = g_new0(FsearchThumbnails, 1);
    self->ready_func = ready_func;
    self->user_data = user_data;
    self->thumbnails = g_hash_table_new_full(g_str_hash, g_str_equal, NULL, (GDestroyNotify)thumbnail_free);
    self->requests = g_hash_table_new(g_str_hash, g_str_equal);
    g_queue_init(&self->used);
    g_queue_init(&self->waiting);
    return self;
}

void
fsearch_thumbnails_free(FsearchThumbnails *self) {
    if (!self) {
        return;
    }
    cancel_requests(self);
    clear_cache(self);
    g_clear_pointer(&self->thumbnails, g_hash_table_unref);
    g_clear_pointer(&self->requests, g_hash_table_unref);
    if (self->num_running > 0) {
        // The last task does the rest
        self->is_freed = true;
        return;
    }
    g_free(self);
}
