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

#define G_LOG_DOMAIN "fsearch-rename"

#include "fsearch_rename.h"

#include <errno.h>
#include <fcntl.h>
#include <gio/gio.h>
#include <glib/gi18n.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

// Stands for a line break in a name
#define LINE_BREAK_SYMBOL "␤"

static void
rename_item_free(FsearchRenameItem *item) {
    g_clear_pointer(&item->folder, g_free);
    g_clear_pointer(&item->old_name, g_free);
    g_clear_pointer(&item->new_name, g_free);
    g_clear_pointer(&item->error, g_free);
    g_free(item);
}

GPtrArray *
fsearch_rename_items_new(GPtrArray *paths) {
    GPtrArray *items = g_ptr_array_new_full(paths->len, (GDestroyNotify)rename_item_free);
    for (uint32_t i = 0; i < paths->len; ++i) {
        const char *path = g_ptr_array_index(paths, i);
        FsearchRenameItem *item = g_new0(FsearchRenameItem, 1);
        item->folder = g_path_get_dirname(path);
        item->old_name = g_path_get_basename(path);
        item->new_name = g_strdup(item->old_name);
        item->status = FSEARCH_RENAME_STATUS_UNCHANGED;
        g_ptr_array_add(items, item);
    }
    return items;
}

void
fsearch_rename_item_set_new_name(FsearchRenameItem *item, const char *new_name) {
    char *copy = g_strdup(new_name);
    g_free(item->new_name);
    item->new_name = copy;
}

static char *
replace_all(const char *text, const char *find, const char *replace) {
    g_auto(GStrv) parts = g_strsplit(text, find, -1);
    return g_strjoinv(replace, parts);
}

char *
fsearch_rename_item_get_text(const char *name) {
    g_autofree char *valid = g_filename_display_name(name);
    return replace_all(valid, "\n", LINE_BREAK_SYMBOL);
}

void
fsearch_rename_item_set_new_text(FsearchRenameItem *item, const char *text) {
    g_autofree char *old_text = fsearch_rename_item_get_text(item->old_name);
    if (strcmp(old_text, text) == 0) {
        fsearch_rename_item_set_new_name(item, item->old_name);
    }
    else if (strchr(item->old_name, '\n')) {
        g_autofree char *name = replace_all(text, LINE_BREAK_SYMBOL, "\n");
        fsearch_rename_item_set_new_name(item, name);
    }
    else {
        fsearch_rename_item_set_new_name(item, text);
    }
}

static char *
get_item_path(const FsearchRenameItem *item, const char *name) {
    return g_build_filename(item->folder, name, NULL);
}

// Where the extension with its dot starts, or the end of the name if there's none
static size_t
get_extension_start(const char *name) {
    const char *dot = strrchr(name, '.');
    return dot && dot != name ? (size_t)(dot - name) : strlen(name);
}

bool
fsearch_rename_items_replace(GPtrArray *items, const FsearchRenameReplaceOptions *options, GError **error) {
    if (!options->find || options->find[0] == '\0') {
        for (uint32_t i = 0; i < items->len; ++i) {
            FsearchRenameItem *item = g_ptr_array_index(items, i);
            fsearch_rename_item_set_new_name(item, item->old_name);
        }
        return true;
    }

    g_autofree char *pattern = options->regex ? g_strdup(options->find) : g_regex_escape_string(options->find, -1);
    g_autoptr(GRegex) regex =
        g_regex_new(pattern, G_REGEX_OPTIMIZE | (options->match_case ? 0 : G_REGEX_CASELESS), 0, error);
    if (!regex || (options->regex && !g_regex_check_replacement(options->replace, NULL, error))) {
        return false;
    }

    for (uint32_t i = 0; i < items->len; ++i) {
        FsearchRenameItem *item = g_ptr_array_index(items, i);
        g_autofree char *text = fsearch_rename_item_get_text(item->old_name);

        size_t length = strlen(text);
        if (options->keep_extension) {
            g_autofree char *path = get_item_path(item, item->old_name);
            struct stat info = {};
            // The dots in the name of a folder don't mean anything
            if (lstat(path, &info) != 0 || !S_ISDIR(info.st_mode)) {
                length = get_extension_start(text);
            }
        }

        g_autofree char *stem = g_strndup(text, length);
        g_autofree char *new_stem = options->regex
                                      ? g_regex_replace(regex, stem, -1, 0, options->replace, 0, error)
                                      : g_regex_replace_literal(regex, stem, -1, 0, options->replace, 0, error);
        if (!new_stem) {
            return false;
        }
        g_autofree char *new_text = g_strconcat(new_stem, text + length, NULL);
        fsearch_rename_item_set_new_text(item, new_text);
    }
    return true;
}

