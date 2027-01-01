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

// The shortcuts and the commands of the user, see fsearch_shortcuts.h

void
fsearch_shortcuts_ui_init(void);

void
fsearch_shortcuts_ui_free(void);

// Has to be called again after the config has changed
void
fsearch_shortcuts_ui_apply(GtkApplication *app, bool exit_on_escape);

// Handles the shortcuts which only work in the results. Returns GDK_EVENT_STOP if there's one for the key.
gboolean
fsearch_shortcuts_ui_handle_key(FsearchApplicationWindow *win, GdkEvent *event);

// Handles those with Shift and another modifier, in every part of the window. GTK ignores Shift if it changes the
// character, and would take e.g. Ctrl+Shift+F for Ctrl+F.
gboolean
fsearch_shortcuts_ui_handle_shift(FsearchApplicationWindow *win, GdkEventKey *event);

// Adds the commands to the context menu, and shows the current shortcuts in it
void
fsearch_shortcuts_ui_fill_menu(GMenu *menu);

// Shows the current shortcuts which only work in the results, GTK does the same for all others
void
fsearch_shortcuts_ui_update_menu_bar(GMenu *menu);

// Runs a command with the selected files
void
fsearch_shortcuts_ui_run_command(FsearchApplicationWindow *win, uint32_t idx);

// Adds the pages for the shortcuts and the commands. Nothing changes until the settings are saved.
void
fsearch_shortcuts_ui_add_settings(GObject *owner, GtkWidget **shortcut_page_out, GtkWidget **command_page_out);

void
fsearch_shortcuts_ui_save_settings(GObject *owner);

G_END_DECLS
