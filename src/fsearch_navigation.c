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

#include "fsearch_navigation.h"

#define MAX_SEARCHES 200

struct FsearchNavigation {
    // FsearchBookmark *
    GPtrArray *searches;
    int current;
};

FsearchNavigation *
fsearch_navigation_new(void) {
    FsearchNavigation *self = g_new0(FsearchNavigation, 1);
    self->searches = g_ptr_array_new_with_free_func((GDestroyNotify)fsearch_bookmark_free);
    self->current = -1;
    return self;
}

void
fsearch_navigation_free(FsearchNavigation *self) {
    if (self) {
        g_ptr_array_unref(self->searches);
        g_free(self);
    }
}

static bool
is_same(const FsearchBookmark *a, const FsearchBookmark *b) {
    return g_strcmp0(a->query, b->query) == 0 && g_strcmp0(a->filter, b->filter) == 0 && a->flags == b->flags;
}

void
fsearch_navigation_visit(FsearchNavigation *self, const FsearchBookmark *search) {
    g_return_if_fail(self);
    g_return_if_fail(search);

    if (self->current >= 0 && is_same(g_ptr_array_index(self->searches, self->current), search)) {
        return;
    }
    g_ptr_array_set_size(self->searches, self->current + 1);
    g_ptr_array_add(self->searches, fsearch_bookmark_copy(search));
    if (self->searches->len > MAX_SEARCHES) {
        g_ptr_array_remove_index(self->searches, 0);
    }
    self->current = (int)self->searches->len - 1;
}

bool
fsearch_navigation_can_go(FsearchNavigation *self, int offset) {
    g_return_val_if_fail(self, false);
    const int idx = self->current + offset;
    return idx >= 0 && idx < (int)self->searches->len;
}

const FsearchBookmark *
fsearch_navigation_go(FsearchNavigation *self, int offset) {
    if (!fsearch_navigation_can_go(self, offset)) {
        return NULL;
    }
    self->current += offset;
    return g_ptr_array_index(self->searches, self->current);
}