static FsearchRenameStatus
check_name(const FsearchRenameItem *item) {
    const char *name = item->new_name;
    if (strcmp(item->old_name, name) == 0) {
        return FSEARCH_RENAME_STATUS_UNCHANGED;
    }
    if (name[0] == '\0') {
        return FSEARCH_RENAME_STATUS_EMPTY;
    }
    if (strchr(name, '/') || strcmp(name, ".") == 0 || strcmp(name, "..") == 0) {
        return FSEARCH_RENAME_STATUS_INVALID;
    }
    if (strlen(name) > NAME_MAX) {
        return FSEARCH_RENAME_STATUS_TOO_LONG;
    }
    return FSEARCH_RENAME_STATUS_OK;
}

// On file systems which ignore case, "a" is there as well if there's an "A". That's not another file which could get
// replaced. Two hard links to the same file look the same, but they have a link count of at least two.
static bool
is_same_entry(const struct stat *a, const struct stat *b) {
    return a->st_dev == b->st_dev && a->st_ino == b->st_ino && (S_ISDIR(a->st_mode) || a->st_nlink == 1);
}

int32_t
fsearch_rename_items_check(GPtrArray *items) {
    // All paths which will be used afterwards
    g_autoptr(GHashTable) new_paths = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
    // All paths which won't be used by their current owners anymore
    g_autoptr(GHashTable) old_paths = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
    for (uint32_t i = 0; i < items->len; ++i) {
        FsearchRenameItem *item = g_ptr_array_index(items, i);
        item->status = check_name(item);
        if (item->status == FSEARCH_RENAME_STATUS_OK) {
            g_hash_table_add(old_paths, get_item_path(item, item->old_name));
        }
        if (item->status == FSEARCH_RENAME_STATUS_OK || item->status == FSEARCH_RENAME_STATUS_UNCHANGED) {
            char *new_path = get_item_path(item, item->new_name);
            FsearchRenameItem *other = g_hash_table_lookup(new_paths, new_path);
            if (other) {
                item->status = FSEARCH_RENAME_STATUS_DUPLICATE;
                other->status = FSEARCH_RENAME_STATUS_DUPLICATE;
            }
            g_hash_table_insert(new_paths, new_path, item);
        }
    }

    int32_t num_ok = 0;
    bool has_problem = false;
    for (uint32_t i = 0; i < items->len; ++i) {
        FsearchRenameItem *item = g_ptr_array_index(items, i);
        if (item->status == FSEARCH_RENAME_STATUS_OK) {
            g_autofree char *old_path = get_item_path(item, item->old_name);
            g_autofree char *new_path = get_item_path(item, item->new_name);
            struct stat old_info = {};
            struct stat new_info = {};
            if (lstat(old_path, &old_info) != 0) {
                item->status = FSEARCH_RENAME_STATUS_MISSING;
            }
            else if (!g_hash_table_contains(old_paths, new_path) && lstat(new_path, &new_info) == 0
                     && !is_same_entry(&old_info, &new_info)) {
                item->status = FSEARCH_RENAME_STATUS_EXISTS;
            }
        }
        num_ok += item->status == FSEARCH_RENAME_STATUS_OK;
        has_problem |= item->status != FSEARCH_RENAME_STATUS_OK && item->status != FSEARCH_RENAME_STATUS_UNCHANGED;
    }
    return has_problem ? -1 : num_ok;
}

// Returns 0 or the error number
static int
rename_without_replacing(const char *old_path, const char *new_path) {
    if (renameat2(AT_FDCWD, old_path, AT_FDCWD, new_path, RENAME_NOREPLACE) == 0) {
        return 0;
    }
    const int error = errno;
    if (error != EEXIST && error != EINVAL && error != ENOSYS) {
        return error;
    }

    // Either there's something with the new name, or the file system can't guarantee that nothing is replaced (e.g. some
    // network file systems). For the latter the time between the check and the rename is as short as it can get.
    struct stat old_info = {};
    struct stat new_info = {};
    if (lstat(old_path, &old_info) != 0) {
        return errno;
    }
    if (lstat(new_path, &new_info) == 0) {
        if (!is_same_entry(&old_info, &new_info)) {
            return EEXIST;
        }
    }
    else if (errno != ENOENT) {
        return errno;
    }
    else if (error == EEXIST) {
        // It was there a moment ago
        return EEXIST;
    }
    return rename(old_path, new_path) == 0 ? 0 : errno;
}

static uint32_t
get_depth(const char *path) {
    uint32_t depth = 0;
    for (const char *c = path; *c != '\0'; ++c) {
        depth += *c == '/';
    }
    return depth;
}

// Deepest folders first, so that the paths of all items stay valid until it's their turn
static int
compare_items(gconstpointer a, gconstpointer b) {
    const FsearchRenameItem *item_a = *(const FsearchRenameItem **)a;
    const FsearchRenameItem *item_b = *(const FsearchRenameItem **)b;
    const uint32_t depth_a = get_depth(item_a->folder);
    const uint32_t depth_b = get_depth(item_b->folder);
    if (depth_a != depth_b) {
        return depth_a > depth_b ? -1 : 1;
    }
    return strcmp(item_a->folder, item_b->folder);
}

// An item which still has to be renamed. `path` is where it is right now.
typedef struct {
    FsearchRenameItem *item;
    char *path;
    char *new_path;
} PendingItem;

