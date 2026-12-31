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

// Renames files and folders without moving them to another folder. An existing file is never replaced.

typedef enum {
    FSEARCH_RENAME_STATUS_OK,
    FSEARCH_RENAME_STATUS_UNCHANGED,
    // Everything below keeps the whole rename from being done
    FSEARCH_RENAME_STATUS_EMPTY,
    // Contains a slash, or is "." or ".."
    FSEARCH_RENAME_STATUS_INVALID,
    FSEARCH_RENAME_STATUS_TOO_LONG,
    // Another item would get the same name
    FSEARCH_RENAME_STATUS_DUPLICATE,
    // There's already something else with this name
    FSEARCH_RENAME_STATUS_EXISTS,
    // The item isn't there anymore
    FSEARCH_RENAME_STATUS_MISSING,
} FsearchRenameStatus;

typedef struct {
    char *folder;
    char *old_name;
    char *new_name;
    FsearchRenameStatus status;
    // Set by fsearch_rename_run(): NULL if it worked
    char *error;
    bool done;
} FsearchRenameItem;

typedef struct {
    // What to look for. Nothing is replaced if it's empty.
    const char *find;
    // With `regex` it can contain references to groups: \1
    const char *replace;
    bool regex;
    bool match_case;
    // Leave the extensions of files alone
    bool keep_extension;
} FsearchRenameReplaceOptions;

// An array of FsearchRenameItem. They all keep their names at first.
GPtrArray *
fsearch_rename_items_new(GPtrArray *paths);

void
fsearch_rename_item_set_new_name(FsearchRenameItem *item, const char *new_name);

// The name as valid UTF-8 without line breaks
char *
fsearch_rename_item_get_text(const char *name);

// Same as fsearch_rename_item_set_new_name(), but for text which the user edited. It's the old name if the text is still
// the one from fsearch_rename_item_get_text().
void
fsearch_rename_item_set_new_text(FsearchRenameItem *item, const char *text);

// Sets the new names of all items based on their old ones. Fails if the regular expression isn't valid.
bool
fsearch_rename_items_replace(GPtrArray *items, const FsearchRenameReplaceOptions *options, GError **error);

// Updates the status of all items. Returns the number of items to rename, or -1 if at least one of the new names can't be
// used.
int32_t
fsearch_rename_items_check(GPtrArray *items);

// Checks the items again and renames them. Items can swap their names. Returns false if something went wrong, all other
// items are still renamed then.
bool
fsearch_rename_items_run(GPtrArray *items);

G_END_DECLS
