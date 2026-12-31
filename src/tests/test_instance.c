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

#include "fsearch_instance.h"

#include <config.h>
#include <gio/gio.h>

static void
assert_name(const char *arguments, const char *expected_name) {
    g_auto(GStrv) argv = g_strsplit(arguments, " ", -1);
    g_autoptr(GError) error = NULL;
    g_assert_true(fsearch_instance_init((int)g_strv_length(argv), argv, &error));
    g_assert_no_error(error);
    g_assert_cmpstr(fsearch_instance_get_name(), ==, expected_name);
}

static void
assert_error(const char *arguments) {
    g_auto(GStrv) argv = g_strsplit(arguments, " ", -1);
    g_autoptr(GError) error = NULL;
    g_assert_false(fsearch_instance_init((int)g_strv_length(argv), argv, &error));
    g_assert_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT);
}

static void
test_arguments(void) {
    assert_name("lsearch", NULL);
    assert_name("lsearch --search instance", NULL);
    assert_name("lsearch --instance work", "work");
    assert_name("lsearch -u --instance=2nd_disk-a", "2nd_disk-a");
    assert_name("lsearch -- --instance=work", NULL);

    assert_error("lsearch --instance");
    assert_error("lsearch --instance=");
    assert_error("lsearch --instance ../other");
    assert_error("lsearch --instance a.b");
}

static void
test_names(void) {
    assert_name("lsearch", NULL);
    g_assert_cmpstr(fsearch_instance_get_folder_name(), ==, APP_DIR_NAME);
    g_autofree char *default_bus_name = fsearch_instance_get_bus_name(APP_ID);
    g_assert_cmpstr(default_bus_name, ==, APP_ID);
    g_autofree char *default_path = fsearch_instance_get_object_path(default_bus_name);
    g_assert_cmpstr(default_path, ==, APP_OBJECT_PATH);

    assert_name("lsearch --instance 2-b", "2-b");
    g_assert_cmpstr(fsearch_instance_get_folder_name(), ==, APP_DIR_NAME "-2-b");
    g_autofree char *bus_name = fsearch_instance_get_bus_name(APP_ID);
    g_assert_true(g_application_id_is_valid(bus_name));
    g_autofree char *path = fsearch_instance_get_object_path(bus_name);
    g_assert_cmpstr(path, ==, APP_OBJECT_PATH "/instance_2_b");
    g_assert_true(g_variant_is_object_path(path));
}

int
main(int argc, char *argv[]) {
    g_test_init(&argc, &argv, NULL);
    g_test_add_func("/FSearch/instance/arguments", test_arguments);
    g_test_add_func("/FSearch/instance/names", test_names);
    return g_test_run();
}