static void
pending_item_free(PendingItem *pending) {
    g_free(pending->path);
    g_free(pending->new_path);
    g_free(pending);
}

static void
finish_item(GHashTable *pending_by_path, PendingItem *pending) {
    const int error = rename_without_replacing(pending->path, pending->new_path);
    pending->item->done = error == 0;
    if (error != 0) {
        pending->item->error = g_strdup(g_strerror(error));

        g_autofree char *old_path = get_item_path(pending->item, pending->item->old_name);
        if (strcmp(old_path, pending->path) != 0 && rename_without_replacing(pending->path, old_path) != 0) {
            // It has a temporary name and its old one is taken
            g_autofree char *name = g_filename_display_basename(pending->path);
            g_autofree char *message = g_steal_pointer(&pending->item->error);
            pending->item->error = g_strdup_printf(_("%s. It's called \"%s\" now."), message, name);
        }
    }
    g_hash_table_remove(pending_by_path, pending->path);
}

// Moves an item out of the way, because it's part of a circle like a -> b, b -> a
static bool
use_temporary_name(GHashTable *pending_by_path, PendingItem *pending) {
    for (uint32_t i = 0; i < 100; ++i) {
        g_autofree char *temp_path =
            g_strdup_printf("%s/.lsearch-rename-%08x", pending->item->folder, g_random_int());
        const int error = rename_without_replacing(pending->path, temp_path);
        if (error == 0) {
            g_hash_table_steal(pending_by_path, pending->path);
            g_free(pending->path);
            pending->path = g_steal_pointer(&temp_path);
            g_hash_table_insert(pending_by_path, pending->path, pending);
            return true;
        }
        if (error != EEXIST) {
            pending->item->error = g_strdup(g_strerror(error));
            g_hash_table_remove(pending_by_path, pending->path);
            return false;
        }
    }
    pending->item->error = g_strdup(g_strerror(EEXIST));
    g_hash_table_remove(pending_by_path, pending->path);
    return false;
}

// Follows the items which are in the way of each other, and renames the last one first
static void
rename_chain(GHashTable *pending_by_path, PendingItem *first) {
    g_autoptr(GPtrArray) chain = g_ptr_array_new();
    PendingItem *next = first;
    while (next) {
        g_ptr_array_add(chain, next);
        next = g_hash_table_lookup(pending_by_path, next->new_path);
        if (next == first) {
            // They all wait for each other. If it can't be moved out of the way, the others can't get their names either.
            if (!use_temporary_name(pending_by_path, first)) {
                g_ptr_array_remove_index(chain, 0);
            }
            break;
        }
    }
    for (uint32_t i = chain->len; i > 0; --i) {
        finish_item(pending_by_path, g_ptr_array_index(chain, i - 1));
    }
}

bool
fsearch_rename_items_run(GPtrArray *items) {
    for (uint32_t i = 0; i < items->len; ++i) {
        FsearchRenameItem *item = g_ptr_array_index(items, i);
        item->done = false;
        g_clear_pointer(&item->error, g_free);
    }
    if (fsearch_rename_items_check(items) < 0) {
        return false;
    }

    g_autoptr(GPtrArray) sorted = g_ptr_array_new();
    for (uint32_t i = 0; i < items->len; ++i) {
        FsearchRenameItem *item = g_ptr_array_index(items, i);
        if (item->status == FSEARCH_RENAME_STATUS_OK) {
            g_ptr_array_add(sorted, item);
        }
    }
    g_ptr_array_sort(sorted, compare_items);

    bool success = true;
    for (uint32_t start = 0; start < sorted->len;) {
        // One folder after another, only items in the same folder can be in the way of each other
        const char *folder = ((FsearchRenameItem *)g_ptr_array_index(sorted, start))->folder;
        g_autoptr(GHashTable) pending_by_path =
            g_hash_table_new_full(g_str_hash, g_str_equal, NULL, (GDestroyNotify)pending_item_free);
        uint32_t end = start;
        for (; end < sorted->len; ++end) {
            FsearchRenameItem *item = g_ptr_array_index(sorted, end);
            if (strcmp(item->folder, folder) != 0) {
                break;
            }
            PendingItem *pending = g_new0(PendingItem, 1);
            pending->item = item;
            pending->path = get_item_path(item, item->old_name);
            pending->new_path = get_item_path(item, item->new_name);
            g_hash_table_insert(pending_by_path, pending->path, pending);
        }
        for (uint32_t i = start; i < end; ++i) {
            const FsearchRenameItem *item = g_ptr_array_index(sorted, i);
            g_autofree char *path = get_item_path(item, item->old_name);
            PendingItem *pending = g_hash_table_lookup(pending_by_path, path);
            if (pending && pending->item == item) {
                rename_chain(pending_by_path, pending);
            }
        }
        start = end;
    }
    for (uint32_t i = 0; i < sorted->len; ++i) {
        const FsearchRenameItem *item = g_ptr_array_index(sorted, i);
        success &= item->done;
    }
    return success;
}
