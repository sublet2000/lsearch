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

#include <stdbool.h>

// Where the items of the results are when they're shown in several columns. An item is in the center of its cell, the
// space between the items doesn't belong to any of them.
typedef struct {
    int num_columns;
    int cell_width;
    int cell_height;
    int item_width;
    int item_height;
    // The first column is on the right side
    bool is_rtl;
} FsearchGrid;

// The items which are touched by a rectangle. Both ends are included, it's empty if the last one is before the first one.
typedef struct {
    int first_line;
    int last_line;
    int first_column;
    int last_column;
} FsearchGridArea;

// As many columns as fit into `width` with at least `gap` pixels between the items
void
fsearch_grid_init(FsearchGrid *grid, int width, int item_width, int item_height, int gap, bool is_rtl);

int
fsearch_grid_get_num_lines(const FsearchGrid *grid, int num_items);

// The top left corner of an item
void
fsearch_grid_get_item_position(const FsearchGrid *grid, int idx, int *x, int *y);

// Returns -1 if there's no item at this point
int
fsearch_grid_get_item_at(const FsearchGrid *grid, int num_items, int x, int y);

void
fsearch_grid_get_area(const FsearchGrid *grid, int num_items, double x1, double y1, double x2, double y2, FsearchGridArea *area);

bool
fsearch_grid_area_is_empty(const FsearchGridArea *area);

// The item which gets selected with the arrow keys. Up and down stay in the same column if possible.
int
fsearch_grid_move(const FsearchGrid *grid, int num_items, int idx, int num_columns, int num_lines);
