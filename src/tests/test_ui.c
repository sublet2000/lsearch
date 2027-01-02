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

// Uses the app like a person does, with the files which create_files() in test_ui_utils.c creates

#include "test_ui_utils.h"

#include "fsearch_list_view.h"
#include "fsearch_shortcuts.h"

#include <glib/gstdio.h>
#include <string.h>
#include <unistd.h>

#define ALL_FILES "a.txt|b.txt|c.txt|song.ogg|Summer 2024.txt|zebra.md"

#define assert_opened(expected)                                                                                        \
    G_STMT_START {                                                                                                     \
        g_autofree char *ui_opened = ui_get_opened();                                                                  \
        g_assert_cmpstr(ui_opened, ==, expected);                                                                      \
    }                                                                                                                  \
    G_STMT_END

#define assert_clipboard(target, expected)                                                                             \
    G_STMT_START {                                                                                                     \
        g_autofree char *ui_clipboard = ui_get_clipboard(target);                                                      \
        g_autofree char *ui_expected = with_root(expected);                                                            \
        g_assert_cmpstr(ui_clipboard, ==, ui_expected);                                                                \
    }                                                                                                                  \
    G_STMT_END

static char *
with_root(const char *text) {
    g_autoptr(GString) res = g_string_new(text);
    g_string_replace(res, "ROOT", ui_path(NULL), 0);
    return g_string_free(g_steal_pointer(&res), FALSE);
}

static const char *
get_search(void) {
    return gtk_entry_get_text(fsearch_application_window_get_search_entry(ui_window()));
}

static FsearchListView *
list_view(void) {
    return fsearch_application_window_get_listview(ui_window());
}

static char *
get_state(const char *action) {
    g_autoptr(GVariant) state = g_action_group_get_action_state(G_ACTION_GROUP(ui_window()), action);
    return state ? g_variant_print(state, FALSE) : NULL;
}

static void
assert_state(const char *action, const char *expected) {
    // Sorting changes its state when the sorted results are there
    g_autofree char *state = get_state(action);
    const gint64 end = g_get_monotonic_time() + 5 * G_USEC_PER_SEC;
    while (g_strcmp0(state, expected) != 0 && g_get_monotonic_time() < end) {
        ui_iterate();
        g_free(state);
        state = get_state(action);
    }
    g_assert_cmpstr(state, ==, expected);
}

static void
assert_statusbar(const char *expected) {
    GtkWidget *statusbar = GTK_WIDGET(fsearch_application_window_get_statusbar(ui_window()));
    g_autofree char *text = ui_get_text(statusbar);
    if (!strstr(text, expected)) {
        g_error("the status bar doesn't contain \"%s\": %s", expected, text);
    }
}

// region Searching

static void
test_start(void) {
    ui_reset();
    ui_assert_results(ALL_FILES);
    assert_statusbar("6 items");
    g_assert_cmpstr(gtk_window_get_title(GTK_WINDOW(ui_window())), ==, "file: - LSearch");
    ui_search("");
    ui_assert_results("ROOT|deep|docs|music|" ALL_FILES);
    g_assert_cmpstr(gtk_window_get_title(GTK_WINDOW(ui_window())), ==, "LSearch");
    ui_search("does not exist");
    ui_assert_results("");
    assert_statusbar("0 items");
    g_assert_false(ui_is_enabled("win.export"));
    g_assert_false(ui_is_enabled("win.select_all"));
}

static void
test_typing(void) {
    ui_reset();
    ui_press("<Control>f");
    ui_press("<Control>a");
    ui_type("txt b");
    g_assert_cmpstr(get_search(), ==, "txt b");
    ui_assert_results("b.txt");
    ui_press("BackSpace");
    ui_press("BackSpace");
    ui_assert_results("a.txt|b.txt|c.txt|Summer 2024.txt");
    // Without the focus in the search, typing jumps to a result
    ui_press("Tab");
    ui_press("Home");
    ui_type("c");
    ui_assert_selection("c.txt");
    ui_press("Escape");
    ui_press("F3");
    g_assert_true(gtk_widget_is_focus(GTK_WIDGET(fsearch_application_window_get_search_entry(ui_window()))));
}

static void
test_search_options(void) {
    static const struct {
        const char *accel;
        const char *action;
        const char *search;
        const char *off;
        const char *on;
    } options[] = {
        {"<Control>i", "match_case", "summer", "Summer 2024.txt", ""},
        {"<Control>b", "match_whole_word", "zeb", "zebra.md", ""},
        {"<Control>u", "search_in_path", "file: music", "", "song.ogg"},
        {"<Control>r", "search_mode", "^[ab]\\.", "", "a.txt|b.txt"},
        {"<Control>m", "match_diacritics", "s\xc3\xb6ng", "song.ogg", ""},
    };
    for (uint32_t i = 0; i < G_N_ELEMENTS(options); ++i) {
        ui_reset();
        ui_search(options[i].search);
        ui_assert_results(options[i].off);
        assert_state(options[i].action, "false");
        ui_press(options[i].accel);
        ui_assert_results(options[i].on);
        assert_state(options[i].action, "true");
        g_autofree char *action = g_strconcat("win.", options[i].action, NULL);
        ui_activate(action);
        ui_assert_results(options[i].off);
        assert_state(options[i].action, "false");
    }
}

static void
test_filters(void) {
    static const struct {
        int filter;
        const char *name;
        const char *results;
    } filters[] = {
        {1, "Folder", "ROOT|deep|docs|music"},
        {2, "File", ALL_FILES},
        {0, "All", "ROOT|deep|docs|music|" ALL_FILES},
    };
    ui_reset();
    ui_search("");
    for (guint i = 0; i < fsearch_filter_manager_get_num_filters(ui_config()->filters); ++i) {
        g_autoptr(FsearchFilter) filter = fsearch_filter_manager_get_filter(ui_config()->filters, i);
        g_test_message("filter %u: %s, %s", i, filter->name, filter->query);
        g_autofree char *action = g_strdup_printf("win.filter(%u)", i);
        ui_activate(action);
        g_assert_cmpint(fsearch_application_window_get_active_filter(ui_window()), ==, i);
        if (g_str_has_prefix(filter->name, "Audio")) {
            ui_assert_results("song.ogg");
        }
        if (g_str_has_prefix(filter->name, "Document")) {
            ui_assert_results("a.txt|b.txt|c.txt|Summer 2024.txt");
        }
        for (uint32_t f = 0; f < G_N_ELEMENTS(filters); ++f) {
            if (strcmp(filter->name, filters[f].name) == 0) {
                ui_assert_results(filters[f].results);
            }
        }
    }
}

static void
test_sorting(void) {
    static const struct {
        const char *accel;
        const char *column;
        bool starts_descending;
    } sorts[] = {
        {"<Control>2", "path", false},
        {"<Control>3", "size", true},
        {"<Control>4", "extension", false},
        {"<Control>5", "type", false},
        {"<Control>6", "modified", true},
        {"<Control>1", "name", false},
    };
    static const char *by_size = "zebra.md|song.ogg|Summer 2024.txt|c.txt|b.txt|a.txt";
    ui_reset();
    for (uint32_t i = 0; i < G_N_ELEMENTS(sorts); ++i) {
        ui_press(sorts[i].accel);
        g_autofree char *state = g_strdup_printf("'%s'", sorts[i].column);
        assert_state("sort_by", state);
        assert_state("sort_ascending", sorts[i].starts_descending ? "false" : "true");
        if (strcmp(sorts[i].column, "size") == 0) {
            ui_assert_results(by_size);
            ui_press(sorts[i].accel);
            assert_state("sort_ascending", "true");
            ui_assert_results("a.txt|b.txt|c.txt|Summer 2024.txt|song.ogg|zebra.md");
        }
        if (strcmp(sorts[i].column, "path") == 0) {
            ui_assert_results("a.txt|b.txt|c.txt|Summer 2024.txt|zebra.md|song.ogg");
        }
        if (strcmp(sorts[i].column, "extension") == 0) {
            ui_assert_results("zebra.md|song.ogg|a.txt|b.txt|c.txt|Summer 2024.txt");
        }
    }
    ui_assert_results(ALL_FILES);
    ui_activate("win.sort_ascending(false)");
    ui_assert_results("zebra.md|Summer 2024.txt|song.ogg|c.txt|b.txt|a.txt");

    // The headers
    FsearchListViewColumn *column = fsearch_list_view_get_first_column_for_type(list_view(), DATABASE_INDEX_PROPERTY_SIZE);
    gtk_button_clicked(GTK_BUTTON(column->button));
    ui_assert_results(by_size);
    ui_click_at(column->button, 10, 10, GDK_BUTTON_PRIMARY, 1, 0);
    ui_assert_results("a.txt|b.txt|c.txt|Summer 2024.txt|song.ogg|zebra.md");
}

