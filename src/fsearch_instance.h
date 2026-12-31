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

G_BEGIN_DECLS

// Separate instances have their own settings, index and history, and they run next to each other. They're chosen with the
// option --instance, which has to be known before anything else is set up.

// Looks for the option in the arguments, without changing them. Returns false if the name can't be used.
bool
fsearch_instance_init(int argc, char *argv[], GError **error);

// NULL for the default instance
const char *
fsearch_instance_get_name(void);

// The name of the folders for settings, data and state
const char *
fsearch_instance_get_folder_name(void);

// The name on the session bus for this instance
char *
fsearch_instance_get_bus_name(const char *base_name);

// The object path GApplication uses for a bus name
char *
fsearch_instance_get_object_path(const char *bus_name);

G_END_DECLS
