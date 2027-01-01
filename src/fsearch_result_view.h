#pragma once

#include "fsearch_database.h"
#include "fsearch_list_view.h"
#include "fsearch_thumbnails.h"

typedef struct {
    FsearchDatabase *db;
    FsearchListView *list_view;

    GHashTable *item_info_cache;
    GHashTable *pixbuf_cache;

    GHashTable *icon_cache;
    GHashTable *icon_loads;
    // Only used by the grid
    FsearchThumbnails *thumbnails;

    // remember the row height and scale factor from the last draw call
    // when it changes we need to reset the icon cache
    int32_t row_height;
    int32_t scale_factor;
    gulong icon_theme_change_handler_id;

    guint view_id;
    FsearchDatabaseIndexProperty sort_order;
    FsearchSortDirection sort_direction;
} FsearchResultView;

FsearchResultView *
fsearch_result_view_new(guint view_id);

void
fsearch_result_view_free(FsearchResultView *result_view);

// Also forgets the icons
void
fsearch_result_view_refresh(FsearchResultView *result_view);

void
fsearch_result_view_row_cache_reset(FsearchResultView *result_view);

FsearchDatabaseEntryInfo *
fsearch_result_view_get_entry_info(FsearchResultView *view, uint32_t row);

char *
fsearch_result_view_query_tooltip(FsearchResultView *view,
                                  uint32_t row,
                                  FsearchListViewColumn *col,
                                  PangoLayout *layout,
                                  uint32_t row_height);

// The width which is needed to show the column of this row without cutting it off, or 0 if the row isn't loaded yet
int32_t
fsearch_result_view_get_column_width(FsearchResultView *view,
                                     uint32_t row,
                                     FsearchListViewColumn *col,
                                     PangoLayout *layout,
                                     uint32_t row_height);

// Draws an entry with its thumbnail or icon and its name below
void
fsearch_result_view_draw_thumbnail(FsearchResultView *view,
                                   cairo_t *cr,
                                   GdkWindow *bin_window,
                                   PangoLayout *layout,
                                   GtkStyleContext *context,
                                   cairo_rectangle_int_t *rect,
                                   uint32_t row,
                                   gboolean row_selected,
                                   gboolean row_focused,
                                   gboolean row_hovered);

void
fsearch_result_view_draw_row(FsearchResultView *view,
                             cairo_t *cr,
                             GdkWindow *bin_window,
                             PangoLayout *layout,
                             GtkStyleContext *context,
                             GList *columns,
                             cairo_rectangle_int_t *rect,
                             uint32_t row,
                             gboolean row_selected,
                             gboolean row_focused,
                             gboolean row_hovered,
                             gboolean right_to_left_text);