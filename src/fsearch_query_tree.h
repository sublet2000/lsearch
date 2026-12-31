#pragma once

#include "fsearch_filter_manager.h"

#include <glib.h>

bool
fsearch_query_node_tree_triggers_auto_match_path(GNode *tree);

bool
fsearch_query_node_tree_triggers_auto_match_case(GNode *tree);

bool
fsearch_query_node_tree_wants_single_threaded_search(GNode *tree);

GNode *
fsearch_query_node_tree_new(const char *search_term, FsearchFilterManager *filters, FsearchQueryFlags flags);

// `nodes`: result of fsearch_query_parser_parse_expression. Takes ownership of the nodes, but not of the list.
GNode *
fsearch_query_node_tree_new_from_nodes(GList *nodes, FsearchQueryFlags flags);

void
fsearch_query_node_tree_free(GNode *node);