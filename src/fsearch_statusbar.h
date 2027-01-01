#pragma once

#include <glib.h>
#include <gtk/gtk.h>
#include <stdint.h>

G_BEGIN_DECLS

#define FSEARCH_STATUSBAR_TYPE (fsearch_statusbar_get_type())

G_DECLARE_FINAL_TYPE(FsearchStatusbar, fsearch_statusbar, FSEARCH, STATUSBAR, GtkRevealer)

FsearchStatusbar *
fsearch_statusbar_new(void);

G_END_DECLS

typedef enum {
    FSEARCH_STATUSBAR_REVEALER_MATCH_CASE,
    FSEARCH_STATUSBAR_REVEALER_SMART_MATCH_CASE,
    FSEARCH_STATUSBAR_REVEALER_SEARCH_IN_PATH,
    FSEARCH_STATUSBAR_REVEALER_SMART_SEARCH_IN_PATH,
    FSEARCH_STATUSBAR_REVEALER_REGEX,
    FSEARCH_STATUSBAR_REVEALER_WHOLE_WORD,
    FSEARCH_STATUSBAR_REVEALER_MATCH_DIACRITICS,
    FSEARCH_STATUSBAR_REVEALER_PARTIAL_RESULTS,
    NUM_FSEARCH_STATUSBAR_REVEALERS,
} FsearchStatusbarRevealer;

typedef enum {
    FSEARCH_STATUSBAR_DATABASE_STATE_IDLE,
    FSEARCH_STATUSBAR_DATABASE_STATE_LOADING,
    FSEARCH_STATUSBAR_DATABASE_STATE_SCANNING,
    NUM_FSEARCH_STATUSBAR_DATABASE_STATES,
} FsearchStatusbarState;

// Plain text like in Everything, or icons and numbers
void
fsearch_statusbar_set_windows_style(FsearchStatusbar *sb, gboolean windows_style);

// Together with the number of selected items
void
fsearch_statusbar_set_show_result_count(FsearchStatusbar *sb, gboolean show);

// Describes the selected item if there's only one, NULL if it isn't known
void
fsearch_statusbar_set_selected_item_text(FsearchStatusbar *sb, const char *text);

// What was typed to jump to a result, NULL removes it
void
fsearch_statusbar_set_jump_text(FsearchStatusbar *sb, const char *text);

void
fsearch_statusbar_set_query_text(FsearchStatusbar *sb, const char *text);

void
fsearch_statusbar_set_num_search_results(FsearchStatusbar *sb, uint32_t num_results);

// `size` is shown behind the number of results or the number of selected files, NULL removes it
void
fsearch_statusbar_set_search_results_size(FsearchStatusbar *sb, const char *size);

void
fsearch_statusbar_set_selection_size(FsearchStatusbar *sb, const char *size);

void
fsearch_statusbar_set_query_status_delayed(FsearchStatusbar *sb);

// Files are read for the current search. It's done if `num_files` is 0.
void
fsearch_statusbar_set_search_progress(FsearchStatusbar *sb, uint32_t num_read, uint32_t num_files);

void
fsearch_statusbar_set_sort_status_delayed(FsearchStatusbar *sb);

void
fsearch_statusbar_set_revealer_visibility(FsearchStatusbar *sb, FsearchStatusbarRevealer revealer, gboolean visible);

void
fsearch_statusbar_set_filter(FsearchStatusbar *sb, const char *filter_name);

void
fsearch_statusbar_set_database_index_text(FsearchStatusbar *sb, const char *text);

void
fsearch_statusbar_set_selection(FsearchStatusbar *sb,
                                uint32_t num_files_selected,
                                uint32_t num_folders_selected,
                                uint32_t num_files,
                                uint32_t num_folders);