static void
test_search_button(void) {
    ui_reset();
    ui_activate("app.preferences(uint32 0)");
    ui_click_text(ui_dialog(), "Search as you type");
    ui_click_text(ui_dialog(), "OK");
    ui_press("<Control>f");
    ui_press("<Control>a");
    ui_type("zebra");
    ui_assert_results(ALL_FILES);
    ui_press("Return");
    ui_assert_results("zebra.md");
    ui_activate("app.preferences(uint32 0)");
    ui_click_text(ui_dialog(), "Search as you type");
    ui_click_text(ui_dialog(), "Hide results when the search is empty");
    ui_click_text(ui_dialog(), "OK");
    ui_search("song");
    ui_assert_results("song.ogg");
    ui_search("");
    ui_assert_results("");
    ui_activate("app.preferences(uint32 0)");
    ui_click_text(ui_dialog(), "Hide results when the search is empty");
    ui_click_text(ui_dialog(), "OK");
    ui_wait_until(fsearch_application_window_get_num_rows(ui_window()) == 10);

    // Enter selects the first result of a search
    ui_search("*.txt");
    ui_press("<Control>f");
    ui_press("Return");
    ui_wait_until(fsearch_application_window_get_num_selected(ui_window()) == 1);
}

static void
test_navigation(void) {
    ui_reset();
    ui_search("a.txt");
    ui_select("a.txt");
    ui_activate("win.go_home");
    g_assert_cmpstr(get_search(), ==, "");
    ui_search("zebra");
    ui_press("<Alt>Left");
    g_assert_cmpstr(get_search(), ==, "");
    ui_press("<Alt>Left");
    g_assert_cmpstr(get_search(), ==, "a.txt");
    ui_assert_results("a.txt");
    ui_press("<Alt>Right");
    ui_press("<Alt>Right");
    g_assert_cmpstr(get_search(), ==, "zebra");
    ui_assert_results("zebra.md");
    ui_press("<Alt>Home");
    g_assert_cmpstr(get_search(), ==, "");
}

// endregion
// region Selecting and opening

static void
test_selection(void) {
    ui_reset();
    ui_assert_selection("");
    g_assert_false(ui_is_enabled("win.open"));
    g_assert_false(ui_is_enabled("win.rename"));
    ui_click_row(1, GDK_BUTTON_PRIMARY, 1, 0);
    ui_assert_selection("b.txt");
    g_assert_true(ui_is_enabled("win.open"));
    ui_click_row(3, GDK_BUTTON_PRIMARY, 1, GDK_SHIFT_MASK);
    ui_assert_selection("b.txt|c.txt|song.ogg");
    ui_click_row(2, GDK_BUTTON_PRIMARY, 1, GDK_CONTROL_MASK);
    ui_assert_selection("b.txt|song.ogg");
    ui_activate("win.invert_selection");
    ui_assert_selection("Summer 2024.txt|a.txt|c.txt|zebra.md");
    ui_press("<Control>a");
    ui_assert_selection("Summer 2024.txt|a.txt|b.txt|c.txt|song.ogg|zebra.md");
    ui_activate("win.deselect_all");
    ui_assert_selection("");

    ui_click_row(1, GDK_BUTTON_PRIMARY, 1, 0);
    static const struct {
        const char *accel;
        const char *selection;
    } keys[] = {
        {"Down", "c.txt"},
        {"Up", "b.txt"},
        {"End", "zebra.md"},
        {"Home", "a.txt"},
        {"<Shift>Down", "a.txt|b.txt"},
        {"<Shift>End", "Summer 2024.txt|a.txt|b.txt|c.txt|song.ogg|zebra.md"},
        {"Page_Up", "a.txt"},
        {"Page_Down", "zebra.md"},
        // The same keys of the number pad
        {"KP_Up", "Summer 2024.txt"},
        {"KP_Down", "zebra.md"},
        {"KP_Home", "a.txt"},
        {"KP_End", "zebra.md"},
        {"KP_Page_Up", "a.txt"},
        {"KP_Page_Down", "zebra.md"},
    };
    for (uint32_t i = 0; i < G_N_ELEMENTS(keys); ++i) {
        ui_press(keys[i].accel);
        g_test_message("%s", keys[i].accel);
        ui_assert_selection(keys[i].selection);
    }

    // A frame with the mouse, which starts in the empty space below the results
    double x = 0;
    double y = 0;
    ui_get_row_position(5, &x, &y);
    ui_drag(GTK_WIDGET(list_view()), 300, y + 60, 100, y - 2);
    ui_assert_selection("zebra.md");
    // The empty space itself
    ui_click_at(GTK_WIDGET(list_view()), 200, y + 80, GDK_BUTTON_PRIMARY, 1, 0);
    ui_assert_selection("");
}

static void
test_open(void) {
    ui_reset();
    ui_click_row(0, GDK_BUTTON_PRIMARY, 2, 0);
    assert_opened("viewer ROOT/docs/a.txt\n");
    ui_press("Down");
    ui_press("Return");
    assert_opened("viewer ROOT/docs/b.txt\n");
    ui_press("<Control>Return");
    assert_opened("viewer ROOT/docs\n");
    ui_select("a.txt|Summer 2024.txt");
    ui_activate("win.open");
    assert_opened("viewer ROOT/docs/a.txt ROOT/docs/Summer 2024.txt\n");
    ui_activate("win.open_with('test-editor.desktop')");
    assert_opened("editor ROOT/docs/a.txt ROOT/docs/Summer 2024.txt\n");
    ui_activate("win.open_with('does-not-exist.desktop')");
    g_assert_cmpint(ui_get_num_dialogs(), ==, 0);
    ui_activate("win.open_with('test-broken.desktop')");
    ui_find_text(ui_dialog(), "Something went wrong.");
    ui_respond(ui_dialog(), GTK_RESPONSE_OK);

    // Folders, also one which is indexed itself
    ui_search("folder:");
    ui_select("deep");
    ui_activate("win.open");
    assert_opened("viewer ROOT/docs/deep\n");
    ui_select("ROOT");
    ui_activate("win.open");
    assert_opened("viewer ROOT\n");
    ui_activate("win.open_folder");
    assert_opened("viewer HOME\n");

    // Something which was deleted, but is still in the index
    ui_reset();
    ui_select("a.txt");
    ui_config()->launch_desktop_files = false;
    g_autofree char *moved = g_build_filename(ui_get_home(), "moved", NULL);
    g_assert_cmpint(g_rename(ui_path("docs/a.txt"), moved), ==, 0);
    g_action_group_activate_action(G_ACTION_GROUP(ui_window()), "open", NULL);
    ui_find_text(ui_dialog(), "Something went wrong.");
    g_assert_cmpint(g_rename(moved, ui_path("docs/a.txt")), ==, 0);
    ui_config()->launch_desktop_files = true;
    ui_reset();
    ui_assert_results(ALL_FILES);
}

static void
test_open_many(void) {
    ui_reset();
    ui_search("");
    ui_press("<Control>f");
    ui_press("Down");
    ui_activate("win.select_all");
    g_assert_cmpint(fsearch_application_window_get_num_selected(ui_window()), ==, 10);
    ui_activate("win.open");
    GtkWidget *dialog = ui_dialog();
    ui_find_text(dialog, "Do you really want to open 10 files?");
    ui_respond(dialog, GTK_RESPONSE_NO);
    g_assert_cmpint(ui_get_num_dialogs(), ==, 0);
    ui_activate("win.open");
    ui_respond(ui_dialog(), GTK_RESPONSE_YES);
    g_autofree char *opened = ui_get_opened();
    g_assert_nonnull(strstr(opened, "zebra.md"));
}

static void
test_open_path(void) {
    ui_reset();
    // With a command
    ui_config()->folder_open_cmd = g_strdup_printf("%s/opener in {path} at {path_full}", ui_get_home());
    ui_select("Summer 2024.txt");
    ui_activate("win.open_folder");
    assert_opened("in ROOT/docs at ROOT/docs/Summer 2024.txt\n");
    g_clear_pointer(&ui_config()->folder_open_cmd, g_free);

    // With a file manager
    g_assert_false(ui_is_enabled("win.file_properties"));
    ui_start_file_manager();
    ui_select("Summer 2024.txt");
    g_assert_true(ui_is_enabled("win.file_properties"));
    ui_activate("win.open_folder");
    assert_opened("ShowItems file://ROOT/docs/Summer%202024.txt\n");
    ui_press("<Alt>Return");
    assert_opened("ShowItemProperties file://ROOT/docs/Summer%202024.txt\n");
    ui_stop_file_manager();
    ui_select("a.txt");
    g_assert_false(ui_is_enabled("win.file_properties"));
}

static void
test_copy(void) {
    ui_reset();
    ui_select("a.txt|Summer 2024.txt");
    ui_press("<Shift><Control>c");
    assert_clipboard("UTF8_STRING", "ROOT/docs/a.txt\nROOT/docs/Summer 2024.txt");
    ui_activate("win.copy_as_text_name_clipboard");
    assert_clipboard("UTF8_STRING", "a.txt\nSummer 2024.txt");
    ui_activate("win.copy_as_text_path_clipboard");
    assert_clipboard("UTF8_STRING", "ROOT/docs\nROOT/docs");
    ui_press("<Control>c");
    assert_clipboard("text/uri-list", "file://ROOT/docs/a.txt\r\nfile://ROOT/docs/Summer%202024.txt");
    assert_clipboard("x-special/gnome-copied-files", "copy\nfile://ROOT/docs/a.txt\nfile://ROOT/docs/Summer%202024.txt");
    ui_press("<Control>x");
    assert_clipboard("x-special/gnome-copied-files", "cut\nfile://ROOT/docs/a.txt\nfile://ROOT/docs/Summer%202024.txt");

    ui_config()->double_quote_copy = true;
    ui_activate("win.copy_as_text_path_and_name_clipboard");
    assert_clipboard("UTF8_STRING", "\"ROOT/docs/a.txt\"\n\"ROOT/docs/Summer 2024.txt\"");
    ui_config()->double_quote_copy = false;

    ui_search("folder:");
    ui_select("ROOT");
    ui_activate("win.copy_as_text_path_clipboard");
    g_autofree char *parent = g_path_get_dirname(ui_path(NULL));
    assert_clipboard("UTF8_STRING", parent);
}

