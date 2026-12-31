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

#include "fsearch_database_entry.h"
#include "fsearch_filter.h"
#include "fsearch_filter_manager.h"
#include "fsearch_query.h"
#include "fsearch_query_flags.h"
#include "fsearch_query_match_data.h"
#include "fsearch_query_matchers.h"
#include "fsearch_query_node.h"
#include "fsearch_query_tree.h"
#include "fsearch_string_utils.h"

#include <glib.h>
#include <stdlib.h>
#include <string.h>

static bool
needs_files(GNode *node) {
    const FsearchQueryNode *n = node->data;
    if (n && n->type == FSEARCH_QUERY_NODE_TYPE_QUERY) {
        return n->file_test || (n->child_query && n->child_query->file_tests);
    }
    for (GNode *child = node->children; child; child = child->next) {
        if (needs_files(child)) {
            return true;
        }
    }
    return false;
}

// Files should only be read if everything else about them matches
static gboolean
move_file_tests_to_end(GNode *node, gpointer data) {
    FsearchQuery *query = data;
    const FsearchQueryNode *n = node->data;
    if (!n || n->type != FSEARCH_QUERY_NODE_TYPE_OPERATOR || !needs_files(node)) {
        return FALSE;
    }
    if (n->operator == FSEARCH_QUERY_NODE_OPERATOR_NOT) {
        query->has_inverted_file_tests = true;
        return FALSE;
    }
    GNode *left = node->children;
    if (left && left->next && needs_files(left) && !needs_files(left->next)) {
        g_node_unlink(left);
        g_node_append(node, left);
    }
    return FALSE;
}

static void
init_file_tests(FsearchQuery *query) {
    if (query->file_nodes->len == 0) {
        return;
    }
    g_autoptr(GPtrArray) tests = g_ptr_array_new();
    for (uint32_t i = 0; i < query->file_nodes->len && i < FSEARCH_FILE_TESTS_MAX; ++i) {
        const FsearchQueryNode *n = g_ptr_array_index(query->file_nodes, i);
        g_ptr_array_add(tests, n->file_test);
    }
    query->file_tests = fsearch_file_tests_new(tests);
    // Nodes of child queries had their own tests so far. All of them have to be the same, to read every file only once.
    for (uint32_t i = 0; i < query->file_nodes->len; ++i) {
        FsearchQueryNode *n = g_ptr_array_index(query->file_nodes, i);
        n->file_tests = i < tests->len ? query->file_tests : NULL;
        n->file_test_idx = i;
    }
    if (query->query_tree) {
        g_node_traverse(query->query_tree, G_POST_ORDER, G_TRAVERSE_ALL, -1, move_file_tests_to_end, query);
    }
    if (query->filter_tree) {
        query->filter_needs_files = needs_files(query->filter_tree);
        g_node_traverse(query->filter_tree, G_POST_ORDER, G_TRAVERSE_ALL, -1, move_file_tests_to_end, query);
    }
}

static bool
is_inverted(GNode *node) {
    bool inverted = false;
    for (GNode *parent = node->parent; parent; parent = parent->parent) {
        const FsearchQueryNode *n = parent->data;
        inverted ^= n && n->type == FSEARCH_QUERY_NODE_TYPE_OPERATOR && n->operator == FSEARCH_QUERY_NODE_OPERATOR_NOT;
    }
    return inverted;
}

static gboolean
init_node(GNode *node, gpointer data) {
    FsearchQuery *query = data;
    FsearchQueryNode *n = node->data;
    if (n->child_query) {
        n->child_idx = query->child_nodes->len;
        g_ptr_array_add(query->child_nodes, n);
        for (uint32_t i = 0; i < n->child_query->file_nodes->len; ++i) {
            g_ptr_array_add(query->file_nodes, g_ptr_array_index(n->child_query->file_nodes, i));
        }
        query->has_inverted_file_tests |= n->child_query->has_inverted_file_tests;
    }
    if (n->file_test) {
        g_ptr_array_add(query->file_nodes, n);
    }
    if (fsearch_database_index_property_is_from_run_history(n->property)
        || (n->child_query && n->child_query->uses_run_history)) {
        query->uses_run_history = true;
    }
    if (n->duplicate_flags) {
        if (is_inverted(node)) {
            query->unique_flags |= n->duplicate_flags;
            // Everything still has to match, but now this is what's inverted
            n->search_func = fsearch_query_matcher_false;
        }
        else {
            query->duplicate_flags |= n->duplicate_flags;
        }
    }
    if (n->has_result_limit) {
        query->result_limit = query->result_limit < 0 ? n->result_limit : MIN(query->result_limit, n->result_limit);
    }
    return FALSE;
}

