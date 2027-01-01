#pragma once

#include "fsearch_sort_direction.h"

#include <gtk/gtk.h>
#include <stdint.h>

#define ROW_PADDING_Y 4
#define ROW_PADDING_X 3
// Space around the image and the text of an item in the grid
#define GRID_PADDING 6

G_BEGIN_DECLS

#define FSEARCH_TYPE_LIST_VIEW (fsearch_list_view_get_type())

G_DECLARE_FINAL_TYPE(FsearchListView, fsearch_list_view, FSEARCH, LIST_VIEW, GtkContainer)

G_END_DECLS

typedef struct {
    GtkWidget *button;
    // Contains the label, the emblem and, unless the style is the one of Windows, the arrow
    GtkWidget *title_box;
    GtkWidget *label;
    GtkWidget *arrow;
    GtkWidget *emblem;
    FsearchListView *view;
    int type;
    char *name;
    gint width;
    gint effective_width;
    gboolean expand;
    gboolean visible;
    // The direction if the results haven't been sorted by this column before
    gboolean sort_descending_first;
    PangoAlignment alignment;
    PangoEllipsizeMode ellipsize_mode;

    GdkWindow *window;

    GtkGesture *popup_gesture;
    GtkGesture *move_gesture;

    volatile gint ref_count;
} FsearchListViewColumn;

typedef char *
(*FsearchListViewQueryTooltipFunc)(PangoLayout *layout,
                                   uint32_t row_height,
                                   uint32_t row,
                                   FsearchListViewColumn *col,
                                   gpointer user_data);

// Returns the width the column needs to show the whole content of a row
typedef int
(*FsearchListViewColumnWidthFunc)(PangoLayout *layout,
                                  uint32_t row_height,
                                  uint32_t row,
                                  FsearchListViewColumn *col,
                                  gpointer user_data);

typedef void
(*FsearchListViewDrawRowFunc)(cairo_t *cr,
                              GdkWindow *bin_window,
                              PangoLayout *layout,
                              GtkStyleContext *context,
                              GList *columns,
                              cairo_rectangle_int_t *rect,
                              uint32_t row,
                              gboolean row_selected,
                              gboolean row_focused,
                              gboolean row_hovered,
                              gboolean right_to_left_text,
                              gpointer user_data);

typedef void
(*FsearchListViewSortFunc)(int sort_order, FsearchSortDirection sort_direction, gpointer user_data);

// selection handlers
typedef gboolean
(*FsearchListViewIsSelectedFunc)(int row_idx, gpointer user_data);
typedef void
(*FsearchListViewSelectFunc)(int row_idx, gpointer user_data);
typedef void
(*FsearchListViewSelectToggleFunc)(int row_idx, gpointer user_data);
typedef void
(*FsearchListViewSelectRangeFunc)(int start_idx, int end_idx, gpointer user_data);
typedef void
(*FsearchListViewUnselectAllFunc)(gpointer user_data);
typedef guint
(*FsearchListViewNumSelectedFunc)(gpointer user_data);

FsearchListViewColumn *
fsearch_list_view_column_ref(FsearchListViewColumn *col);

void
fsearch_list_view_column_unref(FsearchListViewColumn *col);

FsearchListViewColumn *
fsearch_list_view_column_new(int type,
                             char *name,
                             PangoAlignment alignment,
                             PangoEllipsizeMode ellipsize_mode,
                             gboolean visible,
                             gboolean expand,
                             uint32_t width);

FsearchListView *
fsearch_list_view_new(GtkAdjustment *hadjustment, GtkAdjustment *vadjustment);

void
fsearch_list_view_set_selection_handlers(FsearchListView *view,
                                         FsearchListViewIsSelectedFunc is_selected_func,
                                         FsearchListViewSelectFunc select_func,
                                         FsearchListViewSelectToggleFunc select_toggle_func,
                                         FsearchListViewSelectRangeFunc select_range_func,
                                         FsearchListViewSelectRangeFunc toggle_range_func,
                                         FsearchListViewUnselectAllFunc unselect_func,
                                         FsearchListViewNumSelectedFunc num_selected_func,
                                         gpointer user_data);

void
fsearch_list_view_column_set_visible(FsearchListView *view, FsearchListViewColumn *col, gboolean visible);

