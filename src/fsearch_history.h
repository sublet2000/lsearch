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

#pragma once

#include <glib.h>
#include <stdbool.h>
#include <stdint.h>

G_BEGIN_DECLS

// Remembers how often and when something was used, e.g. a search or a file. It can be used by several threads.

typedef struct {
    char *text;
    uint32_t count;
    // Seconds since 1970
    int64_t last_time;
} FsearchHistoryItem;

void
fsearch_history_item_free(FsearchHistoryItem *item);

typedef struct FsearchHistory FsearchHistory;

// Reads the history from a file. It's fine if it doesn't exist yet. Every change is saved right away. The items which
// haven't been used for the longest time are dropped if there are more than `max_items`.
FsearchHistory *
fsearch_history_new(const char *path, uint32_t max_items);

void
fsearch_history_free(FsearchHistory *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(FsearchHistory, fsearch_history_free)

// `texts`: array of char *, any bytes are fine
void
fsearch_history_add(FsearchHistory *self, GPtrArray *texts, int64_t time);

void
fsearch_history_remove(FsearchHistory *self, const char *text);

void
fsearch_history_clear(FsearchHistory *self);

// Copies of all items (FsearchHistoryItem *), the latest ones first
GPtrArray *
fsearch_history_get_items(FsearchHistory *self);

G_END_DECLS
