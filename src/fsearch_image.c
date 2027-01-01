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

#define G_LOG_DOMAIN "fsearch-image"

#include "fsearch_image.h"

#include "fsearch_content.h"
#include "fsearch_document.h"

#include <errno.h>
#include <stdbool.h>
#include <glib/gstdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

// Some loaders need the whole image in memory before they can make it smaller
#define MAX_PIXELS ((int64_t)200 * 1000 * 1000)
#define MAX_FILE_SIZE ((size_t)256 * 1024 * 1024)
#define CHUNK_SIZE (64 * 1024)

typedef struct {
    int max_size;
    bool is_too_big;
} SizeContext;

static void
on_size_prepared(GdkPixbufLoader *loader, int width, int height, gpointer user_data) {
    SizeContext *ctx = user_data;
    if ((int64_t)width * height > MAX_PIXELS) {
        ctx->is_too_big = true;
        gdk_pixbuf_loader_set_size(loader, 0, 0);
        return;
    }
    const double scale = (double)ctx->max_size / MAX(MAX(width, height), 1);
    if (scale < 1) {
        gdk_pixbuf_loader_set_size(loader, MAX(1, (int)(width * scale)), MAX(1, (int)(height * scale)));
    }
}

static GdkPixbuf *
finish_loader(GdkPixbufLoader *loader, SizeContext *ctx, bool is_ok) {
    // It has to be closed in any case. Images which are cut off can still have something to show.
    is_ok = gdk_pixbuf_loader_close(loader, NULL) && is_ok;
    GdkPixbuf *pixbuf = is_ok && !ctx->is_too_big ? gdk_pixbuf_loader_get_pixbuf(loader) : NULL;
    // Photos often have to be rotated
    return pixbuf ? gdk_pixbuf_apply_embedded_orientation(pixbuf) : NULL;
}

GdkPixbuf *
fsearch_image_load(const char *path, int max_size, GCancellable *cancellable) {
    g_return_val_if_fail(path, NULL);

    SizeContext ctx = {.max_size = max_size};
    g_autoptr(GdkPixbufLoader) loader = NULL;

    g_autoptr(GBytes) page = fsearch_document_render_page(path, max_size, cancellable);
    if (page) {
        loader = gdk_pixbuf_loader_new();
        g_signal_connect(loader, "size-prepared", G_CALLBACK(on_size_prepared), &ctx);
        return finish_loader(loader, &ctx, gdk_pixbuf_loader_write_bytes(loader, page, NULL));
    }

    // Only the name decides, everything else would be tried by all loaders
    g_autofree char *content_type = g_content_type_guess(path, NULL, 0, NULL);
    if (!content_type || !g_content_type_is_a(content_type, "image/*")) {
        return NULL;
    }
    const int fd = fsearch_content_open_file(path);
    if (fd < 0) {
        return NULL;
    }
    loader = gdk_pixbuf_loader_new();
    g_signal_connect(loader, "size-prepared", G_CALLBACK(on_size_prepared), &ctx);

    g_autofree guchar *buffer = g_malloc(CHUNK_SIZE);
    size_t num_read = 0;
    bool is_ok = true;
    while (is_ok && !ctx.is_too_big) {
        const ssize_t res = read(fd, buffer, CHUNK_SIZE);
        if (res < 0 && errno == EINTR) {
            continue;
        }
        if (res <= 0) {
            break;
        }
        num_read += res;
        is_ok = num_read <= MAX_FILE_SIZE && !g_cancellable_is_cancelled(cancellable)
             && gdk_pixbuf_loader_write(loader, buffer, res, NULL);
    }
    close(fd);
    return finish_loader(loader, &ctx, is_ok);
}

// region Thumbnails of other programs, see https://specifications.freedesktop.org/thumbnail-spec/latest/
static const struct {
    const char *folder;
    int size;
} THUMBNAILS[] = {{"normal", 128}, {"large", 256}, {"x-large", 512}, {"xx-large", 1024}};

