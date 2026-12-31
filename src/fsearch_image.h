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

#include <gdk-pixbuf/gdk-pixbuf.h>
#include <gio/gio.h>

G_BEGIN_DECLS

// Loads an image or renders the first page of a PDF file, so that it fits into a square of `max_size` pixels. Smaller
// images keep their size. Can be called from any thread. Returns NULL for everything else, for damaged files and for
// images which would need far too much memory.
GdkPixbuf *
fsearch_image_load(const char *path, int max_size, GCancellable *cancellable);

// Same, but looks for a thumbnail from another program first. That's faster, and there can be some for files which can't be
// loaded here, like videos.
GdkPixbuf *
fsearch_image_load_thumbnail(const char *path, int max_size, GCancellable *cancellable);

G_END_DECLS
