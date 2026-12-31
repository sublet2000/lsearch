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

#include <cairo.h>
#include <glib.h>
#include <stdint.h>

G_BEGIN_DECLS

// Loads thumbnails in the background and keeps the ones which were used last. Everything has to be called from the main
// thread.
typedef struct FsearchThumbnails FsearchThumbnails;

// Called when there's a new image
typedef void
(*FsearchThumbnailsReadyFunc)(gpointer user_data);

FsearchThumbnails *
fsearch_thumbnails_new(FsearchThumbnailsReadyFunc ready_func, gpointer user_data);

void
fsearch_thumbnails_free(FsearchThumbnails *self);

// Returns NULL if there's no thumbnail or if it still has to be loaded. The image belongs to `self`. It fits into a square
// of `size` pixels. `mtime` is only used to find out if the file was changed.
cairo_surface_t *
fsearch_thumbnails_get(FsearchThumbnails *self, const char *path, int64_t mtime, int size, int scale_factor);

G_END_DECLS
