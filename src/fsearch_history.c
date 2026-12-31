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

#define G_LOG_DOMAIN "fsearch-history"

#include "fsearch_history.h"

#include <glib/gstdio.h>
#include <string.h>

struct FsearchHistory {
    GMutex mutex;
    char *path;
    uint32_t max_items;
    // text -> FsearchHistoryItem
    GHashTable *items;
};

void
fsearch_history_item_free(FsearchHistoryItem *item) {
    if (item) {
        g_free(item->text);
        g_free(item);
    }
}

static FsearchHistoryItem *
item_new(const char *text, uint32_t count, int64_t last_time) {
    FsearchHistoryItem *item = g_new0(FsearchHistoryItem, 1);
    item->text = g_strdup(text);
    item->count = count;
    item->last_time = last_time;
    return item;
}

static int
compare_items(gconstpointer a, gconstpointer b) {
    const FsearchHistoryItem *item_a = *(const FsearchHistoryItem **)a;
    const FsearchHistoryItem *item_b = *(const FsearchHistoryItem **)b;
    if (item_a->last_time != item_b->last_time) {
        return item_a->last_time > item_b->last_time ? -1 : 1;
    }
    if (item_a->count != item_b->count) {
        return item_a->count > item_b->count ? -1 : 1;
    }
    return strcmp(item_a->text, item_b->text);
}

// The items still belong to the history
static GPtrArray *
get_sorted_items(FsearchHistory *self) {
    GPtrArray *items = g_ptr_array_sized_new(g_hash_table_size(self->items));
    GHashTableIter iter;
    gpointer value = NULL;
    g_hash_table_iter_init(&iter, self->items);
    while (g_hash_table_iter_next(&iter, NULL, &value)) {
        g_ptr_array_add(items, value);
    }
    g_ptr_array_sort(items, compare_items);
    return items;
}

static void
insert(FsearchHistory *self, FsearchHistoryItem *item) {
    g_hash_table_replace(self->items, item->text, item);
}

// One line for each item: <count> <time> <text>. The text is escaped, because it can contain line breaks and doesn't
// have to be UTF-8.
static void
load(FsearchHistory *self) {
    g_autofree char *content = NULL;
    if (!g_file_get_contents(self->path, &content, NULL, NULL)) {
        return;
    }
    char *line = content;
    while (line && *line) {
        char *next = strchr(line, '\n');
        if (next) {
            *next++ = '\0';
        }
        char *end = NULL;
        const guint64 count = g_ascii_strtoull(line, &end, 10);
        if (count > 0 && *end == ' ') {
            const gint64 last_time = g_ascii_strtoll(end + 1, &end, 10);
            if (*end == ' ' && end[1] != '\0') {
                g_autofree char *text = g_strcompress(end + 1);
                insert(self, item_new(text, (uint32_t)MIN(count, G_MAXUINT32), last_time));
            }
        }
        line = next;
    }
}

static void
save(FsearchHistory *self) {
    g_autoptr(GPtrArray) items = get_sorted_items(self);
    for (uint32_t i = self->max_items; i < items->len; ++i) {
        const FsearchHistoryItem *item = g_ptr_array_index(items, i);
        g_hash_table_remove(self->items, item->text);
    }
    if (items->len > self->max_items) {
        g_ptr_array_set_size(items, (gint)self->max_items);
    }

    g_autoptr(GString) content = g_string_new(NULL);
    for (uint32_t i = 0; i < items->len; ++i) {
        const FsearchHistoryItem *item = g_ptr_array_index(items, i);
        g_autofree char *text = g_strescape(item->text, NULL);
        g_string_append_printf(content, "%u %" G_GINT64_FORMAT " %s\n", item->count, (gint64)item->last_time, text);
    }

    g_autofree char *dir = g_path_get_dirname(self->path);
    g_mkdir_with_parents(dir, 0700);
    g_autoptr(GError) error = NULL;
    // Nobody else has to know what the user is looking for
    if (!g_file_set_contents_full(self->path,
                                  content->str,
                                  (gssize)content->len,
                                  G_FILE_SET_CONTENTS_CONSISTENT,
                                  0600,
                                  &error)) {
        g_warning("Failed to save the history: %s", error->message);
    }
}

FsearchHistory *
fsearch_history_new(const char *path, uint32_t max_items) {
    g_return_val_if_fail(path, NULL);

    FsearchHistory *self = g_new0(FsearchHistory, 1);
    g_mutex_init(&self->mutex);
    self->path = g_strdup(path);
    self->max_items = max_items;
    self->items = g_hash_table_new_full(g_str_hash, g_str_equal, NULL, (GDestroyNotify)fsearch_history_item_free);
    load(self);
    return self;
}

void
fsearch_history_free(FsearchHistory *self) {
    if (!self) {
        return;
    }
    g_clear_pointer(&self->items, g_hash_table_unref);
    g_mutex_clear(&self->mutex);
    g_free(self->path);
    g_free(self);
}

void
fsearch_history_add(FsearchHistory *self, GPtrArray *texts, int64_t time) {
    g_return_if_fail(self);
    g_return_if_fail(texts);

    g_autoptr(GMutexLocker) locker = g_mutex_locker_new(&self->mutex);
    for (uint32_t i = 0; i < texts->len; ++i) {
        const char *text = g_ptr_array_index(texts, i);
        if (text[0] == '\0') {
            continue;
        }
        FsearchHistoryItem *item = g_hash_table_lookup(self->items, text);
        if (!item) {
            item = item_new(text, 0, 0);
            insert(self, item);
        }
        if (item->count < G_MAXUINT32) {
            item->count++;
        }
        item->last_time = time;
    }
    save(self);
}

void
fsearch_history_remove(FsearchHistory *self, const char *text) {
    g_return_if_fail(self);
    g_return_if_fail(text);

    g_autoptr(GMutexLocker) locker = g_mutex_locker_new(&self->mutex);
    if (g_hash_table_remove(self->items, text)) {
        save(self);
    }
}

void
fsearch_history_clear(FsearchHistory *self) {
    g_return_if_fail(self);

    g_autoptr(GMutexLocker) locker = g_mutex_locker_new(&self->mutex);
    g_hash_table_remove_all(self->items);
    if (g_remove(self->path) != 0 && g_file_test(self->path, G_FILE_TEST_EXISTS)) {
        save(self);
    }
}

GPtrArray *
fsearch_history_get_items(FsearchHistory *self) {
    g_return_val_if_fail(self, NULL);

    g_autoptr(GMutexLocker) locker = g_mutex_locker_new(&self->mutex);
    g_autoptr(GPtrArray) items = get_sorted_items(self);
    GPtrArray *copies = g_ptr_array_new_full(items->len, (GDestroyNotify)fsearch_history_item_free);
    for (uint32_t i = 0; i < items->len; ++i) {
        const FsearchHistoryItem *item = g_ptr_array_index(items, i);
        g_ptr_array_add(copies, item_new(item->text, item->count, item->last_time));
    }
    return copies;
}
