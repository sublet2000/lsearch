/*
   FSearch - A fast file search utility
   Copyright © 2026 Christian Boxdörfer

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

#include <glib.h>
#include <stdbool.h>
#include <stdint.h>

#include "fsearch_database_exclude_manager.h"
#include "fsearch_database_include_manager.h"
#include "fsearch_database_index_properties.h"
#include "fsearch_file_utils.h"
#include "fsearch_filter_manager.h"

typedef struct _FsearchConfig FsearchConfig;

typedef enum FsearchConfigActionAfterOpen {
    ACTION_AFTER_OPEN_NOTHING = 0,
    ACTION_AFTER_OPEN_MINIMIZE,
    ACTION_AFTER_OPEN_CLOSE,
    N_ACTIONS_AFTER_OPEN,
} FsearchConfigActionAfterOpen;

typedef enum FsearchConfigSizeFormat {
    // See show_base_2_units
    CONFIG_SIZE_FORMAT_AUTO = 0,
    CONFIG_SIZE_FORMAT_KB,
    CONFIG_SIZE_FORMAT_BYTES,
    N_CONFIG_SIZE_FORMATS,
} FsearchConfigSizeFormat;

// What new windows start with
typedef enum FsearchConfigHome {
    CONFIG_HOME_LAST_VALUE = 0,
    CONFIG_HOME_ENABLED,
    CONFIG_HOME_DISABLED,
} FsearchConfigHome;

typedef enum FsearchConfigOnTop {
    CONFIG_ON_TOP_NEVER = 0,
    CONFIG_ON_TOP_ALWAYS,
    // As long as the search isn't empty
    CONFIG_ON_TOP_WHILE_SEARCHING,
} FsearchConfigOnTop;

typedef struct {
    bool database_config_changed;
    bool listview_config_changed;
    bool search_config_changed;
} FsearchConfigCompareResult;

struct _FsearchConfig {
    // State
    GString *last_seen_version;

    // Search
    bool hide_results_on_empty_search;
    bool search_in_path;
    bool enable_regex;
    bool match_case;
    bool match_whole_word;
    bool ignore_accents;
    bool auto_search_in_path;
    bool auto_match_case;
    bool search_as_you_type;

    // Home, see fsearch_application_window_go_home()
    FsearchConfigHome home_match_case;
    FsearchConfigHome home_match_whole_word;
    FsearchConfigHome home_match_path;
    FsearchConfigHome home_match_diacritics;
    FsearchConfigHome home_regex;
    char *home_search;
    // The name of the filter and the ID of the column, NULL if it's not set
    char *home_filter;
    char *home_sort;
    // See thumbnail_size, -1 if it's not set
    int32_t home_view;

    // Applications
    char *folder_open_cmd;

    // Window
    bool restore_window_size;
    int32_t window_width;
    int32_t window_height;

    // Interface
    // See fsearch_appearance.h
    bool windows_style;
    // Which one-time changes of the settings were already done, see config_migrate()
    int32_t style_version;
    FsearchConfigSizeFormat size_format;
    bool show_base_2_units;
    bool highlight_search_terms;
    bool single_click_open;
    bool launch_desktop_files;
    bool enable_dark_theme;
    bool enable_list_tooltips;
    bool restore_column_config;
    bool restore_sort_order;
    bool double_click_path;
    // Otherwise only the name can be selected, unless it's the style of the desktop
    bool full_row_select;
    bool sort_date_descending_first;
    bool sort_size_descending_first;
    // All of the text, as soon as the search entry gets the focus
    bool select_search_on_click;
    bool focus_search_on_activate;
    bool double_quote_copy;
    bool dont_select_extension;
    bool alternate_row_color;
    // Only for the Windows style
    bool show_row_mouseover;
    bool show_selected_item_in_statusbar;
    bool show_result_count_with_selection;
    bool show_size_in_statusbar;
    FsearchConfigActionAfterOpen action_after_file_open;
    bool action_after_file_open_keyboard;
    bool action_after_file_open_mouse;
    bool exit_on_escape;
    bool show_indexing_status;
    // Pango font description, NULL for the font of the system
    char *list_font;
    // Number of steps the text is larger than usual
    int32_t text_zoom;
    FsearchConfigOnTop on_top;
    // See strftime(), NULL for the default one
    char *date_format;
    // Where the index is saved, NULL or "" for the default folder
    char *database_folder;

    // Warning Dialogs
    bool show_dialog_failed_opening;

    // View menu
    bool show_menubar;
    bool show_statusbar;
    bool show_preview_pane;
    int32_t preview_pane_width;
    // 0 for the list with columns
    int32_t thumbnail_size;
    bool show_filter;
    bool show_search_button;

    // Columns
    bool show_listview_icons;
    bool show_path_column;
    bool show_type_column;
    bool show_extension_column;
    bool show_size_column;
    bool show_modified_column;
    bool show_created_column;
    bool show_accessed_column;
    bool show_owner_column;
    bool show_permissions_column;
    bool show_runs_column;
    bool show_last_run_column;

    char *sort_by;
    bool sort_ascending;

    uint32_t name_column_width;
    uint32_t path_column_width;
    uint32_t type_column_width;
    uint32_t extension_column_width;
    uint32_t size_column_width;
    uint32_t modified_column_width;
    uint32_t created_column_width;
    uint32_t accessed_column_width;
    uint32_t owner_column_width;
    uint32_t permissions_column_width;
    uint32_t runs_column_width;
    uint32_t last_run_column_width;
    // Comma separated, see fsearch_column_get_all()
    char *column_order;

    uint32_t name_column_pos;
    uint32_t path_column_pos;
    uint32_t type_column_pos;
    uint32_t size_column_pos;
    uint32_t modified_column_pos;

    bool enable_search_history;
    bool enable_run_history;

    FsearchFilterManager *filters;

    // Optional indexed properties
    bool index_access_time;
    bool index_creation_time;
    bool index_owner;
    bool index_permissions;

    FsearchDatabaseIncludeManager *includes;
    FsearchDatabaseExcludeManager *excludes;
};

// The file for the index
char *
config_get_database_path(const FsearchConfig *config);

FsearchSizeFormat
config_get_size_format(const FsearchConfig *config);

bool
config_is_only_name_selectable(const FsearchConfig *config);

bool
config_make_dir(void);

bool
config_load(FsearchConfig *config);

bool
config_load_default(FsearchConfig *config);

bool
config_save(FsearchConfig *config);

FsearchDatabaseIndexPropertyFlags
config_get_index_flags(const FsearchConfig *config);

void
config_set_index_flags(FsearchConfig *config, FsearchDatabaseIndexPropertyFlags flags);

void
config_build_dir(char *path, size_t len);

FsearchConfigCompareResult
config_cmp(FsearchConfig *c1, FsearchConfig *c2);

FsearchConfig *
config_copy(FsearchConfig *config);

void
config_free(FsearchConfig *config);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(FsearchConfig, config_free)