static void
init_nodes(FsearchQuery *query) {
    query->child_nodes = g_ptr_array_new();
    query->file_nodes = g_ptr_array_new();
    query->result_limit = -1;
    if (query->query_tree) {
        g_node_traverse(query->query_tree, G_PRE_ORDER, G_TRAVERSE_ALL, -1, init_node, query);
    }
    if (query->filter_tree) {
        g_node_traverse(query->filter_tree, G_PRE_ORDER, G_TRAVERSE_ALL, -1, init_node, query);
    }
    init_file_tests(query);
}

FsearchQuery *
fsearch_query_new_from_tree(GNode *query_tree, FsearchQueryFlags flags) {
    g_assert(query_tree);
    FsearchQuery *q = calloc(1, sizeof(FsearchQuery));
    g_assert(q);
    // Must not be empty, that would match everything
    q->search_term = strdup("[tree]");
    q->query_tree = query_tree;
    q->wants_single_threaded_search = fsearch_query_node_tree_wants_single_threaded_search(query_tree);
    q->flags = flags;
    q->query_id = strdup("[tree]");
    q->ref_count = 1;
    init_nodes(q);
    return q;
}

FsearchQuery *
fsearch_query_new(const char *search_term,
                  FsearchFilter *filter,
                  FsearchFilterManager *filters,
                  FsearchQueryFlags flags,
                  const char *query_id) {
    FsearchQuery *q = calloc(1, sizeof(FsearchQuery));
    g_assert(q);

    q->search_term = strdup(search_term ? search_term : "");

    q->query_tree = fsearch_query_node_tree_new(q->search_term, filters, flags);
    if (q->query_tree) {
        q->triggers_auto_match_case = fsearch_query_node_tree_triggers_auto_match_case(q->query_tree);
        q->triggers_auto_match_path = fsearch_query_node_tree_triggers_auto_match_path(q->query_tree);
        q->wants_single_threaded_search = fsearch_query_node_tree_wants_single_threaded_search(q->query_tree);
    }

    if (filter && filter->query) {
        q->filter_tree = fsearch_query_node_tree_new(filter->query, filters, filter->flags);
    }

    init_nodes(q);

    q->filter = fsearch_filter_ref(filter);
    q->flags = flags;
    q->query_id = strdup(query_id ? query_id : "[missing_id]");
    q->ref_count = 1;
    return q;
}

static void
fsearch_query_free(FsearchQuery *query) {
    g_clear_pointer(&query->query_id, free);
    g_clear_pointer(&query->child_nodes, g_ptr_array_unref);
    g_clear_pointer(&query->file_nodes, g_ptr_array_unref);
    g_clear_pointer(&query->file_tests, fsearch_file_tests_unref);
    g_clear_pointer(&query->filter, fsearch_filter_unref);
    g_clear_pointer(&query->search_term, free);
    g_clear_pointer(&query->query_tree, fsearch_query_node_tree_free);
    g_clear_pointer(&query->filter_tree, fsearch_query_node_tree_free);
    g_clear_pointer(&query, free);
}

FsearchQuery *
fsearch_query_ref(FsearchQuery *query) {
    if (!query || g_atomic_int_get(&query->ref_count) <= 0) {
        return NULL;
    }
    g_atomic_int_inc(&query->ref_count);
    return query;
}

void
fsearch_query_unref(FsearchQuery *query) {
    if (!query || g_atomic_int_get(&query->ref_count) <= 0) {
        return;
    }
    if (g_atomic_int_dec_and_test(&query->ref_count)) {
        g_clear_pointer(&query, fsearch_query_free);
    }
}

bool
fsearch_query_matches_everything(FsearchQuery *query) {
    const bool empty_query = fsearch_string_is_empty(query->search_term);
    if (empty_query && (!query->filter || !query->filter->query || fsearch_string_is_empty(query->filter->query))) {
        return true;
    }
    return false;
}

bool
fsearch_query_depends_on_other_entries(FsearchQuery *query) {
    return query->child_nodes->len > 0 || query->result_limit >= 0 || query->duplicate_flags || query->unique_flags;
}

bool
fsearch_query_uses_run_history(FsearchQuery *query) {
    return query->uses_run_history;
}

