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

#include "fsearch_grid.h"

#include <glib.h>

static void
assert_position(const FsearchGrid *grid, int idx, int expected_x, int expected_y) {
    int x = 0;
    int y = 0;
    fsearch_grid_get_item_position(grid, idx, &x, &y);
    g_assert_cmpint(x, ==, expected_x);
    g_assert_cmpint(y, ==, expected_y);
}

static void
test_layout(void) {
    FsearchGrid grid = {};
    // 3 columns with 110 pixels each
    fsearch_grid_init(&grid, 330, 90, 50, 10, false);
    g_assert_cmpint(grid.num_columns, ==, 3);
    g_assert_cmpint(fsearch_grid_get_num_lines(&grid, 0), ==, 0);
    g_assert_cmpint(fsearch_grid_get_num_lines(&grid, 3), ==, 1);
    g_assert_cmpint(fsearch_grid_get_num_lines(&grid, 4), ==, 2);
    assert_position(&grid, 0, 10, 5);
    assert_position(&grid, 5, 230, 65);

    g_assert_cmpint(fsearch_grid_get_item_at(&grid, 5, 10, 5), ==, 0);
    g_assert_cmpint(fsearch_grid_get_item_at(&grid, 5, 9, 5), ==, -1);
    g_assert_cmpint(fsearch_grid_get_item_at(&grid, 5, 99, 54), ==, 0);
    g_assert_cmpint(fsearch_grid_get_item_at(&grid, 5, 100, 54), ==, -1);
    g_assert_cmpint(fsearch_grid_get_item_at(&grid, 5, 130, 70), ==, 4);
    // Behind the last item
    g_assert_cmpint(fsearch_grid_get_item_at(&grid, 5, 240, 70), ==, -1);
    g_assert_cmpint(fsearch_grid_get_item_at(&grid, 5, 20, 130), ==, -1);
    g_assert_cmpint(fsearch_grid_get_item_at(&grid, 5, -1, -1), ==, -1);
    g_assert_cmpint(fsearch_grid_get_item_at(&grid, 5, 1000, 5), ==, -1);

    fsearch_grid_init(&grid, 330, 90, 50, 10, true);
    assert_position(&grid, 0, 230, 5);
    g_assert_cmpint(fsearch_grid_get_item_at(&grid, 5, 10, 5), ==, 2);

    // Too narrow for a single item
    fsearch_grid_init(&grid, 20, 90, 50, 10, false);
    g_assert_cmpint(grid.num_columns, ==, 1);
    g_assert_cmpint(fsearch_grid_get_num_lines(&grid, 7), ==, 7);
}

static void
assert_area(const FsearchGrid *grid, double x1, double y1, double x2, double y2, int line_1, int line_2, int column_1, int column_2) {
    FsearchGridArea area = {};
    fsearch_grid_get_area(grid, 8, x1, y1, x2, y2, &area);
    g_assert_false(fsearch_grid_area_is_empty(&area));
    g_assert_cmpint(area.first_line, ==, line_1);
    g_assert_cmpint(area.last_line, ==, line_2);
    g_assert_cmpint(area.first_column, ==, column_1);
    g_assert_cmpint(area.last_column, ==, column_2);
}

static void
test_area(void) {
    FsearchGrid grid = {};
    fsearch_grid_init(&grid, 330, 90, 50, 10, false);
    FsearchGridArea area = {};
    // Between the items and behind the last line
    fsearch_grid_get_area(&grid, 8, 101, 5, 119, 300, &area);
    g_assert_true(fsearch_grid_area_is_empty(&area));
    fsearch_grid_get_area(&grid, 8, 0, 200, 300, 300, &area);
    g_assert_true(fsearch_grid_area_is_empty(&area));

    assert_area(&grid, 0, 0, 10, 5, 0, 0, 0, 0);
    assert_area(&grid, 50, 20, 130, 70, 0, 1, 0, 1);
    assert_area(&grid, 130, 70, 50, 20, 0, 1, 0, 1);
    assert_area(&grid, -500, -500, 5000, 5000, 0, 2, 0, 2);

    fsearch_grid_init(&grid, 330, 90, 50, 10, true);
    assert_area(&grid, 50, 20, 130, 70, 0, 1, 1, 2);
}

static void
test_move(void) {
    FsearchGrid grid = {};
    fsearch_grid_init(&grid, 330, 90, 50, 10, false);
    // 0 1 2
    // 3 4 5
    // 6 7
    g_assert_cmpint(fsearch_grid_move(&grid, 8, 1, 1, 0), ==, 2);
    g_assert_cmpint(fsearch_grid_move(&grid, 8, 2, 1, 0), ==, 3);
    g_assert_cmpint(fsearch_grid_move(&grid, 8, 0, -1, 0), ==, 0);
    g_assert_cmpint(fsearch_grid_move(&grid, 8, 7, 1, 0), ==, 7);
    g_assert_cmpint(fsearch_grid_move(&grid, 8, 1, 0, 1), ==, 4);
    g_assert_cmpint(fsearch_grid_move(&grid, 8, 1, 0, -1), ==, 1);
    g_assert_cmpint(fsearch_grid_move(&grid, 8, 5, 0, 1), ==, 7);
    g_assert_cmpint(fsearch_grid_move(&grid, 8, 6, 0, 1), ==, 6);
    g_assert_cmpint(fsearch_grid_move(&grid, 8, 7, 0, -100), ==, 1);
    g_assert_cmpint(fsearch_grid_move(&grid, 8, 0, 0, 100), ==, 6);
    // Nothing was selected so far
    g_assert_cmpint(fsearch_grid_move(&grid, 8, -3, 0, -1), ==, 0);
    g_assert_cmpint(fsearch_grid_move(&grid, 0, 0, 1, 0), ==, -1);

    fsearch_grid_init(&grid, 330, 90, 50, 10, true);
    g_assert_cmpint(fsearch_grid_move(&grid, 8, 1, 1, 0), ==, 0);
}

int
main(int argc, char *argv[]) {
    g_test_init(&argc, &argv, NULL);
    g_test_add_func("/FSearch/grid/layout", test_layout);
    g_test_add_func("/FSearch/grid/area", test_area);
    g_test_add_func("/FSearch/grid/move", test_move);
    return g_test_run();
}
