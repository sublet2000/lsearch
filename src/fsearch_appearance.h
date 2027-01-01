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

// For FsearchConfig.text_zoom, each step is one point
#define FSEARCH_TEXT_ZOOM_MIN (-3)
#define FSEARCH_TEXT_ZOOM_MAX 24

// The Windows style, the font of the results, and the format of dates and sizes.
// The Windows style looks like Everything on Windows, no matter which theme the desktop uses.

// Has to be called again after the config has changed
void
fsearch_appearance_apply(const FsearchConfig *config);

// Settings for the preferences dialog
GtkWidget *
fsearch_appearance_widget_new(const FsearchConfig *config);

void
fsearch_appearance_widget_set_config(GtkWidget *widget, const FsearchConfig *config);

void
fsearch_appearance_widget_update_config(GtkWidget *widget, FsearchConfig *config);

G_END_DECLS
