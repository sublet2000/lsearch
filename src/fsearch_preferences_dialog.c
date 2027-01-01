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

#include "fsearch_preferences_dialog.h"

#include "fsearch_appearance.h"
#include "fsearch_column.h"
#include "fsearch_database_preferences_widget.h"
#include "fsearch_filter_preferences_widget.h"
#include "fsearch_history_ui.h"
#include "fsearch_index_properties_page.h"
#include "fsearch_shortcuts_ui.h"

#include <glib/gi18n.h>
#include <stddef.h>

// region Options

typedef enum {
    PAGE_GENERAL,
    PAGE_UI,
    PAGE_HOME,
    PAGE_SEARCH,
    PAGE_RESULTS,
    PAGE_VIEW,
    PAGE_CONTEXT_MENU,
    PAGE_FONTS_AND_COLORS,
    PAGE_KEYBOARD,
    PAGE_FILTERS,
    PAGE_HISTORY,
    PAGE_INDEXES,
    PAGE_FOLDERS,
    PAGE_EXCLUDE,
    NUM_PAGES,
} Page;

// In the order of Everything
static const struct {
    const char *title;
    bool is_child;
    // The other pages have their own button
    bool can_restore_defaults;
} PAGES[NUM_PAGES] = {
    [PAGE_GENERAL] = {N_("General"), false, true},
    [PAGE_UI] = {N_("UI"), true, true},
    [PAGE_HOME] = {N_("Home"), true, true},
    [PAGE_SEARCH] = {N_("Search"), true, true},
    [PAGE_RESULTS] = {N_("Results"), true, true},
    [PAGE_VIEW] = {N_("View"), true, true},
    [PAGE_CONTEXT_MENU] = {N_("Context Menu"), true, false},
    [PAGE_FONTS_AND_COLORS] = {N_("Fonts and Colors"), true, true},
    [PAGE_KEYBOARD] = {N_("Keyboard"), true, false},
    [PAGE_FILTERS] = {N_("Filters"), true, false},
    [PAGE_HISTORY] = {N_("History"), false, true},
    [PAGE_INDEXES] = {N_("Indexes"), false, true},
    [PAGE_FOLDERS] = {N_("Folders"), true, false},
    [PAGE_EXCLUDE] = {N_("Exclude"), true, false},
};

typedef enum {
    OPTION_BOOL,
    // The option is the opposite of what the label says
    OPTION_BOOL_INVERTED,
    OPTION_INT,
    OPTION_STRING,
    // One of the filters or columns, the value is its name or ID
    OPTION_FILTER,
    OPTION_COLUMN,
} OptionType;

typedef struct {
    int value;
    const char *label;
} Choice;

static const Choice HOME_CHOICES[] = {
    {CONFIG_HOME_LAST_VALUE, N_("(Use last value)")},
    {CONFIG_HOME_ENABLED, N_("Enabled")},
    {CONFIG_HOME_DISABLED, N_("Disabled")},
    {0, NULL},
};

static const Choice HOME_VIEW_CHOICES[] = {
    {-1, N_("(Use last value)")},
    {256, N_("Extra Large Thumbnails")},
    {128, N_("Large Thumbnails")},
    {64, N_("Medium Thumbnails")},
    {0, N_("Details")},
    {0, NULL},
};

static const Choice AFTER_OPEN_CHOICES[] = {
    {ACTION_AFTER_OPEN_NOTHING, N_("Nothing")},
    {ACTION_AFTER_OPEN_MINIMIZE, N_("Minimize")},
    {ACTION_AFTER_OPEN_CLOSE, N_("Close")},
    {0, NULL},
};

static const Choice SIZE_FORMAT_CHOICES[] = {
    {CONFIG_SIZE_FORMAT_AUTO, N_("Automatic")},
    {CONFIG_SIZE_FORMAT_KB, N_("KB")},
    {CONFIG_SIZE_FORMAT_BYTES, N_("Bytes")},
    {0, NULL},
};

typedef struct {
    Page page;
    OptionType type;
    size_t offset;
    const char *label;
    const char *tooltip;
    const Choice *choices;
} Option;

#define OPTION(page, type, member, ...) {page, type, offsetof(FsearchConfig, member), __VA_ARGS__}

