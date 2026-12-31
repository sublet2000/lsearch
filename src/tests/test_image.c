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

#include <fcntl.h>
#include <glib/gstdio.h>
#include <sys/stat.h>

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

static void
remove_folder(const char *path) {
    g_autoptr(GDir) dir = g_dir_open(path, 0, NULL);
    const char *name = NULL;
    while (dir && (name = g_dir_read_name(dir))) {
        g_autofree char *child = g_build_filename(path, name, NULL);
        if (g_file_test(child, G_FILE_TEST_IS_DIR)) {
            remove_folder(child);
        }
        else {
            g_remove(child);
        }
    }
    g_rmdir(path);
}

static void
save_thumbnail(const char *folder, const char *path, int size, const char *mtime) {
    g_autofree char *uri = g_filename_to_uri(path, NULL, NULL);
    g_autofree char *hash = g_compute_checksum_for_string(G_CHECKSUM_MD5, uri, -1);
    g_autofree char *dir = g_build_filename(g_get_user_cache_dir(), "thumbnails", folder, NULL);
    g_assert_cmpint(g_mkdir_with_parents(dir, 0700), ==, 0);
    g_autofree char *thumbnail = g_strdup_printf("%s/%s.png", dir, hash);
    g_autoptr(GdkPixbuf) pixbuf = gdk_pixbuf_new(GDK_COLORSPACE_RGB, FALSE, 8, size, size);
    gdk_pixbuf_fill(pixbuf, 0xffffffff);
    g_autoptr(GError) error = NULL;
    gdk_pixbuf_save(pixbuf, thumbnail, "png", &error, "tEXt::Thumb::MTime", mtime, NULL);
    g_assert_no_error(error);
}

static void
assert_thumbnail(const char *path, int max_size, int size) {
    g_autoptr(GdkPixbuf) pixbuf = fsearch_image_load_thumbnail(path, max_size, NULL);
    g_assert_cmpint(pixbuf ? gdk_pixbuf_get_width(pixbuf) : 0, ==, size);
}

static void
test_thumbnail(void) {
    g_autofree char *path = g_build_filename(g_get_user_cache_dir(), "video with spaces.mkv", NULL);
    g_assert_true(g_file_set_contents(path, "video", -1, NULL));
    GStatBuf info;
    g_assert_cmpint(g_stat(path, &info), ==, 0);
    g_autofree char *mtime = g_strdup_printf("%ld", (long)info.st_mtime);

    assert_thumbnail(path, 100, 0);
    save_thumbnail("normal", path, 128, mtime);
    assert_thumbnail(path, 100, 100);
    // Better than nothing
    assert_thumbnail(path, 256, 128);
    save_thumbnail("large", path, 256, mtime);
    assert_thumbnail(path, 256, 256);

    // The file was changed since then
    struct timespec times[2] = {{.tv_sec = info.st_mtime + 100}, {.tv_sec = info.st_mtime + 100}};
    g_assert_cmpint(utimensat(AT_FDCWD, path, times, 0), ==, 0);
    assert_thumbnail(path, 256, 0);

    assert_thumbnail(g_get_user_cache_dir(), 256, 0);
}

int
main(int argc, char *argv[]) {
    // G_TEST_OPTION_ISOLATE_DIRS would hide the image loaders of the system
    g_autofree char *cache_dir = g_dir_make_tmp("lsearch-test-cache-XXXXXX", NULL);
    g_assert_nonnull(cache_dir);
    g_setenv("XDG_CACHE_HOME", cache_dir, TRUE);

    g_test_init(&argc, &argv, NULL);
    g_test_add_func("/FSearch/image/thumbnail", test_thumbnail);
    g_test_add_func("/FSearch/image/load", test_load);
    const int result = g_test_run();
    remove_folder(cache_dir);
    return result;
}