// endregion
// region Changing files

static void
test_rename(void) {
    ui_reset();
    ui_write_file("new/old name.txt", "x");
    ui_write_file("new/two.txt", "x");
    ui_write_file("new/three.txt", "x");
    ui_search("file: path:new/");
    ui_assert_results("old name.txt|three.txt|two.txt");
    ui_select("old name.txt");
    ui_press("F2");
    GtkWidget *dialog = ui_dialog();
    GtkWidget *entry = ui_find(dialog, GTK_TYPE_ENTRY, 0);
    g_assert_cmpstr(gtk_entry_get_text(GTK_ENTRY(entry)), ==, "old name.txt");
    // Only the name is selected, not the extension
    ui_type("one");
    g_assert_cmpstr(gtk_entry_get_text(GTK_ENTRY(entry)), ==, "one.txt");
    gtk_entry_set_text(GTK_ENTRY(entry), "two.txt");
    ui_wait_for_text(dialog, "This name already exists");
    gtk_entry_set_text(GTK_ENTRY(entry), "one.txt");
    ui_settle();
    ui_press("Return");
    ui_wait_until(ui_get_num_dialogs() == 0);
    ui_assert_results("one.txt|three.txt|two.txt");
    g_assert_true(ui_exists("new/one.txt"));
    g_assert_false(ui_exists("new/old name.txt"));
}

static void
test_rename_many(void) {
    ui_reset();
    ui_write_file("many/holiday 1.jpg", "x");
    ui_write_file("many/holiday 2.jpg", "x");
    ui_search("file: path:many/");
    ui_assert_results("holiday 1.jpg|holiday 2.jpg");
    ui_select("holiday 1.jpg|holiday 2.jpg");
    ui_activate("win.rename");
    GtkWidget *dialog = ui_dialog();
    ui_fill(dialog, "Find", 0, "holiday");
    ui_fill(dialog, "Replace with", 0, "trip");
    ui_wait_for_text(dialog, "2 items will be renamed");
    ui_respond(dialog, GTK_RESPONSE_OK);
    ui_wait_until(ui_get_num_dialogs() == 0);
    ui_assert_results("trip 1.jpg|trip 2.jpg");
    g_assert_true(ui_exists("many/trip 1.jpg") && ui_exists("many/trip 2.jpg"));
}

static void
test_rename_as_text(void) {
    ui_reset();
    ui_write_file("text/one.a", "x");
    ui_write_file("text/two.a", "xx");
    ui_search("file: path:text/");
    ui_activate("win.sort_by('size')");
    ui_activate("win.sort_ascending(true)");
    ui_assert_results("one.a|two.a");
    ui_select("one.a|two.a");
    ui_activate("win.rename");
    GtkWidget *dialog = ui_dialog();
    ui_click_text(dialog, "Edit as Text");
    GtkTextBuffer *buffer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(ui_find(dialog, GTK_TYPE_TEXT_VIEW, 0)));
    gtk_text_buffer_set_text(buffer, "only one line", -1);
    ui_wait_for_text(dialog, "Each item needs its own line (items: 2, lines: 1)");
    gtk_text_buffer_set_text(buffer, "same\nsame", -1);
    ui_wait_for_text(dialog, "2 names can't be used");
    // They swap their names
    gtk_text_buffer_set_text(buffer, "two.a\none.a", -1);
    ui_wait_for_text(dialog, "2 items will be renamed");
    ui_respond(dialog, GTK_RESPONSE_OK);
    ui_wait_until(ui_get_num_dialogs() == 0);
    ui_assert_results("two.a|one.a");

    // An item which is gone
    ui_select("one.a|two.a");
    ui_activate("win.rename");
    dialog = ui_dialog();
    ui_fill(dialog, "Find", 0, "o");
    ui_fill(dialog, "Replace with", 0, "0");
    ui_wait_for_text(dialog, "2 items will be renamed");
    g_assert_cmpint(g_remove(ui_path("text/one.a")), ==, 0);
    ui_respond(dialog, GTK_RESPONSE_OK);
    ui_wait_until(ui_get_num_dialogs() == 1 && ui_dialog() != dialog);
    ui_reset();
}

static void
test_delete(void) {
    ui_reset();
    ui_write_file("bin/one.del", "x");
    ui_write_file("bin/two.del", "x");
    ui_write_file("bin/three.del", "x");
    ui_search("*.del");
    ui_assert_results("one.del|three.del|two.del");

    ui_select("one.del");
    ui_press("Delete");
    ui_assert_results("three.del|two.del");
    g_assert_false(ui_exists("bin/one.del"));
    g_autofree char *trashed = g_build_filename(ui_get_home(), "data", "Trash", "files", "one.del", NULL);
    g_assert_true(g_file_test(trashed, G_FILE_TEST_EXISTS));

    ui_select("two.del");
    ui_press("<Shift>Delete");
    GtkWidget *dialog = ui_dialog();
    ui_find_text(dialog, "Do you really want to permanently delete 1 file?");
    ui_respond(dialog, GTK_RESPONSE_CANCEL);
    g_assert_true(ui_exists("bin/two.del"));
    ui_activate("win.delete_selection");
    ui_respond(ui_dialog(), GTK_RESPONSE_OK);
    ui_assert_results("three.del");
    g_assert_false(ui_exists("bin/two.del"));

    // A folder with everything in it, which is selected as well. What a link leads to stays.
    ui_write_file("bin/deep/four.del", "x");
    g_assert_cmpint(symlink(ui_path("docs"), ui_path("bin/deep/link")), ==, 0);
    ui_search("path:/bin");
    ui_assert_results("bin|deep|four.del|link|three.del");
    ui_activate("win.select_all");
    ui_activate("win.delete_selection");
    dialog = ui_dialog();
    ui_find_text(dialog, "Do you really want to permanently delete 5 files?\nFolders are deleted with everything in them.");
    ui_respond(dialog, GTK_RESPONSE_OK);
    ui_assert_results("");
    g_assert_cmpint(ui_get_num_dialogs(), ==, 0);
    g_assert_false(ui_exists("bin"));
    g_assert_true(ui_exists("docs/a.txt"));
}

static void
test_monitoring(void) {
    ui_reset();
    ui_search("*.live");
    ui_write_file("live/one.live", "x");
    ui_assert_results("one.live");
    ui_write_file("live/two.live", "xx");
    ui_assert_results("one.live|two.live");
    g_remove(ui_path("live/one.live"));
    ui_assert_results("two.live");
    g_assert_cmpint(g_rename(ui_path("live/two.live"), ui_path("live/three.live")), ==, 0);
    ui_assert_results("three.live");
    g_remove(ui_path("live/three.live"));
    g_remove(ui_path("live"));
    ui_assert_results("");
}

static void
test_selection_of_changing_files(void) {
    ui_reset();
    ui_write_file("grow/small.grow", "x");
    ui_write_file("grow/big.grow", "xxx");
    ui_search("path:/grow");
    ui_assert_results("grow|big.grow|small.grow");
    ui_activate("win.sort_by('size')");
    ui_activate("win.sort_ascending(true)");
    ui_assert_results("grow|small.grow|big.grow");
    ui_select("grow|small.grow");

    // It gets larger than the other one. The size of its folder changes as well.
    FILE *file = fopen(ui_path("grow/small.grow"), "a");
    g_assert_nonnull(file);
    fputs("xxxxx", file);
    fclose(file);
    ui_assert_results("grow|big.grow|small.grow");
    ui_assert_selection("grow|small.grow");

    // Many programs save a file this way
    ui_write_file("grow/new", "xx");
    ui_assert_results("grow|new|big.grow|small.grow");
    g_assert_cmpint(g_rename(ui_path("grow/new"), ui_path("grow/small.grow")), ==, 0);
    ui_assert_results("grow|small.grow|big.grow");
    ui_assert_selection("grow|small.grow");

    // One which is gone isn't selected anymore, not even when there's a new one with its name
    g_remove(ui_path("grow/small.grow"));
    ui_assert_results("grow|big.grow");
    ui_assert_selection("grow");
    ui_write_file("grow/small.grow", "x");
    ui_assert_results("grow|small.grow|big.grow");
    ui_assert_selection("grow");
}

