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

#include "fsearch_window.h"

#include <gtk/gtk.h>

G_BEGIN_DECLS

// The bookmarks of the application and everything that's needed to use them in its windows

// `menu` gets an item for every bookmark
void
fsearch_bookmarks_ui_init(GMenu *menu);

void
fsearch_bookmarks_ui_free(void);

// Fills the bookmarks page of the application menu
void
fsearch_bookmarks_ui_fill_popover_page(GtkContainer *page);

// Lets the user add what's currently shown in the window
void
fsearch_bookmarks_ui_add(FsearchApplicationWindow *win);

void
fsearch_bookmarks_ui_open(FsearchApplicationWindow *win, uint32_t idx);

void
fsearch_bookmarks_ui_organize(FsearchApplicationWindow *win);

// The search a new window starts with
void
fsearch_bookmarks_ui_start_window(FsearchApplicationWindow *win);

// Has to be called before a window gets closed
void
fsearch_bookmarks_ui_window_closed(FsearchApplicationWindow *win);

G_END_DECLS
