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

#ifdef HAVE_CONFIG_H
#include <config.h>
#endif

#include "fsearch.h"
#include "fsearch_instance.h"
#include <glib/gi18n.h>
#include <gtk/gtk.h>
#include <locale.h>
#include <stdlib.h>

int
main(int argc, char *argv[]) {
    setlocale(LC_ALL, "");
    bindtextdomain(GETTEXT_PACKAGE, LOCALEDIR);
    bind_textdomain_codeset(GETTEXT_PACKAGE, "UTF-8");
    textdomain(GETTEXT_PACKAGE);

    g_autoptr(GError) error = NULL;
    if (!fsearch_instance_init(argc, argv, &error)) {
        g_printerr("%s\n", error->message);
        return EXIT_FAILURE;
    }

    // Shown in the titles of the windows
    const char *instance = fsearch_instance_get_name();
    g_autofree char *name = instance ? g_strdup_printf("%s (%s)", PACKAGE_NAME, instance) : g_strdup(PACKAGE_NAME);
    g_set_application_name(name);
    g_set_prgname(APP_ID);

    return g_application_run(G_APPLICATION(fsearch_application_new()), argc, argv);
}