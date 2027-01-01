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

// Keyboard shortcuts, and commands of the user for the selected files. Shortcuts are written like in GTK, e.g.
// "<Control>s".

typedef struct {
    // Used in the file
    const char *id;
    // With its parameter, see g_action_parse_detailed_name()
    const char *action;
    // Not translated yet
    const char *title;
    const char *default_accel;
    // More of them, separated by spaces. They belong to the default one, so they are gone when the user changes it.
    const char *other_accels;
    // Only works while the results have the focus, because the key does something else in the search entry
    bool results_only;
} FsearchShortcut;

typedef struct {
    char *name;
    // See fsearch_command_build()
    char *command;
    // Never NULL, but might be empty
    char *accel;
} FsearchCommand;

FsearchCommand *
fsearch_command_new(const char *name, const char *command, const char *accel);

void
fsearch_command_free(FsearchCommand *command);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(FsearchCommand, fsearch_command_free)

// The programs to start with their arguments (GStrv). `paths`: array of char *, the full paths of the files.
//
// The command is split like in a shell, but isn't run by one. Then these are replaced:
// {file}    full path of a file
// {folder}  the folder it's in
// {name}    its name
// {files}   the full paths of all files, each one as its own argument
//
// With one of the first three the command is run for every file, otherwise once for all of them. {files} is added to the
// end of a command without any of them.
GPtrArray *
fsearch_command_build(const char *command, GPtrArray *paths, GError **error);

// Two of them can be written differently, e.g. <Primary> is the same as <Control>
bool
fsearch_shortcuts_is_same_accel(const char *a, const char *b);

const FsearchShortcut *
fsearch_shortcuts_get_all(uint32_t *num_shortcuts);

typedef struct {
    // const FsearchShortcut -> char *, only those which differ from the default
    GHashTable *accels;
    // FsearchCommand
    GPtrArray *commands;
} FsearchShortcuts;

FsearchShortcuts *
fsearch_shortcuts_new(void);

// It's fine if the file doesn't exist
FsearchShortcuts *
fsearch_shortcuts_load(const char *path);

bool
fsearch_shortcuts_save(FsearchShortcuts *self, const char *path, GError **error);

FsearchShortcuts *
fsearch_shortcuts_copy(FsearchShortcuts *self);

void
fsearch_shortcuts_free(FsearchShortcuts *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(FsearchShortcuts, fsearch_shortcuts_free)

// Empty if there's none
const char *
fsearch_shortcuts_get_accel(FsearchShortcuts *self, const FsearchShortcut *shortcut);

// NULL for the default
// All keys which work at the moment, without those the user needs for something else
GStrv
fsearch_shortcuts_get_all_accels(FsearchShortcuts *self, const FsearchShortcut *shortcut);

void
fsearch_shortcuts_set_accel(FsearchShortcuts *self, const FsearchShortcut *shortcut, const char *accel);

G_END_DECLS
