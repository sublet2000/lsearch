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

#include "fsearch_config.h"

#include <gtk/gtk.h>

G_BEGIN_DECLS

// The parts of the menu bar which depend on the settings

// `builder`: with menus.ui. It isn't called if the windows have a button with a menu instead.
void
fsearch_menu_bar_init(GtkBuilder *builder);

void
fsearch_menu_bar_free(void);

// Has to be called again when the filters, the indexed properties or the shortcuts have changed
void
fsearch_menu_bar_update(const FsearchConfig *config);

// For menus in the style of Windows, which don't have any
void
fsearch_menu_remove_icons(GMenu *menu);

// Everything the results can be sorted by, replaces all items of `menu`
void
fsearch_menu_fill_sort_menu(GMenu *menu, const FsearchConfig *config);

G_END_DECLS
