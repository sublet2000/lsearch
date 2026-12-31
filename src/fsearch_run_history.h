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

#include "fsearch_database_entry.h"

#include <glib.h>
#include <stdbool.h>
#include <stdint.h>

G_BEGIN_DECLS

// How often and when files and folders have been opened. There's one history for the whole program.
//
// It isn't part of the index, but its values can be used like the properties of an entry: see
// DATABASE_INDEX_PROPERTY_RUN_COUNT and DATABASE_INDEX_PROPERTY_LAST_RUN_TIME. Entries can be sorted by them, so they must
// not change behind the back of the database. That's why it only sees what fsearch_run_history_apply() has taken over.

void
fsearch_run_history_init(const char *path);

void
fsearch_run_history_free(void);

// `paths`: array of char *
void
fsearch_run_history_add(GPtrArray *paths, int64_t time);

void
fsearch_run_history_clear(void);

// Must not be called while something else uses the functions below, i.e. the index store has to be locked. Everything
// which depends on the values must be searched and sorted again afterwards.
void
fsearch_run_history_apply(void);

bool
fsearch_run_history_is_empty(void);

// 0 if the entry has never been opened
void
fsearch_run_history_get(FsearchDatabaseEntry *entry, uint32_t *count, int64_t *last_time);

G_END_DECLS