static const Option OPTIONS[] = {
    OPTION(PAGE_GENERAL,
           OPTION_BOOL_INVERTED,
           show_menubar,
           N_("Show the search and the menu in the _title bar (requires restart)")),
    OPTION(PAGE_GENERAL, OPTION_BOOL, restore_window_size, N_("Remember the _window size")),
    OPTION(PAGE_GENERAL, OPTION_BOOL, restore_column_config, N_("Remember the _columns")),
    OPTION(PAGE_GENERAL, OPTION_BOOL, restore_sort_order, N_("Remember the _sort order")),
    OPTION(PAGE_GENERAL,
           OPTION_BOOL,
           exit_on_escape,
           N_("_Exit with Escape"),
           N_("Escape closes all windows instead of only the current one.")),
    OPTION(PAGE_GENERAL,
           OPTION_BOOL,
           launch_desktop_files,
           N_("_Launch desktop files"),
           N_("Start the application of a .desktop file instead of opening the file in a text editor.")),
    OPTION(PAGE_GENERAL, OPTION_BOOL, show_dialog_failed_opening, N_("Show a message if a file can't be _opened")),
    OPTION(PAGE_GENERAL,
           OPTION_BOOL,
           show_indexing_status,
           N_("Show the indexing _progress in the status bar"),
           N_("Show the folder which is being scanned.")),

    OPTION(PAGE_UI,
           OPTION_BOOL,
           search_as_you_type,
           N_("_Search as you type"),
           N_("Update the results with every key. Otherwise Enter has to be pressed.")),
    OPTION(PAGE_UI,
           OPTION_BOOL,
           select_search_on_click,
           N_("Select search on _mouse click"),
           N_("Select the whole text when the search gets the focus with a click.")),
    OPTION(PAGE_UI,
           OPTION_BOOL,
           focus_search_on_activate,
           N_("Focus search on acti_vate"),
           N_("Focus the search when the window gets active.")),
    OPTION(PAGE_UI,
           OPTION_BOOL,
           full_row_select,
           N_("_Full row select"),
           N_("The whole row can be selected, otherwise only the name.")),
    OPTION(PAGE_UI,
           OPTION_BOOL,
           single_click_open,
           N_("Single _click open"),
           N_("Open files and folders with a single click. To select one of them hold Ctrl.")),
    OPTION(PAGE_UI, OPTION_BOOL, show_search_button, N_("Show a search _button")),

    OPTION(PAGE_HOME,
           OPTION_INT,
           home_match_case,
           N_("Match _case:"),
           N_("Match case when opening a new search window."),
           HOME_CHOICES),
    OPTION(PAGE_HOME,
           OPTION_INT,
           home_match_whole_word,
           N_("Match _whole word:"),
           N_("Match whole words when opening a new search window."),
           HOME_CHOICES),
    OPTION(PAGE_HOME,
           OPTION_INT,
           home_match_path,
           N_("Match _path:"),
           N_("Match path when opening a new search window."),
           HOME_CHOICES),
    OPTION(PAGE_HOME,
           OPTION_INT,
           home_match_diacritics,
           N_("Match _diacritics:"),
           N_("Match diacritics when opening a new search window."),
           HOME_CHOICES),
    OPTION(PAGE_HOME,
           OPTION_INT,
           home_regex,
           N_("Match re_gex:"),
           N_("Enable or disable regular expressions when opening a new search window."),
           HOME_CHOICES),
    OPTION(PAGE_HOME,
           OPTION_STRING,
           home_search,
           N_("_Search:"),
           N_("Use this search when opening a new search window. A start search chosen with “Organize Bookmarks” is used "
              "instead.")),
    OPTION(PAGE_HOME,
           OPTION_FILTER,
           home_filter,
           N_("_Filter:"),
           N_("Use this filter when opening a new search window.")),
    OPTION(PAGE_HOME, OPTION_COLUMN, home_sort, N_("S_ort:"), N_("Use this sort when opening a new search window.")),
    OPTION(PAGE_HOME,
           OPTION_INT,
           home_view,
           N_("_View:"),
           N_("Use this view when opening a new search window."),
           HOME_VIEW_CHOICES),

    OPTION(PAGE_SEARCH,
           OPTION_BOOL,
           auto_search_in_path,
           N_("Match _path when a search term contains a path separator"),
           N_("Compare the full path as soon as the search has a slash.")),
    OPTION(PAGE_SEARCH,
           OPTION_BOOL,
           auto_match_case,
           N_("Match _case when a search term contains a capital letter"),
           N_("“Foo” finds FooBar.txt but not foobar.txt, and “foo” finds both.")),

    OPTION(PAGE_RESULTS,
           OPTION_BOOL,
           hide_results_on_empty_search,
           N_("_Hide results when the search is empty"),
           N_("Show nothing until something is searched.")),
    OPTION(PAGE_RESULTS,
           OPTION_BOOL,
           double_click_path,
           N_("Open _path with double click in path column"),
           N_("Open the folder of a file with a double click on its path.")),
    OPTION(PAGE_RESULTS,
           OPTION_BOOL,
           double_quote_copy,
           N_("Double _quote copy as path"),
           N_("Put double quotes around the paths which are copied as text.")),
    OPTION(PAGE_RESULTS,
           OPTION_BOOL,
           dont_select_extension,
           N_("Do not select _extension when renaming"),
           N_("Otherwise the entire name is selected.")),
    OPTION(PAGE_RESULTS,
           OPTION_BOOL,
           sort_date_descending_first,
           N_("Sort _date descending first"),
           N_("Show the newest dates first.")),
    OPTION(PAGE_RESULTS,
           OPTION_BOOL,
           sort_size_descending_first,
           N_("Sort _size descending first"),
           N_("Show the largest files first.")),
    OPTION(PAGE_RESULTS,
           OPTION_INT,
           action_after_file_open,
           N_("_Window after opening a file:"),
           NULL,
           AFTER_OPEN_CHOICES),
    OPTION(PAGE_RESULTS, OPTION_BOOL, action_after_file_open_keyboard, N_("If it was opened with the _keyboard or a menu")),
    OPTION(PAGE_RESULTS, OPTION_BOOL, action_after_file_open_mouse, N_("If it was opened with the _mouse")),

    OPTION(PAGE_VIEW,
           OPTION_BOOL,
           alternate_row_color,
           N_("Alternate row _color"),
           N_("Show every second row in a different color.")),
    OPTION(PAGE_VIEW,
           OPTION_BOOL,
           show_row_mouseover,
           N_("Show row _mouseover"),
           N_("Show the row below the mouse in a different color. The style of the desktop always does this.")),
    OPTION(PAGE_VIEW,
           OPTION_BOOL,
           highlight_search_terms,
           N_("Show _highlighted search terms"),
           N_("Show the part of the name which was searched in bold.")),
    OPTION(PAGE_VIEW,
           OPTION_BOOL,
           show_selected_item_in_statusbar,
           N_("Show selected item in status _bar"),
           N_("Show the size, the date and the path of the selected file.")),
    OPTION(PAGE_VIEW,
           OPTION_BOOL,
           show_result_count_with_selection,
           N_("Show the res_ult count with the selection count"),
           N_("Show the number of all results as well if several files are selected.")),
    OPTION(PAGE_VIEW,
           OPTION_BOOL,
           show_size_in_statusbar,
           N_("Show _size in status bar"),
           N_("Show the total size of the selected files, or of all results if nothing is selected.")),
    OPTION(PAGE_VIEW,
           OPTION_BOOL,
           enable_list_tooltips,
           N_("Show _tooltips"),
           N_("Show the full text if it doesn't fit into the column.")),
    OPTION(PAGE_VIEW, OPTION_BOOL, show_listview_icons, N_("Show _icons")),
    OPTION(PAGE_VIEW,
           OPTION_BOOL,
           show_base_2_units,
           N_("Show bi_nary units"),
           N_("Show sizes like 1 KiB = 1024 bytes instead of 1 kB = 1000 bytes with the automatic size format.")),
    OPTION(PAGE_VIEW, OPTION_INT, size_format, N_("Size _format:"), NULL, SIZE_FORMAT_CHOICES),

    OPTION(PAGE_FONTS_AND_COLORS,
           OPTION_BOOL,
           windows_style,
           N_("_Windows style instead of the theme of the desktop")),
    OPTION(PAGE_FONTS_AND_COLORS, OPTION_BOOL, enable_dark_theme, N_("Dar_k theme")),

    OPTION(PAGE_HISTORY,
           OPTION_BOOL,
           enable_search_history,
           N_("Enable _search history"),
           N_("Remember a search when one of its results is opened.")),
    OPTION(PAGE_HISTORY,
           OPTION_BOOL,
           enable_run_history,
           N_("Enable ru_n history"),
           N_("Remember how often and when a file was opened.")),
};

