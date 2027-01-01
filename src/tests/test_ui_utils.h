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

#include "fsearch.h"
#include "fsearch_window.h"

#include <gtk/gtk.h>

// The user of the app: presses keys, clicks, and looks at what's in the window. Everything happens in the same process as
// the app, so there's no need to wait for a fixed time anywhere.

#define UI_TIMEOUT_SECONDS 20

// Runs the app until something has happened
#define ui_wait_until(condition)                                                                                       \
    G_STMT_START {                                                                                                     \
        const gint64 ui_end = g_get_monotonic_time() + UI_TIMEOUT_SECONDS * G_USEC_PER_SEC;                            \
        while (!(condition)) {                                                                                         \
            if (g_get_monotonic_time() > ui_end) {                                                                     \
                ui_print_state();                                                                                      \
                g_error("%s:%d: timed out while waiting for: %s", __FILE__, __LINE__, #condition);                     \
            }                                                                                                          \
            ui_iterate();                                                                                              \
        }                                                                                                              \
    }                                                                                                                  \
    G_STMT_END

void
ui_iterate(void);

// Runs the app until it has nothing left to do
void
ui_settle(void);

void
ui_print_state(void);

// A folder which is removed at the end. It's the home folder of the app.
const char *
ui_get_home(void);

// Path in the indexed folder, NULL for the folder itself. Don't free it.
const char *
ui_path(const char *relative_path);

void
ui_write_file(const char *relative_path, const char *contents);

bool
ui_exists(const char *relative_path);

// The main window
FsearchApplicationWindow *
ui_window(void);

FsearchConfig *
ui_config(void);

// Names of the results in their order, separated by |
char *
ui_get_results(void);

void
ui_wait_for_results(const char *expected, const char *file, int line);

#define ui_assert_results(expected) ui_wait_for_results(expected, __FILE__, __LINE__)

// Same for what's selected
void
ui_wait_for_selection(const char *expected, const char *file, int line);

#define ui_assert_selection(expected) ui_wait_for_selection(expected, __FILE__, __LINE__)

// Types into the search entry
void
ui_search(const char *term);

// Selects the results with these names, separated by |
void
ui_select(const char *names);

// With the prefix and the parameter, see g_action_parse_detailed_name()
void
ui_activate(const char *detailed_action);

bool
ui_is_enabled(const char *action);

// Presses and releases a key in the active window, e.g. "<Control>f"
void
ui_press(const char *accel);

void
ui_type(const char *text);

// Clicks on a widget at a position, `num_clicks` can be 2. Returns false if nothing is there.
void
ui_click_at(GtkWidget *widget, double x, double y, guint button, guint num_clicks, GdkModifierType state);

void
ui_drag(GtkWidget *widget, double x1, double y1, double x2, double y2);

// Clicks on the name of a result
void
ui_click_row(uint32_t row, guint button, guint num_clicks, GdkModifierType state);

void
ui_get_row_position(uint32_t row, double *x, double *y);

// The topmost window besides the main windows, waits until there is one
GtkWidget *
ui_dialog(void);

uint32_t
ui_get_num_dialogs(void);

void
ui_respond(GtkWidget *dialog, int response);

// The `idx`th visible widget of a type, NULL if there are less
GtkWidget *
ui_find(GtkWidget *parent, GType type, uint32_t idx);

// The button, label, menu item, etc. with this text
GtkWidget *
ui_find_text(GtkWidget *parent, const char *text);

void
ui_wait_for_text(GtkWidget *parent, const char *text);

void
ui_click_text(GtkWidget *parent, const char *text);

// The widget which belongs to a label, `idx` counts if there's more than one of them
GtkWidget *
ui_find_labeled(GtkWidget *parent, const char *label, uint32_t idx);

// The button with a tooltip which starts like this
GtkWidget *
ui_find_tooltip(GtkWidget *parent, const char *tooltip);

// Changes the entry which belongs to a label
void
ui_fill(GtkWidget *parent, const char *label, uint32_t idx, const char *text);

// The first column of the `idx`th list, lines are separated by |
char *
ui_get_list(GtkWidget *parent, uint32_t idx, int column);

void
ui_select_list_row(GtkWidget *parent, uint32_t idx, int row);

// Answers the dialog of a file chooser
void
ui_choose_file(const char *path);

// All of the text in a widget
char *
ui_get_text(GtkWidget *widget);

// Prints all visible widgets
void
ui_dump(GtkWidget *widget);

char *
ui_get_clipboard(const char *target);

// What was started to open files and web pages since the last call, one line for each, without the path of the test folder.
// Waits until there's something.
char *
ui_get_opened(void);

// Shows files instead of a file manager, and writes to what `ui_get_opened` returns
void
ui_start_file_manager(void);

void
ui_stop_file_manager(void);

// Closes all dialogs and brings the window back to its state after the start
void
ui_reset(void);

// Starts the app and then `g_test_run`
int
ui_run(int argc, char *argv[]);
