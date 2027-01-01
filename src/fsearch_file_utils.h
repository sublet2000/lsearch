/*
   FSearch - A fast file search utility
   Copyright © 2026 Christian Boxdörfer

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

#include <gio/gio.h>
#include <stdbool.h>

typedef void
(*FsearchFileUtilsOpenCallback)(gboolean result, const char *error_message, gpointer user_data);

void
fsearch_file_utils_init_data_dir_path(char *path, size_t len);

gchar *
fsearch_file_utils_get_app_user_state_dir(void);

bool
fsearch_file_utils_create_dir(const char *path);

bool
fsearch_file_utils_trash(const char *path, GString *error_messages);

bool
fsearch_file_utils_remove(const char *path, GString *error_messages);

void
fsearch_file_utils_open_path_list(GList *paths,
                                  bool launch_desktop_files,
                                  GAppLaunchContext *app_launch_context,
                                  FsearchFileUtilsOpenCallback callback,
                                  gpointer callback_data);

// Inside a Flatpak or Snap sandbox the installed applications are neither visible nor can they be started directly
bool
fsearch_file_utils_is_sandboxed(void);

// Starts a program without waiting for it. From inside a Flatpak it is started on the host, where the programs of the user
// are. Then a program which doesn't exist is not reported as an error.
bool
fsearch_file_utils_spawn(const char *folder, char **arguments, GError **error);

// Lets the desktop ask for each file which application should open it. Works from inside a sandbox.
bool
fsearch_file_utils_open_path_list_with_portal_chooser(GList *paths, GString *error_messages);

bool
fsearch_file_utils_open_path_list_with_command(GList *paths, const char *cmd, GString *error_message);

gchar *
fsearch_file_utils_get_file_type(const gchar *name, gboolean is_dir);

gchar *
fsearch_file_utils_get_file_type_non_localized(const char *name, gboolean is_dir);

GIcon *
fsearch_file_utils_get_icon_for_path(const char *path);

GIcon *
fsearch_file_utils_guess_icon(const char *name, const char *path, bool is_dir);

typedef enum {
    // The best unit for each size
    FSEARCH_SIZE_FORMAT_DECIMAL,
    FSEARCH_SIZE_FORMAT_BINARY,
    // Always the same unit, where a KB has 1024 bytes and is rounded up
    FSEARCH_SIZE_FORMAT_KB,
    FSEARCH_SIZE_FORMAT_BYTES,
} FsearchSizeFormat;

char *
fsearch_file_utils_get_size_formatted(off_t size, FsearchSizeFormat format);

bool
fsearch_file_utils_is_desktop_file(const char *path);

GIcon *
fsearch_file_utils_get_desktop_file_icon(const char *path);

char *
fsearch_file_utils_get_content_type(const char *path, GError **error);

GIcon *
fsearch_file_utils_get_thumbnail_icon(const char *path);

int
fsearch_file_utils_cmp_paths(const char *a, const char *b);