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

#define G_LOG_DOMAIN "fsearch-grid"

#include "fsearch_grid.h"

#include <glib.h>
#include <math.h>

void
fsearch_grid_init(FsearchGrid *grid, int width, int item_width, int item_height, int gap, bool is_rtl) {
    grid->num_columns = MAX(1, width / (item_width + gap));
    grid->cell_width = MAX(item_width + gap, width / grid->num_columns);
    grid->cell_height = item_height + gap;
    grid->item_width = item_width;
    grid->item_height = item_height;
    grid->is_rtl = is_rtl;
}

int
fsearch_grid_get_num_lines(const FsearchGrid *grid, int num_items) {
    return num_items / grid->num_columns + (num_items % grid->num_columns > 0 ? 1 : 0);
}

// Works in both directions
static int
mirror_column(const FsearchGrid *grid, int column) {
    return grid->is_rtl ? grid->num_columns - 1 - column : column;
}

void
fsearch_grid_get_item_position(const FsearchGrid *grid, int idx, int *x, int *y) {
    const int column = mirror_column(grid, idx % grid->num_columns);
    *x = column * grid->cell_width + (grid->cell_width - grid->item_width) / 2;
    *y = idx / grid->num_columns * grid->cell_height + (grid->cell_height - grid->item_height) / 2;
}

int
fsearch_grid_get_item_at(const FsearchGrid *grid, int num_items, int x, int y) {
    if (x < 0 || y < 0 || x / grid->cell_width >= grid->num_columns) {
        return -1;
    }
    const int line = y / grid->cell_height;
    if (line >= fsearch_grid_get_num_lines(grid, num_items)) {
        return -1;
    }
    const int idx = line * grid->num_columns + mirror_column(grid, x / grid->cell_width);
    if (idx >= num_items) {
        return -1;
    }
    int x_item = 0;
    int y_item = 0;
    fsearch_grid_get_item_position(grid, idx, &x_item, &y_item);
    return x >= x_item && x < x_item + grid->item_width && y >= y_item && y < y_item + grid->item_height ? idx : -1;
}

static void
get_cells(double start, double end, int cell_size, int item_size, int num_cells, int *first, int *last) {
    const int margin = (cell_size - item_size) / 2;
    // The first cell whose item ends behind `start` and the last cell whose item begins before `end`
    const double first_cell = floor((start - margin - item_size) / cell_size) + 1;
    const double last_cell = floor((end - margin) / cell_size);
    *first = (int)CLAMP(first_cell, 0, num_cells);
    *last = (int)CLAMP(last_cell, -1, num_cells - 1);
}

void
fsearch_grid_get_area(const FsearchGrid *grid, int num_items, double x1, double y1, double x2, double y2, FsearchGridArea *area) {
    get_cells(MIN(x1, x2),
              MAX(x1, x2),
              grid->cell_width,
              grid->item_width,
              grid->num_columns,
              &area->first_column,
              &area->last_column);
    get_cells(MIN(y1, y2),
              MAX(y1, y2),
              grid->cell_height,
              grid->item_height,
              fsearch_grid_get_num_lines(grid, num_items),
              &area->first_line,
              &area->last_line);
    if (grid->is_rtl) {
        const int first_column = area->first_column;
        area->first_column = mirror_column(grid, area->last_column);
        area->last_column = mirror_column(grid, first_column);
    }
}

bool
fsearch_grid_area_is_empty(const FsearchGridArea *area) {
    return area->first_line > area->last_line || area->first_column > area->last_column;
}

int
fsearch_grid_move(const FsearchGrid *grid, int num_items, int idx, int num_columns, int num_lines) {
    if (num_items <= 0) {
        return -1;
    }
    idx = CLAMP(idx, 0, num_items - 1);
    if (num_lines != 0) {
        const int line = idx / grid->num_columns;
        const int last_line = (num_items - 1) / grid->num_columns;
        // Computed this way because `num_lines` can be very large
        const int new_line = num_lines < 0 ? MAX(line + MAX(num_lines, -line), 0) : line + MIN(num_lines, last_line - line);
        // The last line can be shorter
        idx = MIN(new_line * grid->num_columns + idx % grid->num_columns, num_items - 1);
    }
    return CLAMP(idx + (grid->is_rtl ? -num_columns : num_columns), 0, num_items - 1);
}