static void
test_export(void) {
    static const char *names[] = {"results.csv", "results.txt", "results.efu"};
    ui_reset();
    for (uint32_t i = 0; i < G_N_ELEMENTS(names); ++i) {
        g_autofree char *path = g_build_filename(ui_get_home(), names[i], NULL);
        if (i == 0) {
            ui_press("<Control>s");
        }
        else {
            ui_activate("win.export");
        }
        ui_choose_file(path);
        ui_wait_until(g_file_test(path, G_FILE_TEST_EXISTS));
        ui_settle();
        g_autofree char *text = NULL;
        g_assert_true(g_file_get_contents(path, &text, NULL, NULL));
        g_auto(GStrv) lines = g_strsplit(text, "\n", -1);
        // A line for the columns and an empty one at the end
        g_assert_cmpint(g_strv_length(lines), ==, i == 1 ? 7 : 8);
        g_assert_nonnull(strstr(text, "Summer 2024.txt"));
        g_assert_cmpint(ui_get_num_dialogs(), ==, 0);
    }
    ui_activate("win.export");
    ui_choose_file("/proc/results.csv");
    ui_find_text(ui_dialog(), "The results could not be exported");
}

static void
test_file_list(void) {
    ui_reset();
    g_autofree char *path = g_build_filename(ui_get_home(), "list.efu", NULL);
    ui_activate("win.create_file_list");
    ui_choose_file(ui_path("docs"));
    ui_choose_file(path);
    ui_find_text(ui_dialog(), "The file list has been created");
    g_autofree char *text = NULL;
    g_assert_true(g_file_get_contents(path, &text, NULL, NULL));
    g_assert_nonnull(strstr(text, "zebra.md"));
}

// endregion
// region Dialogs

static void
test_bookmarks(void) {
    ui_reset();
    ui_search("zebra");
    ui_press("<Control>d");
    GtkWidget *dialog = ui_dialog();
    ui_fill(dialog, "Name", 0, "");
    g_assert_false(gtk_widget_get_sensitive(gtk_dialog_get_widget_for_response(GTK_DIALOG(dialog), GTK_RESPONSE_OK)));
    ui_fill(dialog, "Name", 0, "Animals");
    ui_press("Return");
    ui_wait_until(ui_get_num_dialogs() == 0);

    ui_search("song");
    ui_press("<Control>3");
    ui_press("<Control>r");
    ui_activate("win.add_bookmark");
    dialog = ui_dialog();
    ui_find_text(dialog, "Sorted by: Size, descending");
    ui_find_text(dialog, "Filter: All");
    ui_respond(dialog, GTK_RESPONSE_OK);

    // The first one only has what was asked for
    ui_activate("win.open_bookmark(uint32 0)");
    g_assert_cmpstr(get_search(), ==, "zebra");
    ui_assert_results("zebra.md");
    assert_state("search_mode", "false");
    assert_state("sort_by", "'name'");
    ui_activate("win.open_bookmark(uint32 1)");
    ui_assert_results("song.ogg");
    assert_state("search_mode", "true");
    assert_state("sort_by", "'size'");
    assert_state("sort_ascending", "false");

    ui_press("<Shift><Control>b");
    dialog = ui_dialog();
    g_autofree char *list = ui_get_list(dialog, 0, 0);
    g_assert_cmpstr(list, ==, "Animals|song");
    ui_select_list_row(dialog, 0, 0);
    ui_click_text(dialog, "Move Down");
    ui_select_list_row(dialog, 0, 0);
    ui_click_text(dialog, "Edit…");
    ui_fill(ui_dialog(), "Name", 0, "Music");
    ui_respond(ui_dialog(), GTK_RESPONSE_OK);
    g_autofree char *new_list = ui_get_list(dialog, 0, 0);
    g_assert_cmpstr(new_list, ==, "Music|Animals");
    // New windows start with one of them
    GtkWidget *combobox = ui_find_labeled(dialog, "New windows start with", 0);
    gtk_combo_box_set_active(GTK_COMBO_BOX(combobox), 3);
    ui_respond(dialog, GTK_RESPONSE_DELETE_EVENT);
    ui_activate("win.go_home");
    g_assert_cmpstr(get_search(), ==, "zebra");

    ui_activate("win.organize_bookmarks");
    dialog = ui_dialog();
    for (uint32_t i = 0; i < 2; ++i) {
        ui_select_list_row(dialog, 0, 0);
        ui_click_text(dialog, "Remove");
    }
    g_assert_false(gtk_widget_get_sensitive(ui_find_text(dialog, "Remove")));
    ui_respond(dialog, GTK_RESPONSE_DELETE_EVENT);
    ui_activate("win.go_home");
    g_assert_cmpstr(get_search(), ==, "");
}

static void
test_history(void) {
    ui_reset();
    ui_config()->enable_search_history = true;
    ui_search("zebra");
    ui_select("zebra.md");
    ui_activate("win.open");
    assert_opened("viewer ROOT/docs/deep/zebra.md\n");
    ui_search("summer");
    ui_select("Summer 2024.txt");
    ui_activate("win.open");
    assert_opened("viewer ROOT/docs/Summer 2024.txt\n");

    // Opened files
    ui_search("runcount:>0");
    ui_assert_results("Summer 2024.txt|zebra.md");

    // Ctrl+Space completes a search
    ui_press("<Control>f");
    ui_press("<Control>a");
    ui_type("ze");
    ui_press("<Control>space");
    g_assert_cmpstr(get_search(), ==, "zebra");

    ui_press("<Control>h");
    GtkWidget *dialog = ui_dialog();
    g_autofree char *list = ui_get_list(dialog, 0, 0);
    g_assert_cmpstr(list, ==, "summer|zebra");
    ui_select_list_row(dialog, 0, 0);
    ui_click_text(dialog, "Open");
    g_assert_cmpstr(get_search(), ==, "summer");

    ui_press("<Shift><Control>h");
    dialog = ui_dialog();
    ui_select_list_row(dialog, 0, 1);
    ui_click_text(dialog, "Remove");
    ui_click_text(dialog, "Remove All");
    g_autofree char *empty_list = ui_get_list(dialog, 0, 0);
    g_assert_cmpstr(empty_list, ==, "");
    ui_click_text(dialog, "Show Them");
    g_assert_cmpstr(get_search(), ==, "runcount:>0");
    assert_state("sort_by", "'last-run'");
    ui_wait_until(fsearch_application_window_get_num_rows(ui_window()) == 2);
    ui_activate("win.show_history");
    ui_click_text(ui_dialog(), "Forget Them");
    ui_reset();
    ui_search("runcount:>0");
    ui_assert_results("");
    ui_config()->enable_search_history = false;
}

static void
test_add_filter(void) {
    ui_reset();
    const guint num_filters = fsearch_filter_manager_get_num_filters(ui_config()->filters);
    ui_search("s*.*");
    ui_activate("win.add_filter");
    GtkWidget *dialog = ui_dialog();
    GtkWidget *ok_button = ui_find_text(dialog, "OK");
    // It needs a name
    g_assert_false(gtk_widget_get_sensitive(ok_button));
    ui_fill(dialog, "Name:", 0, "With S");
    g_assert_true(gtk_widget_get_sensitive(ok_button));
    ui_fill(dialog, "Macro:", 0, "not:allowed");
    g_assert_false(gtk_widget_get_sensitive(ok_button));
    ui_fill(dialog, "Name:", 0, "With an S");
    g_assert_false(gtk_widget_get_sensitive(ok_button));
    ui_fill(dialog, "Macro:", 0, "esses");
    ui_click_text(dialog, "OK");
    g_assert_cmpint(ui_get_num_dialogs(), ==, 0);
    g_assert_cmpint(fsearch_filter_manager_get_num_filters(ui_config()->filters), ==, num_filters + 1);

    ui_search("");
    g_autofree char *action = g_strdup_printf("win.filter(%u)", num_filters);
    ui_activate(action);
    ui_assert_results("song.ogg|Summer 2024.txt");
    ui_activate("win.filter(0)");
    ui_search("esses: ogg");
    ui_assert_results("song.ogg");

    // Changed in the options, and then removed
    ui_press("<Shift><Control>f");
    dialog = ui_dialog();
    GtkWidget *page = ui_find(dialog, g_type_from_name("FsearchFilterPreferencesWidget"), 0);
    ui_select_list_row(page, 0, (int)num_filters);
    gtk_button_clicked(GTK_BUTTON(ui_find_tooltip(page, "Edit selected filter")));
    GtkWidget *editor = ui_dialog();
    g_assert_true(editor != dialog);
    ui_fill(editor, "Macro:", 0, "es");
    ui_click_text(editor, "OK");
    // Nothing happens with Cancel
    ui_select_list_row(page, 0, (int)num_filters);
    gtk_button_clicked(GTK_BUTTON(ui_find_tooltip(page, "Edit selected filter")));
    ui_fill(ui_dialog(), "Name:", 0, "Something else");
    ui_click_text(ui_dialog(), "Cancel");
    ui_respond(dialog, GTK_RESPONSE_OK);
    ui_search("es: ogg");
    ui_assert_results("song.ogg");
    g_autoptr(FsearchFilter) filter = fsearch_filter_manager_get_filter(ui_config()->filters, num_filters);
    g_assert_cmpstr(filter->name, ==, "With an S");

    ui_activate("app.preferences(uint32 1)");
    dialog = ui_dialog();
    page = ui_find(dialog, g_type_from_name("FsearchFilterPreferencesWidget"), 0);
    ui_select_list_row(page, 0, (int)num_filters);
    gtk_button_clicked(GTK_BUTTON(ui_find_tooltip(page, "Remove selected filter")));
    ui_respond(dialog, GTK_RESPONSE_OK);
    g_assert_cmpint(fsearch_filter_manager_get_num_filters(ui_config()->filters), ==, num_filters);
}