static bool
highlight(GNode *node, FsearchDatabaseEntry *entry, FsearchQueryMatchData *match_data, FsearchDatabaseEntryType type) {
    if (!node) {
        return true;
    }
    FsearchQueryNode *n = node->data;
    if (!n) {
        return false;
    }
    if (n->type == FSEARCH_QUERY_NODE_TYPE_OPERATOR) {
        GNode *left = node->children;
        g_assert(left);
        GNode *right = left->next;
        if (n->operator == FSEARCH_QUERY_NODE_OPERATOR_AND
        ) {
            // Always look at both sides: most functions have nothing to highlight, but the terms next to them do
            const bool left_highlighted = highlight(left, entry, match_data, type);
            const bool right_highlighted = highlight(right, entry, match_data, type);
            return left_highlighted && right_highlighted;
        }
        else if (n->operator == FSEARCH_QUERY_NODE_OPERATOR_OR
        ) {
            return highlight(left, entry, match_data, type) || highlight(right, entry, match_data, type);
        }
        else {
            return !highlight(left, entry, match_data, type);
        }
    }
    else {
        if (n->flags & QUERY_FLAG_FOLDERS_ONLY && type != DATABASE_ENTRY_TYPE_FOLDER) {
            return false;
        }
        if (n->flags & QUERY_FLAG_FILES_ONLY && type != DATABASE_ENTRY_TYPE_FILE) {
            return false;
        }

        return n->highlight_func ? n->highlight_func(n, match_data) : false;
    }
}

static bool
matches(GNode *node, FsearchDatabaseEntry *entry, FsearchQueryMatchData *match_data, FsearchDatabaseEntryType type) {
    if (!node) {
        return true;
    }
    FsearchQueryNode *n = node->data;
    if (!n) {
        return false;
    }
    if (n->type == FSEARCH_QUERY_NODE_TYPE_OPERATOR) {
        GNode *left = node->children;
        g_assert(left);
        GNode *right = left->next;
        if (n->operator == FSEARCH_QUERY_NODE_OPERATOR_AND
        ) {
            return matches(left, entry, match_data, type) && matches(right, entry, match_data, type);
        }
        else if (n->operator == FSEARCH_QUERY_NODE_OPERATOR_OR
        ) {
            return matches(left, entry, match_data, type) || matches(right, entry, match_data, type);
        }
        else {
            return !matches(left, entry, match_data, type);
        }
    }
    else {
        if (n->flags & QUERY_FLAG_FOLDERS_ONLY && type != DATABASE_ENTRY_TYPE_FOLDER) {
            return false;
        }
        if (n->flags & QUERY_FLAG_FILES_ONLY && type != DATABASE_ENTRY_TYPE_FILE) {
            return false;
        }

        return n->search_func(n, match_data);
    }
}

static bool
filter_entry(FsearchDatabaseEntry *entry, FsearchQueryMatchData *match_data, FsearchQuery *query) {
    if (!query->filter) {
        return true;
    }
    if (query->filter->query == NULL || fsearch_string_is_empty(query->filter->query)) {
        return true;
    }
    FsearchDatabaseEntryType type = db_entry_get_type(entry);
    if (query->filter_tree) {
        return matches(query->filter_tree, entry, match_data, type);
    }
    return true;
}

bool
fsearch_query_highlight(FsearchQuery *query, FsearchQueryMatchData *match_data) {
    FsearchDatabaseEntry *entry = fsearch_query_match_data_get_entry(match_data);
    if (G_UNLIKELY(!match_data || !entry)) {
        return false;
    }

    FsearchDatabaseEntryType type = db_entry_get_type(entry);
    GNode *token = query->query_tree;

    if (!filter_entry(entry, match_data, query)) {
        return false;
    }

    return highlight(token, entry, match_data, type);
}

bool
fsearch_query_match(FsearchQuery *query, FsearchQueryMatchData *match_data) {
    FsearchDatabaseEntry *entry = fsearch_query_match_data_get_entry(match_data);
    if (G_UNLIKELY(!match_data || !entry)) {
        return false;
    }

    FsearchDatabaseEntryType type = db_entry_get_type(entry);
    GNode *token = query->query_tree;

    // The filter is usually faster
    const bool matched = query->filter_needs_files
                           ? matches(token, entry, match_data, type) && filter_entry(entry, match_data, query)
                           : filter_entry(entry, match_data, query) && matches(token, entry, match_data, type);
    return matched && !fsearch_query_match_data_needs_file(match_data);
}