// endregion

struct _FsearchPreferencesDialog {
    GtkDialog parent_instance;

    FsearchConfig *config;
    FsearchConfig *config_old;

    GtkWidget *tree;
    GtkWidget *notebook;
    // The title of the only tab
    GtkWidget *tab_label;
    GtkWidget *stack;
    GtkWidget *restore_button;

    GtkWidget *option_widgets[G_N_ELEMENTS(OPTIONS)];

    FsearchFilterPreferencesWidget *filter_pref_widget;
    FsearchDatabasePreferencesWidget *database_pref_widget;
    GtkWidget *index_properties_page;
    GtkWidget *appearance_widget;
};

enum { PROP_0, PROP_CONFIG, NUM_PROPERTIES };

static GParamSpec *properties[NUM_PROPERTIES];

G_DEFINE_TYPE(FsearchPreferencesDialog, fsearch_preferences_dialog, GTK_TYPE_DIALOG)

// region Values of the options

static void
set_option_from_config(FsearchPreferencesDialog *self, uint32_t idx, const FsearchConfig *config) {
    const Option *option = &OPTIONS[idx];
    GtkWidget *widget = self->option_widgets[idx];
    const char *value = (const char *)config + option->offset;
    switch (option->type) {
    case OPTION_BOOL:
    case OPTION_BOOL_INVERTED:
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(widget),
                                     *(const bool *)value != (option->type == OPTION_BOOL_INVERTED));
        break;
    case OPTION_INT: {
        g_autofree char *id = g_strdup_printf("%d", *(const int *)value);
        if (!gtk_combo_box_set_active_id(GTK_COMBO_BOX(widget), id)) {
            gtk_combo_box_set_active(GTK_COMBO_BOX(widget), 0);
        }
        break;
    }
    case OPTION_STRING: {
        const char *text = *(char *const *)value;
        gtk_entry_set_text(GTK_ENTRY(widget), text ? text : "");
        break;
    }
    case OPTION_FILTER:
    case OPTION_COLUMN: {
        const char *id = *(char *const *)value;
        if (!id || !gtk_combo_box_set_active_id(GTK_COMBO_BOX(widget), id)) {
            gtk_combo_box_set_active(GTK_COMBO_BOX(widget), 0);
        }
        break;
    }
    }
}

