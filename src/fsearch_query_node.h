#pragma once

#define PCRE2_CODE_UNIT_WIDTH 8

#include "fsearch_file_tests.h"
#include "fsearch_query_flags.h"
#include "fsearch_query_match_data.h"
#include "fsearch_utf.h"

#include <glib.h>
#include <pcre2.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <unicode/ucasemap.h>
#include <unicode/unorm2.h>

typedef struct FsearchQueryNode FsearchQueryNode;
typedef uint32_t
(FsearchQueryNodeMatchFunc)(FsearchQueryNode *, FsearchQueryMatchData *);
typedef void *
(FsearchQueryNodeHaystackFunc)(FsearchQueryMatchData *);

typedef enum FsearchQueryNodeType {
    FSEARCH_QUERY_NODE_TYPE_OPERATOR,
    FSEARCH_QUERY_NODE_TYPE_QUERY,
    NUM_FSEARCH_QUERY_NODE_TYPES,
} FsearchQueryNodeType;

typedef enum FsearchQueryNodeComparison {
    FSEARCH_QUERY_NODE_COMPARISON_EQUAL,
    FSEARCH_QUERY_NODE_COMPARISON_GREATER,
    FSEARCH_QUERY_NODE_COMPARISON_GREATER_EQ,
    FSEARCH_QUERY_NODE_COMPARISON_SMALLER,
    FSEARCH_QUERY_NODE_COMPARISON_SMALLER_EQ,
    FSEARCH_QUERY_NODE_COMPARISON_RANGE,
    NUM_FSEARCH_QUERY_NODE_COMPARISONS,
} FsearchQueryNodeComparison;

typedef enum FsearchQueryNodeOperator {
    FSEARCH_QUERY_NODE_OPERATOR_AND,
    FSEARCH_QUERY_NODE_OPERATOR_OR,
    FSEARCH_QUERY_NODE_OPERATOR_NOT,
    NUM_FSEARCH_QUERY_NODE_OPERATORS,
} FsearchQueryNodeOperator;

struct FsearchQueryNode {
    FsearchQueryNodeType type;
    GString *description;

    FsearchQueryNodeOperator operator;

    char *needle;
    size_t needle_len;

    GPtrArray *search_term_list;

    int64_t num_start;
    int64_t num_end;
    FsearchQueryNodeComparison comparison_type;
    // Only set for matchers which support more than one property
    FsearchDatabaseIndexProperty property;

    FsearchQueryNodeMatchFunc *search_func;
    FsearchQueryNodeMatchFunc *highlight_func;
    FsearchQueryNodeHaystackFunc *haystack_func;

    FsearchUtfBuilder *needle_builder;

    // Only set for nodes which look for the children of folders: what the children have to match
    struct FsearchQuery *child_query;
    // Position in the `child_nodes` of the query
    uint32_t child_idx;

    // Only set for nodes which need something from the file itself
    FsearchFileTest *file_test;
    // The tests of the whole query, owned by the query, and the position of `file_test` in there
    FsearchFileTests *file_tests;
    uint32_t file_test_idx;

    // FsearchDuplicateFlags, 0 if this node isn't about duplicates
    uint32_t duplicate_flags;

    // Maximum number of results, if `has_result_limit` is set
    int64_t result_limit;
    bool has_result_limit;

    // Using the pcre2_code with multiple threads is safe.
    // However, pcre2_match_data can't be shared across threads.
    // So to avoid frequent calls to pcre2_match_data_create_from_pattern during the matching process,
    // we simply generate an array which holds a unique instance for each thread per regex node.
    pcre2_code *regex;
    GPtrArray *regex_match_data_for_threads;
    bool regex_jit_available;

    FsearchQueryFlags flags;

    bool triggers_auto_match_case;
    bool triggers_auto_match_path;
    bool wants_single_threaded_search;
};

void
fsearch_query_node_free(FsearchQueryNode *node);

FsearchQueryNode *
fsearch_query_node_new_date_modified(FsearchQueryFlags flags,
                                     int64_t dm_start,
                                     int64_t dm_end,
                                     FsearchQueryNodeComparison comp_type);

FsearchQueryNode *
fsearch_query_node_new_date_created(FsearchQueryFlags flags,
                                    int64_t start,
                                    int64_t end,
                                    FsearchQueryNodeComparison comp_type);

FsearchQueryNode *
fsearch_query_node_new_run_count(FsearchQueryFlags flags,
                                 int64_t start,
                                 int64_t end,
                                 FsearchQueryNodeComparison comp_type);

