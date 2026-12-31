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

#include <gio/gio.h>
#include <glib.h>
#include <stdbool.h>
#include <sys/types.h>

G_BEGIN_DECLS

// The plain text of documents which aren't text files themselves: Office documents (Microsoft and OpenDocument), EPUB
// books and, if the program pdftotext is installed, PDF.
typedef struct FsearchDocument FsearchDocument;

// Whether the name looks like a document. That's fast, the file itself isn't touched.
bool
fsearch_document_has_supported_name(const char *path);

// `fd` is the opened file at `path` and has to stay open. Returns NULL if it's not a supported document.
FsearchDocument *
fsearch_document_open(const char *path, int fd);

// Reads the next part of the text as UTF-8. Returns 0 at the end, which is also the case after an error, after a time
// limit, and if there's far more text than any real document has.
size_t
fsearch_document_read(FsearchDocument *document, void *buffer, size_t size, GCancellable *cancellable);

// Renders the first page of a PDF file as PNG image, which fits into a square of `size` pixels. Returns NULL for all other
// files and if the program pdftoppm isn't installed.
GBytes *
fsearch_document_render_page(const char *path, int size, GCancellable *cancellable);

void
fsearch_document_free(FsearchDocument *document);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(FsearchDocument, fsearch_document_free)

G_END_DECLS