static void
save_option_to_config(FsearchPreferencesDialog *self, uint32_t idx, FsearchConfig *config) {
    const Option *option = &OPTIONS[idx];
    GtkWidget *widget = self->option_widgets[idx];
    char *value = (char *)config + option->offset;
    switch (option->type) {
    case OPTION_BOOL:
    case OPTION_BOOL_INVERTED:
        *(bool *)value = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(widget)) != (option->type == OPTION_BOOL_INVERTED);
        break;
    case OPTION_INT: {
        const char *id = gtk_combo_box_get_active_id(GTK_COMBO_BOX(widget));
        *(int *)value = id ? (int)g_ascii_strtoll(id, NULL, 10) : option->choices[0].value;
        break;
    }
    case OPTION_STRING:
    case OPTION_FILTER:
    case OPTION_COLUMN: {
        const char *text = option->type == OPTION_STRING ? gtk_entry_get_text(GTK_ENTRY(widget))
                                                         : gtk_combo_box_get_active_id(GTK_COMBO_BOX(widget));
        g_free(*(char **)value);
        *(char **)value = text && *text ? g_strdup(text) : NULL;
        break;
    }
    }
}

// endregion

// region Widgets

static void
fill_combobox(GtkComboBoxText *combobox, const Option *option, const FsearchConfig *config) {
    if (option->type == OPTION_INT) {
        for (const Choice *choice = option->choices; choice->label; ++choice) {
            g_autofree char *id = g_strdup_printf("%d", choice->value);
            gtk_combo_box_text_append(combobox, id, _(choice->label));
        }
        return;
    }
    if (option->type == OPTION_FILTER) {
        for (uint32_t i = 0; i < fsearch_filter_manager_get_num_filters(config->filters); ++i) {
            g_autoptr(FsearchFilter) filter = fsearch_filter_manager_get_filter(config->filters, i);
            // The first one is used if nothing else was selected
            gtk_combo_box_text_append(combobox, i == 0 ? "" : filter->name, filter->name);
        }
        return;
    }
    gtk_combo_box_text_append(combobox, "", _("(Use last value)"));
    g_autoptr(GPtrArray) columns = fsearch_column_get_all(NULL);
    for (uint32_t i = 0; i < columns->len; ++i) {
        const FsearchColumn *column = g_ptr_array_index(columns, i);
        if (fsearch_column_is_available(column, config_get_index_flags(config))) {
            gtk_combo_box_text_append(combobox, column->id, _(column->title));
        }
    }
}

static GtkWidget *
add_option(FsearchPreferencesDialog *self, GtkWidget *grid, int row, uint32_t idx) {
    const Option *option = &OPTIONS[idx];
    GtkWidget *widget = NULL;
    if (option->type == OPTION_BOOL || option->type == OPTION_BOOL_INVERTED) {
        widget = gtk_check_button_new_with_mnemonic(_(option->label));
        gtk_widget_set_halign(widget, GTK_ALIGN_START);
        gtk_grid_attach(GTK_GRID(grid), widget, 0, row, 2, 1);
    }
    else {
        if (option->type == OPTION_STRING) {
            widget = gtk_entry_new();
            gtk_entry_set_activates_default(GTK_ENTRY(widget), TRUE);
            gtk_widget_set_hexpand(widget, TRUE);
        }
        else {
            widget = gtk_combo_box_text_new();
            fill_combobox(GTK_COMBO_BOX_TEXT(widget), option, self->config_old);
            gtk_widget_set_halign(widget, GTK_ALIGN_START);
        }
        GtkWidget *label = gtk_label_new_with_mnemonic(_(option->label));
        gtk_label_set_mnemonic_widget(GTK_LABEL(label), widget);
        gtk_widget_set_halign(label, GTK_ALIGN_START);
        gtk_grid_attach(GTK_GRID(grid), label, 0, row, 1, 1);
        gtk_grid_attach(GTK_GRID(grid), widget, 1, row, 1, 1);
    }
    if (option->tooltip) {
        gtk_widget_set_tooltip_text(widget, _(option->tooltip));
    }
    self->option_widgets[idx] = widget;
    set_option_from_config(self, idx, self->config_old);
    return widget;
}

static GtkWidget *
new_grid(void) {
    GtkWidget *grid = gtk_grid_new();
    gtk_grid_set_column_spacing(GTK_GRID(grid), 12);
    gtk_grid_set_row_spacing(GTK_GRID(grid), 6);
    gtk_container_set_border_width(GTK_CONTAINER(grid), 12);
    return grid;
}

