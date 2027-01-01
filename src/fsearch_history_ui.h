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

#include <glib.h>

G_BEGIN_DECLS

// The search and run history of the application

void
fsearch_history_ui_init(void);

void
fsearch_history_ui_free(void);

// Both do nothing if the user doesn't want it
void
fsearch_history_ui_add_search(FsearchApplicationWindow *win);

// The most used search which begins with `text`, NULL if there's none
char *
fsearch_history_ui_complete_search(const char *text);

// `paths`: array of char *, everything that was opened at the same time
void
fsearch_history_ui_add_runs(GPtrArray *paths);

void
fsearch_history_ui_clear_searches(void);

void
fsearch_history_ui_clear_runs(void);

void
fsearch_history_ui_show_dialog(FsearchApplicationWindow *win);

G_END_DECLS