static void
test_advanced_search(void) {
    static const struct {
        const char *label;
        uint32_t idx;
        const char *text;
        const char *results;
    } fields[] = {
        {"All these words:", 0, "txt summer", "Summer 2024.txt"},
        {"This exact phrase:", 0, "mer 20", "Summer 2024.txt"},
        {"Any of these words:", 0, "zebra song", "song.ogg|zebra.md"},
        {"None of these words:", 0, "txt docs deep music files", "song.ogg|zebra.md"},
        {"Extension:", 0, "ogg", "song.ogg"},
        {"Matches this regular expression:", 0, "^[a-b]\\.", "a.txt|b.txt"},
        {"File name length:", 0, "15", "ROOT|Summer 2024.txt"},
        {"A word or phrase in the file:", 0, "holidays", "Summer 2024.txt"},
        {"Folders with this name of a child:", 0, "zebra.md", "deep"},
        {"Folders with this many files:", 0, "4", "docs"},
    };
    for (uint32_t i = 0; i < G_N_ELEMENTS(fields); ++i) {
        ui_reset();
        ui_search("");
        ui_activate("win.advanced_search");
        ui_fill(ui_dialog(), fields[i].label, fields[i].idx, fields[i].text);
        ui_click_text(ui_dialog(), "OK");
        g_test_message("%s", get_search());
        ui_assert_results(fields[i].results);
    }

    // Ranges
    ui_reset();
    ui_search("");
    ui_activate("win.advanced_search");
    GtkWidget *dialog = ui_dialog();
    ui_fill(dialog, "Size:", 0, "2");
    ui_fill(dialog, "Size:", 1, "8");
    gtk_combo_box_set_active(GTK_COMBO_BOX(ui_find_labeled(dialog, "Size:", 2)), 0);
    ui_click_text(dialog, "OK");
    g_test_message("%s", get_search());
    ui_assert_results("b.txt|c.txt|Summer 2024.txt");

    // A folder with and without what's below it
    for (uint32_t i = 0; i < 2; ++i) {
        ui_reset();
        ui_activate("win.advanced_search");
        dialog = ui_dialog();
        g_assert_cmpstr(gtk_entry_get_text(GTK_ENTRY(ui_find_labeled(dialog, "All these words:", 0))), ==, "file:");
        ui_click_text(dialog, "Browse…");
        ui_choose_file(ui_path("docs"));
        g_assert_cmpstr(gtk_entry_get_text(GTK_ENTRY(ui_find_labeled(dialog, "Located in:", 0))), ==, ui_path("docs"));
        if (i == 1) {
            ui_click_text(dialog, "Include subfolders");
        }
        ui_click_text(dialog, "OK");
        ui_assert_results(i == 0 ? "a.txt|b.txt|c.txt|Summer 2024.txt|zebra.md" : "a.txt|b.txt|c.txt|Summer 2024.txt");
    }

    // The options of the search
    ui_reset();
    ui_activate("win.advanced_search");
    dialog = ui_dialog();
    ui_fill(dialog, "All these words:", 0, "summer");
    ui_click_text(dialog, "Match case");
    ui_click_text(dialog, "OK");
    ui_assert_results("");
    assert_state("match_case", "true");
}

static void
test_help(void) {
    static const struct {
        const char *action;
        const char *expected;
    } actions[] = {
        {"app.website", "browser https://"},
        {"app.bug_report", "browser https://"},
        {"app.regex_help", "browser https://"},
        {"app.search_syntax_help", "browser help:lsearch/search_syntax"},
        {"app.help", "browser help:lsearch"},
    };
    ui_reset();
    for (uint32_t i = 0; i < G_N_ELEMENTS(actions); ++i) {
        ui_activate(actions[i].action);
        g_autofree char *opened = ui_get_opened();
        g_assert_true(g_str_has_prefix(opened, actions[i].expected));
    }
    ui_press("<Control>F1");
    ui_respond(ui_dialog(), GTK_RESPONSE_CANCEL);
}

// endregion
// region Options

typedef struct {
    bool change;
    GString *values;
} OptionsContext;

// Everything in the options which isn't a list
static void
visit_options(GtkWidget *widget, gpointer user_data) {
    OptionsContext *ctx = user_data;
    if (GTK_IS_COMBO_BOX(widget)) {
        GtkComboBox *combobox = GTK_COMBO_BOX(widget);
        const int num_choices = gtk_tree_model_iter_n_children(gtk_combo_box_get_model(combobox), NULL);
        if (ctx->change) {
            gtk_combo_box_set_active(combobox, gtk_combo_box_get_active(combobox) == num_choices - 1 ? 0 : num_choices - 1);
        }
        g_autofree char *text = gtk_combo_box_get_has_entry(combobox)
                                  ? g_strdup(gtk_entry_get_text(GTK_ENTRY(gtk_bin_get_child(GTK_BIN(combobox)))))
                                  : gtk_combo_box_text_get_active_text(GTK_COMBO_BOX_TEXT(combobox));
        g_string_append_printf(ctx->values, "choice: %s\n", text);
        return;
    }
    if (GTK_IS_CHECK_BUTTON(widget)) {
        GtkToggleButton *button = GTK_TOGGLE_BUTTON(widget);
        if (ctx->change) {
            gtk_toggle_button_set_active(button, !gtk_toggle_button_get_active(button));
        }
        g_autofree char *text = ui_get_text(widget);
        g_string_append_printf(ctx->values, "%s: %d\n", text, gtk_toggle_button_get_active(button));
        return;
    }
    if (GTK_IS_CONTAINER(widget) && !GTK_IS_REVEALER(widget)) {
        gtk_container_foreach(GTK_CONTAINER(widget), visit_options, user_data);
    }
}

static char *
get_options(GtkWidget *dialog, bool change) {
    OptionsContext ctx = {.change = change, .values = g_string_new(NULL)};
    visit_options(ui_find(dialog, GTK_TYPE_STACK, 0), &ctx);
    return g_string_free(ctx.values, FALSE);
}

static void
test_options(void) {
    ui_reset();
    ui_press("<Control>p");
    GtkWidget *dialog = ui_dialog();
    GtkWidget *apply_button = ui_find_text(dialog, "Apply");
    g_assert_false(gtk_widget_get_sensitive(apply_button));
    g_autofree char *before = get_options(dialog, false);
    g_autofree char *changed = get_options(dialog, true);
    g_assert_cmpstr(before, !=, changed);
    g_assert_true(gtk_widget_get_sensitive(apply_button));

    // Nothing happens with Cancel
    ui_click_text(dialog, "Cancel");
    ui_activate("app.preferences(uint32 0)");
    dialog = ui_dialog();
    g_autofree char *after_cancel = get_options(dialog, false);
    g_assert_cmpstr(after_cancel, ==, before);

    // Everything stays with Apply
    g_free(get_options(dialog, true));
    ui_click_text(dialog, "Apply");
    g_assert_false(gtk_widget_get_sensitive(ui_find_text(dialog, "Apply")));
    g_autofree char *after_apply = get_options(dialog, false);
    g_assert_cmpstr(after_apply, ==, changed);
    ui_click_text(dialog, "Cancel");
    ui_activate("app.preferences(uint32 0)");
    dialog = ui_dialog();
    g_autofree char *after_reopen = get_options(dialog, false);
    g_assert_cmpstr(after_reopen, ==, changed);

    // Also in the file
    FsearchConfig *config = g_new0(FsearchConfig, 1);
    g_assert_true(config_load(config));
    const FsearchConfigCompareResult diff = config_cmp(ui_config(), config);
    g_assert_false(diff.database_config_changed || diff.listview_config_changed || diff.search_config_changed);
    config_free(config);

    // And back. Not every page has the button, it's hidden on the others.
    GtkWidget *pages = ui_find(dialog, GTK_TYPE_TREE_VIEW, 0);
    GtkTreePath *path = gtk_tree_path_new_first();
    gtk_tree_view_set_cursor(GTK_TREE_VIEW(pages), path, NULL, FALSE);
    gtk_tree_path_free(path);
    for (uint32_t i = 0; i < 14; ++i) {
        ui_settle();
        GtkWidget *tab = ui_find(dialog, GTK_TYPE_NOTEBOOK, 0);
        g_test_message("%s", gtk_label_get_text(GTK_LABEL(ui_find(tab, GTK_TYPE_LABEL, 0))));
        GtkWidget *button = ui_find(dialog, GTK_TYPE_STACK, 0);
        button = gtk_widget_get_parent(button);
        g_autoptr(GList) children = gtk_container_get_children(GTK_CONTAINER(button));
        GtkWidget *restore_button = g_list_last(children)->data;
        if (gtk_widget_get_visible(restore_button)) {
            gtk_button_clicked(GTK_BUTTON(restore_button));
        }
        GtkTreeSelection *selection = gtk_tree_view_get_selection(GTK_TREE_VIEW(pages));
        GtkTreeModel *model = NULL;
        GtkTreeIter iter = {};
        g_assert_true(gtk_tree_selection_get_selected(selection, &model, &iter));
        path = gtk_tree_model_get_path(model, &iter);
        gtk_tree_path_down(path);
        if (!gtk_tree_model_get_iter(model, &iter, path)) {
            gtk_tree_path_up(path);
            gtk_tree_path_next(path);
            if (!gtk_tree_model_get_iter(model, &iter, path) && gtk_tree_path_get_depth(path) > 1) {
                gtk_tree_path_up(path);
                gtk_tree_path_next(path);
            }
        }
        if (gtk_tree_model_get_iter(model, &iter, path)) {
            gtk_tree_view_set_cursor(GTK_TREE_VIEW(pages), path, NULL, FALSE);
        }
        gtk_tree_path_free(path);
    }
    GtkWidget *hidden = ui_find_text(dialog, "Exclude hidden files and folders");
    gtk_button_clicked(GTK_BUTTON(hidden));
    g_autofree char *after_restore = get_options(dialog, false);
    g_assert_cmpstr(after_restore, ==, before);
    ui_click_text(dialog, "OK");
    ui_reset();
    ui_assert_results(ALL_FILES);
}