static GtkWidget *
new_options_page(FsearchPreferencesDialog *self, Page page) {
    GtkWidget *grid = new_grid();
    for (uint32_t i = 0; i < G_N_ELEMENTS(OPTIONS); ++i) {
        if (OPTIONS[i].page == page) {
            add_option(self, grid, (int)i, i);
        }
    }
    return grid;
}

static uint32_t
get_option_idx(size_t offset) {
    for (uint32_t i = 0; i < G_N_ELEMENTS(OPTIONS); ++i) {
        if (OPTIONS[i].offset == offset) {
            return i;
        }
    }
    g_return_val_if_reached(0);
}

static void
on_after_open_changed(FsearchPreferencesDialog *self) {
    GtkWidget *combobox = self->option_widgets[get_option_idx(offsetof(FsearchConfig, action_after_file_open))];
    const gboolean is_sensitive = gtk_combo_box_get_active(GTK_COMBO_BOX(combobox)) > 0;
    const size_t offsets[] = {offsetof(FsearchConfig, action_after_file_open_keyboard),
                              offsetof(FsearchConfig, action_after_file_open_mouse)};
    for (uint32_t i = 0; i < G_N_ELEMENTS(offsets); ++i) {
        gtk_widget_set_sensitive(self->option_widgets[get_option_idx(offsets[i])], is_sensitive);
    }
}

static void
add_history_frame(FsearchPreferencesDialog *self, GtkWidget *page, const char *title, size_t offset, GCallback on_clear) {
    GtkWidget *grid = new_grid();
    add_option(self, grid, 0, get_option_idx(offset));
    GtkWidget *button = gtk_button_new_with_mnemonic(_("_Clear Now"));
    gtk_widget_set_halign(button, GTK_ALIGN_END);
    gtk_widget_set_hexpand(button, TRUE);
    g_signal_connect(button, "clicked", on_clear, NULL);
    gtk_grid_attach(GTK_GRID(grid), button, 0, 1, 2, 1);

    GtkWidget *frame = gtk_frame_new(title);
    gtk_container_add(GTK_CONTAINER(frame), grid);
    gtk_box_pack_start(GTK_BOX(page), frame, FALSE, FALSE, 0);
}

static GtkWidget *
new_history_page(FsearchPreferencesDialog *self) {
    GtkWidget *page = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_container_set_border_width(GTK_CONTAINER(page), 12);
    add_history_frame(self,
                      page,
                      _("Search History"),
                      offsetof(FsearchConfig, enable_search_history),
                      G_CALLBACK(fsearch_history_ui_clear_searches));
    add_history_frame(self,
                      page,
                      _("Run History"),
                      offsetof(FsearchConfig, enable_run_history),
                      G_CALLBACK(fsearch_history_ui_clear_runs));
    return page;
}

static GtkWidget *
new_indexes_page(FsearchPreferencesDialog *self) {
    self->index_properties_page = fsearch_index_properties_page_new(config_get_index_flags(self->config_old),
                                                                    self->config_old->database_folder);
    GtkWidget *button = gtk_button_new_with_mnemonic(_("_Force Rebuild"));
    gtk_widget_set_tooltip_text(button, _("Scan all folders again."));
    gtk_widget_set_halign(button, GTK_ALIGN_START);
    gtk_widget_set_margin_start(button, 12);
    gtk_actionable_set_action_name(GTK_ACTIONABLE(button), "app.update_database");

    GtkWidget *page = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_box_pack_start(GTK_BOX(page), self->index_properties_page, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(page), button, FALSE, FALSE, 0);
    return page;
}

// endregion

static void
on_page_selected(GtkTreeSelection *selection, FsearchPreferencesDialog *self) {
    GtkTreeModel *model = NULL;
    GtkTreeIter iter = {};
    if (!gtk_tree_selection_get_selected(selection, &model, &iter)) {
        return;
    }
    int page = 0;
    gtk_tree_model_get(model, &iter, 1, &page, -1);
    g_autofree char *name = g_strdup_printf("%d", page);
    gtk_stack_set_visible_child_name(GTK_STACK(self->stack), name);
    gtk_label_set_text(GTK_LABEL(self->tab_label), _(PAGES[page].title));
    gtk_widget_set_visible(self->restore_button, PAGES[page].can_restore_defaults);
}

static void
on_changed(FsearchPreferencesDialog *self) {
    gtk_dialog_set_response_sensitive(GTK_DIALOG(self), GTK_RESPONSE_APPLY, TRUE);
}

