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

#include "fsearch_image.h"

#include <glib/gstdio.h>

static void
assert_size(const char *path, int max_size, int width, int height) {
    g_autoptr(GdkPixbuf) pixbuf = fsearch_image_load(path, max_size, NULL);
    g_assert_nonnull(pixbuf);
    g_assert_cmpint(gdk_pixbuf_get_width(pixbuf), ==, width);
    g_assert_cmpint(gdk_pixbuf_get_height(pixbuf), ==, height);
}

static void
test_load(void) {
    g_autofree char *dir = g_dir_make_tmp("lsearch-test-image-XXXXXX", NULL);
    g_assert_nonnull(dir);
    g_autofree char *path = g_build_filename(dir, "image.png", NULL);
    g_autoptr(GdkPixbuf) pixbuf = gdk_pixbuf_new(GDK_COLORSPACE_RGB, FALSE, 8, 400, 200);
    gdk_pixbuf_fill(pixbuf, 0x336699ff);
    g_assert_true(gdk_pixbuf_save(pixbuf, path, "png", NULL, NULL));

    assert_size(path, 100, 100, 50);
    // Not made bigger
    assert_size(path, 1000, 400, 200);

    g_autoptr(GCancellable) cancellable = g_cancellable_new();
    g_cancellable_cancel(cancellable);
    g_assert_null(fsearch_image_load(path, 100, cancellable));

    g_assert_true(g_file_set_contents(path, "not an image", -1, NULL));
    g_assert_null(fsearch_image_load(path, 100, NULL));
    g_assert_true(g_file_set_contents(path, "", -1, NULL));
    g_assert_null(fsearch_image_load(path, 100, NULL));

    g_assert_cmpint(g_remove(path), ==, 0);
    g_assert_null(fsearch_image_load(path, 100, NULL));
    g_assert_null(fsearch_image_load(dir, 100, NULL));
    g_assert_cmpint(g_rmdir(dir), ==, 0);
}

int
main(int argc, char *argv[]) {
    g_test_init(&argc, &argv, NULL);
    g_test_add_func("/FSearch/image/load", test_load);
    return g_test_run();
}