static void
test_folders(void) {
    ui_reset();
    g_autofree char *other = g_build_filename(ui_get_home(), "other", NULL);
    g_autofree char *other_file = g_build_filename(other, "elsewhere.txt", NULL);
    g_assert_cmpint(g_mkdir(other, 0700), ==, 0);
    g_assert_true(g_file_set_contents(other_file, "x", -1, NULL));

    ui_activate("app.preferences(uint32 2)");
    GtkWidget *dialog = ui_dialog();
    GtkWidget *add_button = ui_find_tooltip(dialog, "Add folder to database");
    gtk_button_clicked(GTK_BUTTON(add_button));
    ui_choose_file(other);
    ui_click_text(dialog, "OK");
    ui_assert_results("a.txt|b.txt|c.txt|elsewhere.txt|song.ogg|Summer 2024.txt|zebra.md");

    // Exclude one of them
    ui_activate("app.preferences(uint32 2)");
    dialog = ui_dialog();
    GtkWidget *pattern = ui_find_labeled(dialog, "Include only these files:", 0);
    gtk_entry_set_text(GTK_ENTRY(pattern), "*.txt");
    ui_click_text(dialog, "Apply");
    ui_assert_results("a.txt|b.txt|c.txt|elsewhere.txt|Summer 2024.txt");
    gtk_entry_set_text(GTK_ENTRY(pattern), "");
    ui_click_text(dialog, "OK");
    ui_assert_results("a.txt|b.txt|c.txt|elsewhere.txt|song.ogg|Summer 2024.txt|zebra.md");

    ui_activate("app.preferences(uint32 2)");
    dialog = ui_dialog();
    GtkWidget *remove_button = ui_find_tooltip(dialog, "Remove selected row");
    GtkWidget *page = gtk_widget_get_parent(gtk_widget_get_parent(remove_button));
    g_autofree char *folders = ui_get_list(page, 0, 1);
    g_test_message("%s", folders);
    ui_select_list_row(page, 0, 1);
    gtk_button_clicked(GTK_BUTTON(remove_button));
    ui_click_text(dialog, "OK");
    ui_assert_results(ALL_FILES);
}

static GtkCellRenderer *
get_renderer(GtkWidget *view, int column) {
    g_autoptr(GList) renderers =
        gtk_cell_layout_get_cells(GTK_CELL_LAYOUT(gtk_tree_view_get_column(GTK_TREE_VIEW(view), column)));
    return renderers->data;
}

static GtkWidget *
find_list(GtkWidget *dialog, const char *last_column) {
    for (uint32_t i = 0;; ++i) {
        GtkWidget *view = ui_find(dialog, GTK_TYPE_TREE_VIEW, i);
        g_assert_nonnull(view);
        const int num_columns = (int)gtk_tree_view_get_n_columns(GTK_TREE_VIEW(view));
        for (int c = 0; c < num_columns; ++c) {
            GtkTreeViewColumn *column = gtk_tree_view_get_column(GTK_TREE_VIEW(view), c);
            if (g_strcmp0(gtk_tree_view_column_get_title(column), last_column) == 0) {
                return view;
            }
        }
    }
}

static void
test_shortcuts(void) {
    ui_reset();
    ui_activate("app.preferences(uint32 0)");
    GtkWidget *dialog = ui_dialog();
    GtkWidget *shortcuts = find_list(dialog, "Action");
    // The third one exits
    g_signal_emit_by_name(get_renderer(shortcuts, 1), "accel-edited", "4", GDK_KEY_j, GDK_CONTROL_MASK, 0);
    // A letter alone is needed for the search
    g_signal_emit_by_name(get_renderer(shortcuts, 1), "accel-edited", "5", GDK_KEY_k, 0, 0);
    ui_find_text(dialog, "“K” has another use. Try it together with Ctrl or Alt.");

    GtkWidget *commands = find_list(dialog, "Command");
    ui_click_text(gtk_widget_get_parent(ui_find_text(dialog, "Move Up")), "Add");
    g_autofree char *command = g_strdup_printf("%s/opener ran {name} in {folder}", ui_get_home());
    g_signal_emit_by_name(get_renderer(commands, 0), "edited", "0", "Run _it");
    g_signal_emit_by_name(get_renderer(commands, 1), "edited", "0", command);
    g_signal_emit_by_name(get_renderer(commands, 2), "accel-edited", "0", GDK_KEY_g, GDK_CONTROL_MASK, 0);
    ui_click_text(dialog, "OK");

    ui_search("summer");
    ui_press("<Control>i");
    assert_state("match_case", "false");
    ui_press("<Control>j");
    assert_state("match_case", "true");
    ui_press("<Control>j");
    ui_select("Summer 2024.txt");
    ui_press("<Control>g");
    assert_opened("ran Summer 2024.txt in ROOT/docs\n");

    ui_activate("app.preferences(uint32 0)");
    dialog = ui_dialog();
    ui_click_text(dialog, "Reset All");
    ui_select_list_row(gtk_widget_get_parent(find_list(dialog, "Command")), 0, 0);
    ui_click_text(gtk_widget_get_parent(ui_find_text(dialog, "Move Up")), "Remove");
    ui_click_text(dialog, "OK");
    ui_press("<Control>i");
    assert_state("match_case", "true");
}

// endregion
// region View

static int
get_width(void) {
    int width = 0;
    gtk_window_get_size(GTK_WINDOW(ui_window()), &width, NULL);
    return width;
}

static void
test_columns(void) {
    static const char *columns[] = {"path", "type", "extension", "size", "modified", "runs", "last-run"};
    ui_reset();
    for (uint32_t i = 0; i < G_N_ELEMENTS(columns); ++i) {
        g_autofree char *action = g_strdup_printf("win.show_%s_column", columns[i]);
        g_autofree char *before = get_state(action + 4);
        uint32_t num_visible[2] = {0};
        for (uint32_t step = 0; step < 2; ++step) {
            ui_activate(action);
            for (const GList *c = fsearch_list_view_get_columns(list_view()); c; c = c->next) {
                num_visible[step] += ((const FsearchListViewColumn *)c->data)->visible;
            }
        }
        g_assert_cmpint(ABS((int)num_visible[0] - (int)num_visible[1]), ==, 1);
        assert_state(action + 4, before);
    }
    // These aren't indexed
    g_assert_false(ui_is_enabled("win.show_created_column"));
    g_assert_false(ui_is_enabled("win.show_owner_column"));
    ui_activate("win.sort_by('owner')");
    assert_state("sort_by", "'name'");

    FsearchListViewColumn *name = fsearch_list_view_get_first_column_for_type(list_view(), DATABASE_INDEX_PROPERTY_NAME);
    fsearch_list_view_column_set_width(list_view(), name, 600);
    ui_activate("win.size_columns_to_fit");
    g_assert_cmpint(name->width, <, 400);
    ui_activate("win.show_size_column");
    assert_state("show_size_column", "false");
    ui_activate("win.reset_columns");
    assert_state("show_size_column", "true");
}

static void
test_view(void) {
    static const char *toggles[] = {"show_statusbar", "show_filter", "show_preview_pane", "show_search_button"};
    ui_reset();
    for (uint32_t i = 0; i < G_N_ELEMENTS(toggles); ++i) {
        g_autofree char *action = g_strconcat("win.", toggles[i], NULL);
        g_autofree char *before = get_state(toggles[i]);
        ui_activate(action);
        g_autofree char *after = get_state(toggles[i]);
        g_assert_cmpstr(before, !=, after);
        ui_select("Summer 2024.txt");
        ui_activate(action);
        assert_state(toggles[i], before);
    }

    // Thumbnails
    ui_press("<Shift><Control>1");
    g_assert_cmpint(fsearch_list_view_get_image_size(list_view()), ==, 256);
    ui_press("<Control><Alt>minus");
    g_assert_cmpint(fsearch_list_view_get_image_size(list_view()), ==, 128);
    ui_press("Home");
    ui_press("Right");
    ui_assert_selection("b.txt");
    ui_press("Return");
    assert_opened("viewer ROOT/docs/b.txt\n");
    ui_press("<Shift><Control>6");
    g_assert_cmpint(fsearch_list_view_get_image_size(list_view()), ==, 0);

    // Zoom
    int width = 0;
    int height = 0;
    fsearch_list_view_get_full_size(list_view(), &width, &height);
    int zoomed_height = 0;
    for (uint32_t i = 0; i < 4; ++i) {
        ui_press("<Control>plus");
    }
    fsearch_list_view_get_full_size(list_view(), &width, &zoomed_height);
    g_assert_cmpint(zoomed_height, >, height);
    ui_press("<Control>0");
    fsearch_list_view_get_full_size(list_view(), &width, &zoomed_height);
    g_assert_cmpint(zoomed_height, ==, height);
}