static void
on_restore_defaults_clicked(FsearchPreferencesDialog *self) {
    const int page = (int)g_ascii_strtoll(gtk_stack_get_visible_child_name(GTK_STACK(self->stack)), NULL, 10);
    FsearchConfig *defaults = g_new0(FsearchConfig, 1);
    config_load_default(defaults);
    for (uint32_t i = 0; i < G_N_ELEMENTS(OPTIONS); ++i) {
        if ((int)OPTIONS[i].page == page) {
            set_option_from_config(self, i, defaults);
        }
    }
    if (page == PAGE_FONTS_AND_COLORS) {
        fsearch_appearance_widget_set_config(self->appearance_widget, defaults);
    }
    else if (page == PAGE_INDEXES) {
        fsearch_index_properties_page_set(self->index_properties_page,
                                          config_get_index_flags(defaults),
                                          defaults->database_folder);
    }
    config_free(defaults);
    on_changed(self);
}

// Finds everything that can be changed in the pages
static void
watch_changes(GtkWidget *widget, gpointer self) {
    if (GTK_IS_TOGGLE_BUTTON(widget)) {
        g_signal_connect_swapped(widget, "toggled", G_CALLBACK(on_changed), self);
    }
    else if (GTK_IS_ENTRY(widget) || GTK_IS_COMBO_BOX(widget)) {
        g_signal_connect_swapped(widget, "changed", G_CALLBACK(on_changed), self);
    }
    else if (GTK_IS_FONT_BUTTON(widget)) {
        g_signal_connect_swapped(widget, "font-set", G_CALLBACK(on_changed), self);
    }
    else if (GTK_IS_TREE_VIEW(widget)) {
        GtkTreeModel *model = gtk_tree_view_get_model(GTK_TREE_VIEW(widget));
        const char *signals[] = {"row-changed", "row-inserted", "row-deleted", "rows-reordered"};
        for (uint32_t i = 0; model && i < G_N_ELEMENTS(signals); ++i) {
            g_signal_connect_object(model, signals[i], G_CALLBACK(on_changed), self, G_CONNECT_SWAPPED);
        }
    }
    if (GTK_IS_CONTAINER(widget)) {
        gtk_container_foreach(GTK_CONTAINER(widget), watch_changes, self);
    }
}

static GtkWidget *
new_tree(FsearchPreferencesDialog *self) {
    GtkTreeStore *store = gtk_tree_store_new(2, G_TYPE_STRING, G_TYPE_INT);
    GtkTreeIter parent = {};
    for (int i = 0; i < NUM_PAGES; ++i) {
        GtkTreeIter iter = {};
        gtk_tree_store_insert_with_values(store,
                                          &iter,
                                          PAGES[i].is_child ? &parent : NULL,
                                          -1,
                                          0,
                                          _(PAGES[i].title),
                                          1,
                                          i,
                                          -1);
        if (!PAGES[i].is_child) {
            parent = iter;
        }
    }
    GtkWidget *tree = gtk_tree_view_new_with_model(GTK_TREE_MODEL(store));
    g_object_unref(store);
    gtk_tree_view_set_headers_visible(GTK_TREE_VIEW(tree), FALSE);
    gtk_tree_view_set_show_expanders(GTK_TREE_VIEW(tree), FALSE);
    gtk_tree_view_set_level_indentation(GTK_TREE_VIEW(tree), 20);
    gtk_tree_view_set_enable_search(GTK_TREE_VIEW(tree), FALSE);
    gtk_tree_view_insert_column_with_attributes(GTK_TREE_VIEW(tree), -1, NULL, gtk_cell_renderer_text_new(), "text", 0, NULL);
    gtk_tree_view_expand_all(GTK_TREE_VIEW(tree));
    return tree;
}