void
fsearch_list_view_column_set_tooltip(FsearchListViewColumn *col, const char *tooltip);

void
fsearch_list_view_column_set_emblem(FsearchListViewColumn *col, const char *emblem_name, gboolean visible);

void
fsearch_list_view_remove_column(FsearchListView *view, FsearchListViewColumn *col);

void
fsearch_list_view_append_column(FsearchListView *view, FsearchListViewColumn *col);

// Moves the column in front of the column which is currently at `position`, hidden columns count as well
void
fsearch_list_view_move_column(FsearchListView *view, FsearchListViewColumn *col, uint32_t position);

void
fsearch_list_view_column_set_width(FsearchListView *view, FsearchListViewColumn *col, int width);

// Make the column just wide enough for its title and the rows which are currently in view
void
fsearch_list_view_column_size_to_fit(FsearchListView *view, FsearchListViewColumn *col);

// The columns (FsearchListViewColumn *) in their current order, including the hidden ones
const GList *
fsearch_list_view_get_columns(FsearchListView *view);

FsearchListViewColumn *
fsearch_list_view_get_first_column_for_type(FsearchListView *view, int type);

void
fsearch_list_view_update(FsearchListView *view, uint32_t num_rows, int sort_order, FsearchSortDirection sort_direction);

void
fsearch_list_view_set_config(FsearchListView *view, uint32_t num_rows, int sort_order, FsearchSortDirection sort_direction);

gint
fsearch_list_view_get_cursor(FsearchListView *view);

// Only the content of this column belongs to a row, like the name in Windows. Everywhere else a click selects nothing and a
// rubber band can be started. The whole row is used with -1.
void
fsearch_list_view_set_select_column(FsearchListView *view, int column_type);

// Selects nothing else than this row and scrolls to it
void
fsearch_list_view_select_row(FsearchListView *view, int row_idx);

void
fsearch_list_view_set_cursor(FsearchListView *view, int row_idx);

void
fsearch_list_view_set_single_click_activate(FsearchListView *view, gboolean value);

// Same as a click on the title of a column: a second time turns the order around
void
fsearch_list_view_sort(FsearchListView *view, int sort_order);

void
fsearch_list_view_set_sort_direction(FsearchListView *view, FsearchSortDirection sort_direction);

// What the view needs to show all columns and rows
void
fsearch_list_view_get_full_size(FsearchListView *view, int *width, int *height);

int
fsearch_list_view_get_sort_order(FsearchListView *view);

FsearchSortDirection
fsearch_list_view_get_sort_direction(FsearchListView *view);

uint32_t
fsearch_list_view_get_num_rows(FsearchListView *view);

void
fsearch_list_view_set_sort_func(FsearchListView *view, FsearchListViewSortFunc func, gpointer sort_func_data);

void
fsearch_list_view_set_query_tooltip_func(FsearchListView *view,
                                         FsearchListViewQueryTooltipFunc func,
                                         gpointer func_data);

void
fsearch_list_view_set_column_width_func(FsearchListView *view, FsearchListViewColumnWidthFunc func, gpointer func_data);

// Lets the user drag rows out of the list. A drag starts on a selected row or on the content of a cell in the column with
// the type `column_type`, everywhere else it selects rows with the rubber band. The data has to be provided with the
// "drag-data-get" signal.
void
fsearch_list_view_enable_row_drag(FsearchListView *view, int column_type, GtkTargetList *targets, GdkDragAction actions);

// Lower rows, a sort arrow above the title, and the sorted column has its own background
void
fsearch_list_view_set_windows_style(FsearchListView *view, gboolean is_windows_style);

// Shows the rows as a grid, in which every one has space for an image with `image_size` pixels and two lines of text. The
// functions to draw rows and to query tooltips are called without columns then. 0 brings back the list with columns.
void
fsearch_list_view_set_image_size(FsearchListView *view, int image_size);

int
fsearch_list_view_get_image_size(FsearchListView *view);

void
fsearch_list_view_set_draw_row_func(FsearchListView *view, FsearchListViewDrawRowFunc func, gpointer func_data);

gboolean
fsearch_list_view_redraw_row(FsearchListView *view, int row_idx);