static void
test_window_size(void) {
    static const int widths[] = {512, 640, 768};
    ui_reset();
    for (uint32_t i = 0; i < G_N_ELEMENTS(widths); ++i) {
        g_autofree char *accel = g_strdup_printf("<Alt>%u", i + 1);
        ui_press(accel);
        ui_wait_until(get_width() == widths[i]);
    }
    ui_press("<Alt>4");
    ui_wait_until(get_width() != widths[2]);
    int width = 0;
    int list_height = 0;
    fsearch_list_view_get_full_size(list_view(), &width, &list_height);
    ui_wait_until(gtk_widget_get_allocated_height(GTK_WIDGET(list_view())) >= list_height);
}

static GdkWindowState
get_window_state(void) {
    return gdk_window_get_state(gtk_widget_get_window(GTK_WIDGET(ui_window())));
}

// GDK doesn't know about it
static bool
is_on_top(void) {
    GdkAtom type = GDK_NONE;
    gint length = 0;
    guchar *data = NULL;
    if (!gdk_property_get(gtk_widget_get_window(GTK_WIDGET(ui_window())),
                          gdk_atom_intern("_NET_WM_STATE", FALSE),
                          gdk_atom_intern("ATOM", FALSE),
                          0,
                          1024,
                          FALSE,
                          &type,
                          NULL,
                          &length,
                          &data)) {
        return false;
    }
    bool res = false;
    for (gint i = 0; i < length / (gint)sizeof(GdkAtom); ++i) {
        res |= ((GdkAtom *)data)[i] == gdk_atom_intern("_NET_WM_STATE_ABOVE", FALSE);
    }
    g_free(data);
    return res;
}

static void
test_window_manager(void) {
    if (!g_getenv("LSEARCH_TEST_WINDOW_MANAGER")) {
        g_test_skip("needs Openbox");
        return;
    }
    ui_reset();
    ui_press("<Alt>2");
    ui_wait_until(get_width() == 640);

    ui_press("F11");
    ui_wait_until(get_window_state() & GDK_WINDOW_STATE_FULLSCREEN);
    ui_wait_until(get_width() == 1280);
    ui_press("F11");
    ui_wait_until(!(get_window_state() & GDK_WINDOW_STATE_FULLSCREEN));
    ui_wait_until(get_width() == 640);

    ui_press("<Control>t");
    ui_wait_until(is_on_top());
    assert_state("on_top", "1");
    ui_press("<Control>t");
    ui_wait_until(!is_on_top());
    // Only while there's a search
    ui_activate("win.on_top(2)");
    ui_wait_until(is_on_top());
    ui_search("");
    ui_wait_until(!is_on_top());
    ui_activate("win.on_top(0)");

    // Window size leaves the maximized state
    gtk_window_maximize(GTK_WINDOW(ui_window()));
    ui_wait_until(get_window_state() & GDK_WINDOW_STATE_MAXIMIZED);
    ui_press("<Alt>3");
    ui_wait_until(get_width() == 768);
    g_assert_false(get_window_state() & GDK_WINDOW_STATE_MAXIMIZED);
}

static void
test_after_open(void) {
    if (!g_getenv("LSEARCH_TEST_WINDOW_MANAGER")) {
        g_test_skip("needs Openbox");
        return;
    }
    // The window gets out of the way after a file was opened, and also after Open Path with a file manager
    ui_reset();
    ui_config()->action_after_file_open = ACTION_AFTER_OPEN_MINIMIZE;
    ui_config()->action_after_file_open_keyboard = true;
    for (uint32_t i = 0; i < 2; ++i) {
        ui_select("a.txt");
        if (i == 1) {
            ui_start_file_manager();
        }
        ui_activate(i == 0 ? "win.open" : "win.open_folder");
        g_free(ui_get_opened());
        ui_wait_until(get_window_state() & GDK_WINDOW_STATE_ICONIFIED);
        gtk_window_deiconify(GTK_WINDOW(ui_window()));
        ui_wait_until(!(get_window_state() & GDK_WINDOW_STATE_ICONIFIED));
    }
    ui_stop_file_manager();
    ui_config()->action_after_file_open = ACTION_AFTER_OPEN_NOTHING;
}

static void
test_window_size_is_remembered(void) {
    if (!g_getenv("LSEARCH_TEST_WINDOW_MANAGER")) {
        g_test_skip("needs Openbox");
        return;
    }
    // The size of a window which fills the screen isn't the one to start with the next time
    ui_reset();
    ui_press("<Alt>2");
    ui_wait_until(get_width() == 640);
    for (uint32_t i = 0; i < 2; ++i) {
        // Nobody is faster than this
        const gint64 end = g_get_monotonic_time() + G_USEC_PER_SEC / 2;
        ui_wait_until(g_get_monotonic_time() > end);
        if (i == 0) {
            gtk_window_maximize(GTK_WINDOW(ui_window()));
        }
        else {
            ui_press("F11");
        }
        ui_wait_until(get_width() > 1000);
        fsearch_application_window_prepare_shutdown(ui_window());
        g_assert_cmpint(ui_config()->window_width, ==, 640);
        gtk_window_unmaximize(GTK_WINDOW(ui_window()));
        gtk_window_unfullscreen(GTK_WINDOW(ui_window()));
        ui_wait_until(get_width() == 640);
    }
}

static void
test_preview_pane(void) {
    ui_reset();
    ui_press("<Alt>p");
    assert_state("show_preview_pane", "true");
    ui_select("Summer 2024.txt");
    ui_wait_until(ui_find(GTK_WIDGET(ui_window()), GTK_TYPE_TEXT_VIEW, 0) != NULL);
    GtkTextBuffer *buffer =
        gtk_text_view_get_buffer(GTK_TEXT_VIEW(ui_find(GTK_WIDGET(ui_window()), GTK_TYPE_TEXT_VIEW, 0)));
    ui_wait_until(gtk_text_buffer_get_char_count(buffer) == strlen("holidays"));
    ui_select("song.ogg");
    ui_select("a.txt|b.txt");
    ui_press("<Alt>p");
    assert_state("show_preview_pane", "false");
}

static void
test_windows(void) {
    GApplication *app = G_APPLICATION(FSEARCH_APPLICATION_DEFAULT);
    ui_reset();
    FsearchApplicationWindow *first = ui_window();
    ui_press("<Control>n");
    ui_wait_until(g_list_length(gtk_application_get_windows(GTK_APPLICATION(app))) == 2);
    ui_settle();
    FsearchApplicationWindow *second = NULL;
    for (GList *w = gtk_application_get_windows(GTK_APPLICATION(app)); w; w = w->next) {
        second = w->data == first ? second : w->data;
    }
    g_assert_true(second != first);
    gtk_entry_set_text(fsearch_application_window_get_search_entry(second), "zebra");
    ui_settle();
    ui_wait_until(fsearch_application_window_get_num_rows(second) == 1);
    g_assert_cmpint(fsearch_application_window_get_num_rows(first), ==, 6);

    // The options are for both of them, and only these are windows of the app
    ui_activate("app.preferences(uint32 0)");
    GtkWidget *dialog = ui_dialog();
    for (GList *w = gtk_application_get_windows(GTK_APPLICATION(app)); w; w = w->next) {
        g_assert_true(FSEARCH_IS_APPLICATION_WINDOW(w->data));
    }
    ui_click_text(dialog, "Show binary units");
    ui_click_text(dialog, "Full row select");
    ui_click_text(dialog, "OK");

    g_action_group_activate_action(G_ACTION_GROUP(second), "close_window", NULL);
    ui_wait_until(g_list_length(gtk_application_get_windows(GTK_APPLICATION(app))) == 1);
    g_assert_true(ui_window() == first);
    ui_assert_results(ALL_FILES);
}

static void
on_process_finished(GObject *process, GAsyncResult *result, gpointer user_data) {
    *(bool *)user_data = g_subprocess_wait_finish(G_SUBPROCESS(process), result, NULL);
}

static uint32_t
get_num_windows(void) {
    return g_list_length(gtk_application_get_windows(GTK_APPLICATION(FSEARCH_APPLICATION_DEFAULT)));
}

// Starts the program, which hands over to the one that runs already
static void
start_app(const char *arg1, const char *arg2) {
    const char *app = g_getenv("LSEARCH_TEST_APP");
    g_assert_nonnull(app);
    const char *argv[] = {app, arg1, arg2, NULL};
    g_autoptr(GError) error = NULL;
    g_autoptr(GSubprocess) process = g_subprocess_newv(argv, G_SUBPROCESS_FLAGS_NONE, &error);
    g_assert_no_error(error);
    bool is_done = false;
    g_subprocess_wait_async(process, NULL, on_process_finished, &is_done);
    ui_wait_until(is_done);
    g_assert_true(g_subprocess_get_if_exited(process));
    g_assert_cmpint(g_subprocess_get_exit_status(process), ==, 0);
    ui_settle();
}

