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

#include "fsearch_run_history.h"

#include "fsearch_history.h"

#include <string.h>

#define MAX_ITEMS 10000

static FsearchHistory *history = NULL;

// path -> FsearchHistoryItem
static GHashTable *applied_items = NULL;
// The names of all these paths. Most entries can be ruled out with them, without having to build their path.
static GHashTable *applied_names = NULL;

void
fsearch_run_history_init(const char *path) {
    g_return_if_fail(!history);
    history = fsearch_history_new(path, MAX_ITEMS);
    fsearch_run_history_apply();
}

void
fsearch_run_history_free(void) {
    g_clear_pointer(&applied_names, g_hash_table_unref);
    g_clear_pointer(&applied_items, g_hash_table_unref);
    g_clear_pointer(&history, fsearch_history_free);
}

void
fsearch_run_history_add(GPtrArray *paths, int64_t time) {
    g_return_if_fail(history);
    fsearch_history_add(history, paths, time);
}

void
fsearch_run_history_clear(void) {
    g_return_if_fail(history);
    fsearch_history_clear(history);
}

void
fsearch_run_history_apply(void) {
    if (!history) {
        return;
    }
    g_clear_pointer(&applied_names, g_hash_table_unref);
    g_clear_pointer(&applied_items, g_hash_table_unref);
    applied_items = g_hash_table_new_full(g_str_hash, g_str_equal, NULL, (GDestroyNotify)fsearch_history_item_free);
    applied_names = g_hash_table_new(g_str_hash, g_str_equal);

    g_autoptr(GPtrArray) items = fsearch_history_get_items(history);
    g_ptr_array_set_free_func(items, NULL);
    for (uint32_t i = 0; i < items->len; ++i) {
        FsearchHistoryItem *item = g_ptr_array_index(items, i);
        const char *separator = strrchr(item->text, G_DIR_SEPARATOR);
        g_hash_table_add(applied_names, separator ? (gpointer)(separator + 1) : item->text);
        g_hash_table_insert(applied_items, item->text, item);
    }
}

bool
fsearch_run_history_is_empty(void) {
    return !applied_items || g_hash_table_size(applied_items) == 0;
}

void
fsearch_run_history_get(FsearchDatabaseEntry *entry, uint32_t *count, int64_t *last_time) {
    *count = 0;
    *last_time = 0;
    if (fsearch_run_history_is_empty()) {
        return;
    }
    // The name of an indexed root is its path
    const bool is_root = !db_entry_get_parent(entry);
    if (!is_root && !g_hash_table_contains(applied_names, db_entry_get_name_raw(entry))) {
        return;
    }
    g_autoptr(GString) path = db_entry_get_path_full(entry);
    const FsearchHistoryItem *item = path ? g_hash_table_lookup(applied_items, path->str) : NULL;
    if (item) {
        *count = item->count;
        *last_time = item->last_time;
    }
}