static void
fsearch_preferences_dialog_constructed(GObject *object) {
    FsearchPreferencesDialog *self = FSEARCH_PREFERENCES_DIALOG(object);

    G_OBJECT_CLASS(fsearch_preferences_dialog_parent_class)->constructed(object);

    self->stack = gtk_stack_new();
    // The dialog has the same size on every page
    gtk_stack_set_homogeneous(GTK_STACK(self->stack), TRUE);

    self->filter_pref_widget = fsearch_filter_preferences_widget_new(self->config_old->filters);
    gtk_container_set_border_width(GTK_CONTAINER(self->filter_pref_widget), 12);

    // It's only used for its pages
    self->database_pref_widget = g_object_ref_sink(
        fsearch_database_preferences_widget_new(self->config_old->includes, self->config_old->excludes));
    self->appearance_widget = fsearch_appearance_widget_new(self->config_old);

    GtkWidget *appearance_page = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_box_pack_start(GTK_BOX(appearance_page), new_options_page(self, PAGE_FONTS_AND_COLORS), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(appearance_page), self->appearance_widget, FALSE, FALSE, 0);

    GtkWidget *pages[NUM_PAGES] = {
        [PAGE_FONTS_AND_COLORS] = appearance_page,
        [PAGE_FILTERS] = GTK_WIDGET(self->filter_pref_widget),
        [PAGE_HISTORY] = new_history_page(self),
        [PAGE_INDEXES] = new_indexes_page(self),
    };
    pages[PAGE_FOLDERS] = fsearch_database_preferences_widget_take_page(self->database_pref_widget);
    pages[PAGE_EXCLUDE] = fsearch_database_preferences_widget_take_page(self->database_pref_widget);
    fsearch_shortcuts_ui_add_settings(G_OBJECT(self->stack), &pages[PAGE_KEYBOARD], &pages[PAGE_CONTEXT_MENU]);

    for (int i = 0; i < NUM_PAGES; ++i) {
        if (!pages[i]) {
            pages[i] = new_options_page(self, i);
        }
        gtk_widget_show_all(pages[i]);
        g_autofree char *name = g_strdup_printf("%d", i);
        gtk_stack_add_named(GTK_STACK(self->stack), pages[i], name);
    }
    g_signal_connect_swapped(self->option_widgets[get_option_idx(offsetof(FsearchConfig, action_after_file_open))],
                             "changed",
                             G_CALLBACK(on_after_open_changed),
                             self);
    on_after_open_changed(self);
    watch_changes(self->stack, self);

    self->restore_button = gtk_button_new_with_mnemonic(_("_Restore Defaults"));
    gtk_widget_set_tooltip_text(self->restore_button, _("Restore all settings on this page to their default state."));
    gtk_widget_set_halign(self->restore_button, GTK_ALIGN_END);
    g_object_set(self->restore_button, "margin", 12, NULL);
    g_signal_connect_swapped(self->restore_button, "clicked", G_CALLBACK(on_restore_defaults_clicked), self);

    GtkWidget *page_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_box_pack_start(GTK_BOX(page_box), self->stack, TRUE, TRUE, 0);
    gtk_box_pack_end(GTK_BOX(page_box), self->restore_button, FALSE, FALSE, 0);
    self->tab_label = gtk_label_new(NULL);
    self->notebook = gtk_notebook_new();
    gtk_notebook_append_page(GTK_NOTEBOOK(self->notebook), page_box, self->tab_label);

    self->tree = new_tree(self);
    GtkWidget *scrolled = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(scrolled), GTK_SHADOW_IN);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scrolled), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_container_add(GTK_CONTAINER(scrolled), self->tree);
    gtk_widget_set_size_request(scrolled, 130, -1);

    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_container_set_border_width(GTK_CONTAINER(box), 6);
    gtk_box_pack_start(GTK_BOX(box), scrolled, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), self->notebook, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(gtk_dialog_get_content_area(GTK_DIALOG(self))), box, TRUE, TRUE, 0);
    gtk_widget_show_all(box);

    GtkTreeSelection *selection = gtk_tree_view_get_selection(GTK_TREE_VIEW(self->tree));
    gtk_tree_selection_set_mode(selection, GTK_SELECTION_BROWSE);
    g_signal_connect(selection, "changed", G_CALLBACK(on_page_selected), self);
    fsearch_preferences_dialog_set_page(self, FSEARCH_PREFERENCES_DIALOG_PAGE_GENERAL);
}