static void
test_command_line(void) {
    GtkApplication *app = GTK_APPLICATION(FSEARCH_APPLICATION_DEFAULT);
    ui_reset();
    start_app("--search", "zebra");
    g_assert_cmpint(get_num_windows(), ==, 1);
    g_assert_cmpstr(get_search(), ==, "zebra");
    ui_assert_results("zebra.md");
    start_app("--search=song", NULL);
    ui_assert_results("song.ogg");

    start_app("--new-window", "--search=summer");
    g_assert_cmpint(get_num_windows(), ==, 2);
    uint32_t num_rows = 0;
    for (GList *w = gtk_application_get_windows(app); w; w = w->next) {
        ui_wait_until(fsearch_application_window_get_num_rows(w->data) == 1);
        g_autoptr(FsearchDatabaseEntryInfo) info = fsearch_application_window_get_entry_info_for_row(w->data, 0);
        num_rows += strcmp(fsearch_database_entry_info_get_name(info)->str, "Summer 2024.txt") == 0;
    }
    g_assert_cmpint(num_rows, ==, 1);

    // Closing a window frees it, and nothing uses it afterwards
    GtkWidget *closed_window = GTK_WIDGET(ui_window());
    g_object_add_weak_pointer(G_OBJECT(closed_window), (gpointer *)&closed_window);
    gtk_widget_destroy(closed_window);
    ui_wait_until(!closed_window);
    ui_search("song");
    ui_assert_results("song.ogg");
    ui_reset();

    start_app("--preferences", NULL);
    g_assert_cmpstr(gtk_window_get_title(GTK_WINDOW(ui_dialog())), ==, "LSearch Options");
    ui_reset();
    ui_write_file("docs/later.new", "x");
    start_app("--update-database", NULL);
    ui_search("*.new");
    ui_assert_results("later.new");
    g_remove(ui_path("docs/later.new"));
    ui_assert_results("");

    // Without a window, like at the start
    g_application_hold(G_APPLICATION(app));
    ui_activate("win.close_window");
    g_assert_cmpint(get_num_windows(), ==, 0);
    start_app("--preferences", NULL);
    g_assert_cmpint(get_num_windows(), ==, 1);
    g_assert_cmpstr(gtk_window_get_title(GTK_WINDOW(ui_dialog())), ==, "LSearch Options");
    g_application_release(G_APPLICATION(app));
}

// endregion
// region Menus

static bool
is_known_action(const char *action, GVariant *target) {
    GActionGroup *group = g_str_has_prefix(action, "win.") ? G_ACTION_GROUP(ui_window())
                                                           : G_ACTION_GROUP(FSEARCH_APPLICATION_DEFAULT);
    const char *name = action + 4;
    if (!g_action_group_has_action(group, name)) {
        return false;
    }
    const GVariantType *type = g_action_group_get_action_parameter_type(group, name);
    return type ? target && g_variant_is_of_type(target, type) : !target;
}

static uint32_t
check_menu(GMenuModel *menu) {
    uint32_t num_items = 0;
    for (int i = 0; i < g_menu_model_get_n_items(menu); ++i) {
        g_autofree char *action = NULL;
        if (g_menu_model_get_item_attribute(menu, i, G_MENU_ATTRIBUTE_ACTION, "s", &action)) {
            g_autoptr(GVariant) target = g_menu_model_get_item_attribute_value(menu, i, G_MENU_ATTRIBUTE_TARGET, NULL);
            ++num_items;
            if (strcmp(action, "win.show_name_column") != 0 && !is_known_action(action, target)) {
                g_error("the menu item for %s doesn't work", action);
            }
        }
        for (uint32_t l = 0; l < 2; ++l) {
            g_autoptr(GMenuModel) link = g_menu_model_get_item_link(menu, i, l == 0 ? G_MENU_LINK_SECTION : G_MENU_LINK_SUBMENU);
            num_items += link ? check_menu(link) : 0;
        }
    }
    return num_items;
}

static void
test_menus(void) {
    static const char *menus[] = {
        "fsearch_main_menu",
        "fsearch_listview_popup_menu",
        "fsearch_listview_background_popup_menu",
        "fsearch_listview_column_popup_menu",
    };
    ui_reset();
    g_autoptr(GtkBuilder) builder = gtk_builder_new_from_resource("/io/github/cboxdoerfer/fsearch/ui/menus.ui");
    for (uint32_t i = 0; i < G_N_ELEMENTS(menus); ++i) {
        GObject *menu = gtk_builder_get_object(builder, menus[i]);
        g_assert_true(G_IS_MENU_MODEL(menu));
        g_assert_cmpint(check_menu(G_MENU_MODEL(menu)), >, 5);
    }

    uint32_t num_shortcuts = 0;
    const FsearchShortcut *shortcuts = fsearch_shortcuts_get_all(&num_shortcuts);
    for (uint32_t i = 0; i < num_shortcuts; ++i) {
        g_autofree char *action = NULL;
        g_autoptr(GVariant) target = NULL;
        g_assert_true(g_action_parse_detailed_name(shortcuts[i].action, &action, &target, NULL));
        if (!is_known_action(action, target)) {
            g_error("the shortcut for %s doesn't work", shortcuts[i].action);
        }
    }
}

static GtkWidget *
find_popup(void) {
    g_autoptr(GList) windows = gtk_window_list_toplevels();
    for (GList *w = windows; w; w = w->next) {
        GtkWidget *child = gtk_bin_get_child(GTK_BIN(w->data));
        if (child && GTK_IS_MENU(child) && gtk_widget_get_mapped(child)) {
            return child;
        }
    }
    return NULL;
}

static void
test_popup_menus(void) {
    ui_reset();
    ui_click_row(1, GDK_BUTTON_SECONDARY, 1, 0);
    ui_assert_selection("b.txt");
    ui_wait_until(find_popup() != NULL);
    GtkWidget *menu = find_popup();
    ui_click_text(menu, "Copy Name to Clipboard");
    gtk_menu_popdown(GTK_MENU(menu));
    assert_clipboard("UTF8_STRING", "b.txt");

    double x = 0;
    double y = 0;
    ui_get_row_position(5, &x, &y);
    ui_click_at(GTK_WIDGET(list_view()), 200, y + 80, GDK_BUTTON_SECONDARY, 1, 0);
    ui_wait_until(find_popup() != NULL);
    menu = find_popup();
    ui_find_text(menu, "Refresh");
    gtk_menu_popdown(GTK_MENU(menu));
    ui_settle();

    FsearchListViewColumn *column = fsearch_list_view_get_columns(list_view())->data;
    ui_click_at(column->button, 10, 10, GDK_BUTTON_SECONDARY, 1, 0);
    ui_wait_until(find_popup() != NULL);
    menu = find_popup();
    ui_find_text(menu, "Path");
    gtk_menu_popdown(GTK_MENU(menu));
    ui_settle();
}

// endregion

int
main(int argc, char *argv[]) {
    g_test_add_func("/search/start", test_start);
    g_test_add_func("/search/typing", test_typing);
    g_test_add_func("/search/options", test_search_options);
    g_test_add_func("/search/filters", test_filters);
    g_test_add_func("/search/sorting", test_sorting);
    g_test_add_func("/search/search_button", test_search_button);
    g_test_add_func("/search/navigation", test_navigation);
    g_test_add_func("/open/selection", test_selection);
    g_test_add_func("/open/open", test_open);
    g_test_add_func("/open/many", test_open_many);
    g_test_add_func("/open/path", test_open_path);
    g_test_add_func("/open/copy", test_copy);
    g_test_add_func("/files/rename", test_rename);
    g_test_add_func("/files/rename_many", test_rename_many);
    g_test_add_func("/files/rename_as_text", test_rename_as_text);
    g_test_add_func("/files/delete", test_delete);
    g_test_add_func("/files/monitoring", test_monitoring);
    g_test_add_func("/files/selection_of_changing_files", test_selection_of_changing_files);
    g_test_add_func("/files/export", test_export);
    g_test_add_func("/files/file_list", test_file_list);
    g_test_add_func("/dialogs/bookmarks", test_bookmarks);
    g_test_add_func("/dialogs/history", test_history);
    g_test_add_func("/dialogs/add_filter", test_add_filter);
    g_test_add_func("/dialogs/advanced_search", test_advanced_search);
    g_test_add_func("/dialogs/help", test_help);
    g_test_add_func("/options/options", test_options);
    g_test_add_func("/options/folders", test_folders);
    g_test_add_func("/options/shortcuts", test_shortcuts);
    g_test_add_func("/view/columns", test_columns);
    g_test_add_func("/view/view", test_view);
    g_test_add_func("/view/window_size", test_window_size);
    g_test_add_func("/view/window_manager", test_window_manager);
    g_test_add_func("/view/after_open", test_after_open);
    g_test_add_func("/view/size_is_remembered", test_window_size_is_remembered);
    g_test_add_func("/view/preview_pane", test_preview_pane);
    g_test_add_func("/view/windows", test_windows);
    g_test_add_func("/options/command_line", test_command_line);
    g_test_add_func("/menus/menus", test_menus);
    g_test_add_func("/menus/popup", test_popup_menus);
    return ui_run(argc, argv);
}