// A Flatpak has its own cache folder, but the thumbnails are in the one of the user
static const char *
get_shared_cache_dir(void) {
    static char *dir = NULL;
    static gsize is_initialized = 0;
    if (g_once_init_enter(&is_initialized)) {
        const char *host_dir = g_getenv("HOST_XDG_CACHE_HOME");
        if (!g_file_test("/.flatpak-info", G_FILE_TEST_EXISTS)) {
            dir = g_strdup(g_get_user_cache_dir());
        }
        else if (host_dir && g_path_is_absolute(host_dir)) {
            dir = g_strdup(host_dir);
        }
        else {
            dir = g_build_filename(g_get_home_dir(), ".cache", NULL);
        }
        g_once_init_leave(&is_initialized, 1);
    }
    return dir;
}

static GdkPixbuf *
load_shared_thumbnail(const char *folder, const char *name, const struct stat *file_info) {
    g_autofree char *path = g_build_filename(get_shared_cache_dir(), "thumbnails", folder, name, NULL);
    GStatBuf info;
    if (g_stat(path, &info) != 0 || !S_ISREG(info.st_mode)) {
        return NULL;
    }
    g_autoptr(GdkPixbuf) pixbuf = gdk_pixbuf_new_from_file(path, NULL);
    if (!pixbuf) {
        return NULL;
    }
    // Made for an older version of the file? Not all image loaders tell the date which is stored inside the image.
    const char *mtime = gdk_pixbuf_get_option(pixbuf, "tEXt::Thumb::MTime");
    const bool is_valid = mtime ? g_ascii_strtoll(mtime, NULL, 10) == file_info->st_mtime
                                : info.st_mtime >= file_info->st_mtime;
    return is_valid ? g_steal_pointer(&pixbuf) : NULL;
}

static GdkPixbuf *
scale_down(GdkPixbuf *pixbuf, int max_size) {
    const int width = gdk_pixbuf_get_width(pixbuf);
    const int height = gdk_pixbuf_get_height(pixbuf);
    const double scale = (double)max_size / MAX(width, height);
    if (scale >= 1) {
        return pixbuf;
    }
    GdkPixbuf *result = gdk_pixbuf_scale_simple(pixbuf,
                                                MAX(1, (int)(width * scale)),
                                                MAX(1, (int)(height * scale)),
                                                GDK_INTERP_BILINEAR);
    g_object_unref(pixbuf);
    return result;
}

GdkPixbuf *
fsearch_image_load_thumbnail(const char *path, int max_size, GCancellable *cancellable) {
    g_return_val_if_fail(path, NULL);

    GStatBuf info;
    if (g_stat(path, &info) != 0 || !S_ISREG(info.st_mode)) {
        return NULL;
    }
    g_autofree char *uri = g_filename_to_uri(path, NULL, NULL);
    g_autofree char *hash = uri ? g_compute_checksum_for_string(G_CHECKSUM_MD5, uri, -1) : NULL;
    g_autofree char *name = g_strconcat(hash ? hash : "", ".png", NULL);

    // The ones which are large enough first
    for (size_t i = 0; hash && i < G_N_ELEMENTS(THUMBNAILS); ++i) {
        GdkPixbuf *pixbuf = THUMBNAILS[i].size >= max_size ? load_shared_thumbnail(THUMBNAILS[i].folder, name, &info)
                                                           : NULL;
        if (pixbuf) {
            return scale_down(pixbuf, max_size);
        }
    }
    GdkPixbuf *image = fsearch_image_load(path, max_size, cancellable);
    for (size_t i = G_N_ELEMENTS(THUMBNAILS); !image && hash && i > 0; --i) {
        if (THUMBNAILS[i - 1].size < max_size) {
            image = load_shared_thumbnail(THUMBNAILS[i - 1].folder, name, &info);
        }
    }
    return image;
}
// endregion