static void
fsearch_preferences_dialog_get_property(GObject *object, guint prop_id, GValue *value, GParamSpec *pspec) {
    FsearchPreferencesDialog *self = FSEARCH_PREFERENCES_DIALOG(object);

    switch (prop_id) {
    case PROP_CONFIG:
        g_value_set_pointer(value, self->config);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
fsearch_preferences_dialog_set_property(GObject *object, guint prop_id, const GValue *value, GParamSpec *pspec) {
    FsearchPreferencesDialog *self = FSEARCH_PREFERENCES_DIALOG(object);

    switch (prop_id) {
    case PROP_CONFIG:
        self->config = config_copy(g_value_get_pointer(value));
        self->config_old = config_copy(g_value_get_pointer(value));
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
fsearch_preferences_dialog_finalize(GObject *object) {
    FsearchPreferencesDialog *self = FSEARCH_PREFERENCES_DIALOG(object);

    g_clear_pointer(&self->config, config_free);
    g_clear_pointer(&self->config_old, config_free);
    // Its pages are gone by now
    g_clear_object(&self->database_pref_widget);

    G_OBJECT_CLASS(fsearch_preferences_dialog_parent_class)->finalize(object);
}

static void
fsearch_preferences_dialog_class_init(FsearchPreferencesDialogClass *klass) {
    GObjectClass *object_class = G_OBJECT_CLASS(klass);

    object_class->finalize = fsearch_preferences_dialog_finalize;
    object_class->constructed = fsearch_preferences_dialog_constructed;
    object_class->set_property = fsearch_preferences_dialog_set_property;
    object_class->get_property = fsearch_preferences_dialog_get_property;

    properties[PROP_CONFIG] = g_param_spec_pointer("config",
                                                   "Configuration",
                                                   "The configuration which will be used to fill the dialog with and "
                                                   "which will be modified by the dialog",
                                                   (G_PARAM_READWRITE | G_PARAM_CONSTRUCT_ONLY | G_PARAM_STATIC_STRINGS));

    g_object_class_install_properties(object_class, NUM_PROPERTIES, properties);
}

static void
fsearch_preferences_dialog_init(FsearchPreferencesDialog *self) {
    gtk_window_set_title(GTK_WINDOW(self), _("LSearch Options"));
    gtk_window_set_modal(GTK_WINDOW(self), TRUE);
    gtk_window_set_destroy_with_parent(GTK_WINDOW(self), TRUE);

    gtk_dialog_add_button(GTK_DIALOG(self), _("OK"), GTK_RESPONSE_OK);
    gtk_dialog_add_button(GTK_DIALOG(self), _("Cancel"), GTK_RESPONSE_CANCEL);
    gtk_dialog_add_button(GTK_DIALOG(self), _("_Apply"), GTK_RESPONSE_APPLY);
    gtk_dialog_set_default_response(GTK_DIALOG(self), GTK_RESPONSE_OK);
    gtk_dialog_set_response_sensitive(GTK_DIALOG(self), GTK_RESPONSE_APPLY, FALSE);
}

FsearchPreferencesDialog *
fsearch_preferences_dialog_new(GtkWindow *parent, FsearchConfig *config) {
    FsearchPreferencesDialog *self = g_object_new(FSEARCH_PREFERENCES_DIALOG_TYPE, "config", config, NULL);
    if (parent) {
        gtk_window_set_transient_for(GTK_WINDOW(self), parent);
        // For the buttons which use the actions of the application
        gtk_widget_insert_action_group(GTK_WIDGET(self), "app", G_ACTION_GROUP(gtk_window_get_application(parent)));
    }
    return self;
}

FsearchConfig *
fsearch_preferences_dialog_get_config(FsearchPreferencesDialog *self) {
    g_return_val_if_fail(self, NULL);

    for (uint32_t i = 0; i < G_N_ELEMENTS(OPTIONS); ++i) {
        save_option_to_config(self, i, self->config);
    }

    g_clear_pointer(&self->config->filters, fsearch_filter_manager_unref);
    self->config->filters = fsearch_filter_preferences_widget_get_filter_manager(self->filter_pref_widget);

    g_clear_object(&self->config->includes);
    self->config->includes = fsearch_database_preferences_widget_get_include_manager(self->database_pref_widget);

    g_clear_object(&self->config->excludes);
    self->config->excludes = fsearch_database_preferences_widget_get_exclude_manager(self->database_pref_widget);

    fsearch_appearance_widget_update_config(self->appearance_widget, self->config);
    config_set_index_flags(self->config, fsearch_index_properties_page_get_flags(self->index_properties_page));
    g_clear_pointer(&self->config->database_folder, g_free);
    self->config->database_folder = fsearch_index_properties_page_get_database_folder(self->index_properties_page);
    return config_copy(self->config);
}

void
fsearch_preferences_dialog_applied(FsearchPreferencesDialog *self) {
    g_return_if_fail(self);
    fsearch_shortcuts_ui_save_settings(G_OBJECT(self->stack));
    gtk_dialog_set_response_sensitive(GTK_DIALOG(self), GTK_RESPONSE_APPLY, FALSE);
}

void
fsearch_preferences_dialog_set_page(FsearchPreferencesDialog *self, FsearchPreferencesDialogPage page) {
    g_return_if_fail(self);

    const Page pages[NUM_FSEARCH_PREFERENCES_DIALOG_PAGES] = {
        [FSEARCH_PREFERENCES_DIALOG_PAGE_GENERAL] = PAGE_GENERAL,
        [FSEARCH_PREFERENCES_DIALOG_PAGE_FILTERS] = PAGE_FILTERS,
        [FSEARCH_PREFERENCES_DIALOG_PAGE_FOLDERS] = PAGE_FOLDERS,
    };
    const int wanted_page = page < NUM_FSEARCH_PREFERENCES_DIALOG_PAGES ? (int)pages[page] : PAGE_GENERAL;

    GtkTreeModel *model = gtk_tree_view_get_model(GTK_TREE_VIEW(self->tree));
    GtkTreeSelection *selection = gtk_tree_view_get_selection(GTK_TREE_VIEW(self->tree));
    GtkTreeIter parent = {};
    for (gboolean valid = gtk_tree_model_get_iter_first(model, &parent); valid;
         valid = gtk_tree_model_iter_next(model, &parent)) {
        GtkTreeIter iter = parent;
        GtkTreeIter child = {};
        gboolean has_child = gtk_tree_model_iter_children(model, &child, &parent);
        while (true) {
            int current_page = 0;
            gtk_tree_model_get(model, &iter, 1, &current_page, -1);
            if (current_page == wanted_page) {
                g_autoptr(GtkTreePath) path = gtk_tree_model_get_path(model, &iter);
                gtk_tree_view_set_cursor(GTK_TREE_VIEW(self->tree), path, NULL, FALSE);
                gtk_tree_selection_select_iter(selection, &iter);
                return;
            }
            if (!has_child) {
                break;
            }
            iter = child;
            has_child = gtk_tree_model_iter_next(model, &child);
        }
    }
}
