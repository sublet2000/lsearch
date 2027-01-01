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

#include "fsearch_bookmarks.h"

#include <glib.h>
#include <stdbool.h>

G_BEGIN_DECLS

// The searches of a window, to go back and forward like in a web browser

typedef struct FsearchNavigation FsearchNavigation;

FsearchNavigation *
fsearch_navigation_new(void);

void
fsearch_navigation_free(FsearchNavigation *self);

// Has to be called with the current search from time to time. It's added after the current position, everything that
// followed there is gone then. Nothing happens if only the sort order is different.
void
fsearch_navigation_visit(FsearchNavigation *self, const FsearchBookmark *search);

bool
fsearch_navigation_can_go(FsearchNavigation *self, int offset);

// Returns NULL if there's no such search
const FsearchBookmark *
fsearch_navigation_go(FsearchNavigation *self, int offset);

G_END_DECLS
