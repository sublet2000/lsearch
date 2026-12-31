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

#define G_LOG_DOMAIN "fsearch-duplicates"

#include "fsearch_duplicates.h"

#include "fsearch_array.h"
#include "fsearch_database_entry.h"

#include <stdint.h>
#include <string.h>

// Entries are compared by a hash of their properties. With 64 bit it's safe to assume that different properties have
// different ones. An open addressing hash table is a lot faster and smaller than a GHashTable here.
typedef struct {
    uint64_t *hashes;
    // Whether the hash at the same position was added more than once
    bool *has_duplicate;
    size_t mask;
} HashSet;

static uint64_t
add_to_hash(uint64_t hash, const void *data, size_t len) {
    // FNV-1a
    for (const uint8_t *c = data; len > 0; ++c, --len) {
        hash = (hash ^ *c) * 0x100000001b3;
    }
    return hash;
}

static uint64_t
add_name_to_hash(uint64_t hash, FsearchDatabaseEntry *entry, FsearchDuplicateFlags flags) {
    const char *name = db_entry_get_name_raw(entry);
    size_t len = strlen(name);
    if (flags & FSEARCH_DUPLICATE_NAME_PART) {
        const char *extension = db_entry_get_extension(entry);
        if (extension && *extension) {
            len -= strlen(extension) + 1;
        }
    }
    if (flags & FSEARCH_DUPLICATE_MATCH_CASE) {
        return add_to_hash(hash, name, len);
    }
    const uint64_t start = hash;
    for (size_t i = 0; i < len; ++i) {
        if ((uint8_t)name[i] >= 0x80) {
            // This is a lot slower, but rarely needed
            g_autofree char *folded = g_utf8_casefold(name, (gssize)len);
            g_autofree char *valid = folded ? NULL : g_utf8_make_valid(name, (gssize)len);
            const char *text = folded ? folded : valid;
            return add_to_hash(start, text, strlen(text));
        }
        const char c = g_ascii_tolower(name[i]);
        hash = add_to_hash(hash, &c, 1);
    }
    return hash;
}

// Returns 0 if a property isn't known, these entries have no duplicates
static uint64_t
get_hash(FsearchDatabaseEntry *entry, FsearchDuplicateFlags flags) {
    uint64_t hash = 0xcbf29ce484222325;
    if (flags & (FSEARCH_DUPLICATE_NAME | FSEARCH_DUPLICATE_NAME_PART)) {
        hash = add_name_to_hash(hash, entry, flags);
    }
    if (flags & FSEARCH_DUPLICATE_SIZE) {
        const int64_t size = db_entry_get_size(entry);
        hash = add_to_hash(hash, &size, sizeof(size));
    }
    if (flags & FSEARCH_DUPLICATE_DATE_MODIFIED) {
        const int64_t time = db_entry_get_mtime(entry);
        hash = add_to_hash(hash, &time, sizeof(time));
    }
    if (flags & FSEARCH_DUPLICATE_DATE_CREATED) {
        int64_t time = 0;
        if (!db_entry_get_number(entry, DATABASE_INDEX_PROPERTY_CREATION_TIME, &time) || time == 0) {
            return 0;
        }
        hash = add_to_hash(hash, &time, sizeof(time));
    }
    return MAX(hash, 1);
}

// The position of the hash, or a free one if it wasn't added yet
static size_t
find_position(const HashSet *set, uint64_t hash) {
    // The lowest bits of the hash alone are not that random
    size_t pos = (hash ^ hash >> 32) & set->mask;
    while (set->hashes[pos] && set->hashes[pos] != hash) {
        pos = (pos + 1) & set->mask;
    }
    return pos;
}

FsearchDatabaseChunkedArray *
fsearch_duplicates_find(FsearchDatabaseChunkedArray *entries,
                        FsearchDuplicateFlags flags,
                        bool unique,
                        FsearchDatabaseSortOrderChain chain,
                        FsearchDatabaseEntryType entry_type) {
    g_return_val_if_fail(entries, NULL);

    const uint32_t num_entries = fsearch_database_chunked_array_get_num_entries(entries);
    size_t num_positions = 16;
    while (num_positions < (size_t)num_entries * 2) {
        num_positions *= 2;
    }
    g_autofree uint64_t *set_hashes = g_new0(uint64_t, num_positions);
    g_autofree bool *set_has_duplicate = g_new0(bool, num_positions);
    const HashSet set = {.hashes = set_hashes, .has_duplicate = set_has_duplicate, .mask = num_positions - 1};

    g_autofree uint64_t *entry_hashes = g_new(uint64_t, MAX(num_entries, 1));
    g_autoptr(DynamicArray) joined = fsearch_database_chunked_array_get_joined(entries);
    for (uint32_t i = 0; i < num_entries; ++i) {
        entry_hashes[i] = get_hash(darray_get_item(joined, i), flags);
        if (entry_hashes[i]) {
            const size_t pos = find_position(&set, entry_hashes[i]);
            set.has_duplicate[pos] = set.hashes[pos] != 0;
            set.hashes[pos] = entry_hashes[i];
        }
    }

    g_autoptr(DynamicArray) found = darray_new(128);
    for (uint32_t i = 0; i < num_entries; ++i) {
        const bool has_duplicate = entry_hashes[i] && set.has_duplicate[find_position(&set, entry_hashes[i])];
        if (has_duplicate != unique) {
            darray_add_item(found, darray_get_item(joined, i));
        }
    }
    g_autoptr(DynamicArray) arrays = darray_new_full(1, (GDestroyNotify)darray_unref);
    darray_add_item(arrays, g_steal_pointer(&found));
    return fsearch_database_chunked_array_new_from_arrays(arrays, chain, entry_type);
}
