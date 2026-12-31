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

#include <gtk/gtk.h>

G_BEGIN_DECLS

// Shows what's in a file next to the results: images, the first page of PDF files, text and the text of documents

GtkWidget *
fsearch_preview_pane_new(void);

// The file is loaded in the background. NULL if there's nothing to show, `message` explains why.
void
fsearch_preview_pane_set_file(GtkWidget *pane, const char *path, const char *message);

G_END_DECLS