FsearchQueryNode *
fsearch_query_node_new_date_run(FsearchQueryFlags flags,
                                int64_t start,
                                int64_t end,
                                FsearchQueryNodeComparison comp_type);

FsearchQueryNode *
fsearch_query_node_new_date_accessed(FsearchQueryFlags flags,
                                     int64_t start,
                                     int64_t end,
                                     FsearchQueryNodeComparison comp_type);

// `owner`: user name or ID
FsearchQueryNode *
fsearch_query_node_new_owner(const char *owner, FsearchQueryFlags flags);

// `permissions`: octal number like the one of find(1). With the prefix "-" all of its bits have to be set, with "/" at
// least one of them.
FsearchQueryNode *
fsearch_query_node_new_permissions(const char *permissions, FsearchQueryFlags flags);

// Everything in the file lists whose file name contains `name`
FsearchQueryNode *
fsearch_query_node_new_file_list(const char *name, FsearchQueryFlags flags);

FsearchQueryNode *
fsearch_query_node_new_hidden(FsearchQueryFlags flags);

FsearchQueryNode *
fsearch_query_node_new_size(FsearchQueryFlags flags,
                            int64_t size_start,
                            int64_t size_end,
                            FsearchQueryNodeComparison comp_type);

FsearchQueryNode *
fsearch_query_node_new_depth(FsearchQueryFlags flags,
                             int64_t child_folder_count_start,
                             int64_t child_folder_count_end,
                             FsearchQueryNodeComparison comp_type);

// Length of the name in characters
FsearchQueryNode *
fsearch_query_node_new_name_length(FsearchQueryFlags flags,
                                   int64_t length_start,
                                   int64_t length_end,
                                   FsearchQueryNodeComparison comp_type);

// Matches everything, but the query won't have more than `limit` results
FsearchQueryNode *
fsearch_query_node_new_result_limit(int64_t limit, FsearchQueryFlags flags);

// Folders with a child which matches `child_query`. Takes ownership of `child_query`.
FsearchQueryNode *
fsearch_query_node_new_child(struct FsearchQuery *child_query, FsearchQueryFlags flags);

FsearchQueryNode *
fsearch_query_node_new_childcount(FsearchQueryFlags flags,
                                  int64_t child_folder_count_start,
                                  int64_t child_folder_count_end,
                                  FsearchQueryNodeComparison comp_type);

FsearchQueryNode *
fsearch_query_node_new_childfoldercount(FsearchQueryFlags flags,
                                        int64_t child_folder_count_start,
                                        int64_t child_folder_count_end,
                                        FsearchQueryNodeComparison comp_type);

FsearchQueryNode *
fsearch_query_node_new_childfilecount(FsearchQueryFlags flags,
                                      int64_t child_file_count_start,
                                      int64_t child_file_count_end,
                                      FsearchQueryNodeComparison comp_type);

FsearchQueryNode *
fsearch_query_node_new_operator(FsearchQueryNodeOperator operator);

FsearchQueryNode *
fsearch_query_node_new_match_nothing(void);

FsearchQueryNode *
fsearch_query_node_new_match_everything(FsearchQueryFlags flags);

FsearchQueryNode *
fsearch_query_node_new_regex(const char *search_term, FsearchQueryFlags flags);

FsearchQueryNode *
fsearch_query_node_new_wildcard(const char *search_term, FsearchQueryFlags flags);

FsearchQueryNode *
fsearch_query_node_new_parent(const char *search_term, FsearchQueryFlags flags);

FsearchQueryNode *
fsearch_query_node_new_extension(const char *search_term, FsearchQueryFlags flags);

FsearchQueryNode *
fsearch_query_node_new_contenttype(const char *search_term, FsearchQueryFlags flags);

// `duplicate_flags`: FsearchDuplicateFlags
FsearchQueryNode *
fsearch_query_node_new_duplicates(uint32_t duplicate_flags, FsearchQueryFlags flags);

FsearchQueryNode *
fsearch_query_node_new_content(const char *search_term, FsearchQueryFlags flags);

FsearchQueryNode *
fsearch_query_node_new_media_text(FsearchMediaText property, const char *search_term, FsearchQueryFlags flags);

FsearchQueryNode *
fsearch_query_node_new_media_number(FsearchMediaNumber property,
                                    int64_t start,
                                    int64_t end,
                                    FsearchQueryNodeComparison comp_type,
                                    FsearchQueryFlags flags);

FsearchQueryNode *
fsearch_query_node_new_media_orientation(FsearchMediaOrientation orientation, FsearchQueryFlags flags);

FsearchQueryNode *
fsearch_query_node_new(const char *search_term, FsearchQueryFlags flags);