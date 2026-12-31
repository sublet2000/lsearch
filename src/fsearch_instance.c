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

#define G_LOG_DOMAIN "fsearch-instance"

#ifdef HAVE_CONFIG_H
#include <config.h>
#endif

#include "fsearch_instance.h"

#include <gio/gio.h>
#include <glib/gi18n.h>
#include <string.h>

#define OPTION "--instance"
#define MAX_NAME_LENGTH 50

static char *instance_name = NULL;
static char *instance_folder_name = NULL;

static bool
is_valid_name(const char *name) {
    const size_t len = strlen(name);
    // It's part of file names and of a name on the session bus
    return len > 0 && len <= MAX_NAME_LENGTH
        && strspn(name, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") == len;
}

bool
fsearch_instance_init(int argc, char *argv[], GError **error) {
    const char *name = NULL;
    for (int i = 1; i < argc && strcmp(argv[i], "--") != 0; ++i) {
        if (strcmp(argv[i], OPTION) == 0) {
            name = i + 1 < argc ? argv[++i] : "";
        }
        else if (g_str_has_prefix(argv[i], OPTION "=")) {
            name = argv[i] + strlen(OPTION "=");
        }
    }
    if (name && !is_valid_name(name)) {
        g_set_error(error,
                    G_IO_ERROR,
                    G_IO_ERROR_INVALID_ARGUMENT,
                    _("The name of an instance can only have letters, digits, - and _, and up to %d of them"),
                    MAX_NAME_LENGTH);
        return false;
    }
    g_clear_pointer(&instance_name, g_free);
    g_clear_pointer(&instance_folder_name, g_free);
    if (name) {
        instance_name = g_strdup(name);
        instance_folder_name = g_strdup_printf("%s-%s", APP_DIR_NAME, name);
    }
    return true;
}

const char *
fsearch_instance_get_name(void) {
    return instance_name;
}

const char *
fsearch_instance_get_folder_name(void) {
    return instance_folder_name ? instance_folder_name : APP_DIR_NAME;
}

char *
fsearch_instance_get_bus_name(const char *base_name) {
    // The last part must not start with a digit
    return instance_name ? g_strdup_printf("%s.instance_%s", base_name, instance_name) : g_strdup(base_name);
}

char *
fsearch_instance_get_object_path(const char *bus_name) {
    char *path = g_strconcat("/", bus_name, NULL);
    g_strdelimit(path, ".", '/');
    return g_strdelimit(path, "-", '_');
}
