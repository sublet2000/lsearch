#define G_LOG_DOMAIN "fsearch-query-node"

#include "fsearch_query_node.h"
#include "fsearch_limits.h"
#include "fsearch_query.h"
#include "fsearch_query_matchers.h"
#include "fsearch_string_utils.h"
#include "fsearch_utf.h"

#include <errno.h>
#include <inttypes.h>
#include <glib.h>
#include <pwd.h>
#include <stdbool.h>
#include <string.h>

static void
node_init_needle(FsearchQueryNode *node, const char *needle) {
    g_assert(node);
    g_assert(needle);
    // node->needle must not be set already
    g_assert_null(node->needle);
    g_assert_null(node->needle_builder);

    node->needle = g_strdup(needle);
    node->needle_len = strlen(needle);

    // set up case folded needle in UTF16 format
    node->needle_builder = calloc(1, sizeof(FsearchUtfBuilder));
    fsearch_utf_builder_init(node->needle_builder, node->needle_len);
    const bool utf_ready = fsearch_utf_builder_normalize_and_fold_case(node->needle_builder, needle);
    g_assert(utf_ready == true);
}

void
fsearch_query_node_free(FsearchQueryNode *node) {
    g_assert(node);

    fsearch_utf_builder_clear(node->needle_builder);
    if (node->description) {
        g_string_free(g_steal_pointer(&node->description), TRUE);
    }
    g_clear_pointer(&node->search_term_list, g_ptr_array_unref);
    g_clear_pointer(&node->needle_builder, free);
    g_clear_pointer(&node->needle, g_free);
    g_clear_pointer(&node->child_query, fsearch_query_unref);
    g_clear_pointer(&node->file_test, fsearch_file_test_free);

    if (node->regex_match_data_for_threads) {
        g_ptr_array_free(g_steal_pointer(&node->regex_match_data_for_threads), TRUE);
    }
    g_clear_pointer(&node->regex, pcre2_code_free);

    g_clear_pointer(&node, g_free);
}

static char *
get_needle_description_for_comparison_type(int64_t start, int64_t end, FsearchQueryNodeComparison comp_type) {
    switch (comp_type) {
    case FSEARCH_QUERY_NODE_COMPARISON_EQUAL:
        return g_strdup_printf("=%" PRId64, start);
    case FSEARCH_QUERY_NODE_COMPARISON_GREATER_EQ:
        return g_strdup_printf(">=%" PRId64, start);
    case FSEARCH_QUERY_NODE_COMPARISON_GREATER:
        return g_strdup_printf(">%" PRId64, start);
    case FSEARCH_QUERY_NODE_COMPARISON_SMALLER_EQ:
        return g_strdup_printf("<=%" PRId64, start);
    case FSEARCH_QUERY_NODE_COMPARISON_SMALLER:
        return g_strdup_printf("<%" PRId64, start);
    case FSEARCH_QUERY_NODE_COMPARISON_RANGE:
        return g_strdup_printf("%" PRId64 "..%" PRId64, start, end);
    default:
        return g_strdup("invalid");
    }
}

static FsearchQueryNode *
new_numeric_node(int64_t num_start,
                 int64_t num_end,
                 FsearchQueryNodeComparison comp_type,
                 const char *description,
                 FsearchQueryNodeMatchFunc search_func,
                 FsearchQueryNodeMatchFunc highlight_func,
                 FsearchQueryFlags flags) {
    FsearchQueryNode *qnode = calloc(1, sizeof(FsearchQueryNode));
    g_assert(qnode);

    qnode->needle = get_needle_description_for_comparison_type(num_start, num_end, comp_type);
    qnode->description = g_string_new(description);
    qnode->type = FSEARCH_QUERY_NODE_TYPE_QUERY;
    qnode->num_start = num_start;
    qnode->num_end = num_end;
    qnode->comparison_type = comp_type;
    qnode->search_func = search_func;
    qnode->highlight_func = highlight_func;
    qnode->flags = flags;
    return qnode;
}

FsearchQueryNode *
fsearch_query_node_new_date_modified(FsearchQueryFlags flags,
                                     int64_t dm_start,
                                     int64_t dm_end,
                                     FsearchQueryNodeComparison comp_type) {
    if (comp_type == FSEARCH_QUERY_NODE_COMPARISON_EQUAL) {
        // For dates we need to convert comparisons for equality to ranges.
        // E.g. dm:=january doesn't mean 1 January 00:00 but the whole January
        comp_type = FSEARCH_QUERY_NODE_COMPARISON_RANGE;
    }
    return new_numeric_node(dm_start,
                            dm_end,
                            comp_type,
                            "date-modified",
                            fsearch_query_matcher_date_modified,
                            NULL,
                            flags);
}

static FsearchQueryNode *
new_optional_date_node(FsearchDatabaseIndexProperty property,
                       const char *description,
                       int64_t start,
                       int64_t end,
                       FsearchQueryNodeComparison comp_type,
                       FsearchQueryFlags flags) {
    if (comp_type == FSEARCH_QUERY_NODE_COMPARISON_EQUAL) {
        // Same as for the modification date
        comp_type = FSEARCH_QUERY_NODE_COMPARISON_RANGE;
    }
    FsearchQueryNode *node =
        new_numeric_node(start, end, comp_type, description, fsearch_query_matcher_optional_date, NULL, flags);
    node->property = property;
    return node;
}

FsearchQueryNode *
fsearch_query_node_new_date_created(FsearchQueryFlags flags,
                                    int64_t start,
                                    int64_t end,
                                    FsearchQueryNodeComparison comp_type) {
    return new_optional_date_node(DATABASE_INDEX_PROPERTY_CREATION_TIME, "date-created", start, end, comp_type, flags);
}

FsearchQueryNode *
fsearch_query_node_new_run_count(FsearchQueryFlags flags,
                                 int64_t start,
                                 int64_t end,
                                 FsearchQueryNodeComparison comp_type) {
    FsearchQueryNode *node =
        new_numeric_node(start, end, comp_type, "run-count", fsearch_query_matcher_run_count, NULL, flags);
    node->property = DATABASE_INDEX_PROPERTY_RUN_COUNT;
    return node;
}

FsearchQueryNode *
fsearch_query_node_new_date_run(FsearchQueryFlags flags,
                                int64_t start,
                                int64_t end,
                                FsearchQueryNodeComparison comp_type) {
    return new_optional_date_node(DATABASE_INDEX_PROPERTY_LAST_RUN_TIME, "date-run", start, end, comp_type, flags);
}

FsearchQueryNode *
fsearch_query_node_new_date_accessed(FsearchQueryFlags flags,
                                     int64_t start,
                                     int64_t end,
                                     FsearchQueryNodeComparison comp_type) {
    return new_optional_date_node(DATABASE_INDEX_PROPERTY_ACCESS_TIME, "date-accessed", start, end, comp_type, flags);
}

static bool
get_uid(const char *owner, int64_t *uid) {
    // A name goes first, it may consist of digits only
    g_autofree char *buffer = NULL;
    struct passwd entry = {};
    struct passwd *result = NULL;
    int res = ERANGE;
    for (size_t size = 1024; res == ERANGE && size <= 1024 * 1024; size *= 2) {
        buffer = g_realloc(buffer, size);
        res = getpwnam_r(owner, &entry, buffer, size, &result);
    }
    if (result) {
        *uid = result->pw_uid;
        return true;
    }
    guint64 number = 0;
    if (g_ascii_string_to_unsigned(owner, 10, 0, UINT32_MAX, &number, NULL)) {
        *uid = (int64_t)number;
        return true;
    }
    return false;
}

FsearchQueryNode *
fsearch_query_node_new_owner(const char *owner, FsearchQueryFlags flags) {
    int64_t uid = 0;
    if (!get_uid(owner, &uid)) {
        g_debug("[owner:] unknown user: %s", owner);
        return fsearch_query_node_new_match_nothing();
    }
    return new_numeric_node(uid,
                            uid,
                            FSEARCH_QUERY_NODE_COMPARISON_EQUAL,
                            "owner",
                            fsearch_query_matcher_owner,
                            NULL,
                            flags);
}

FsearchQueryNode *
fsearch_query_node_new_permissions(const char *permissions, FsearchQueryFlags flags) {
    FsearchQueryNodeMatchFunc *search_func = fsearch_query_matcher_permissions_equal;
    if (permissions[0] == '-') {
        search_func = fsearch_query_matcher_permissions_all;
        permissions++;
    }
    else if (permissions[0] == '/') {
        search_func = fsearch_query_matcher_permissions_any;
        permissions++;
    }
    guint64 mode = 0;
    if (!g_ascii_string_to_unsigned(permissions, 8, 0, 07777, &mode, NULL)) {
        g_debug("[perm:] invalid argument: %s", permissions);
        return fsearch_query_node_new_match_nothing();
    }
    return new_numeric_node((int64_t)mode,
                            (int64_t)mode,
                            FSEARCH_QUERY_NODE_COMPARISON_EQUAL,
                            "permissions",
                            search_func,
                            NULL,
                            flags);
}

FsearchQueryNode *
fsearch_query_node_new_file_list(const char *name, FsearchQueryFlags flags) {
    FsearchQueryNode *qnode = calloc(1, sizeof(FsearchQueryNode));
    g_assert(qnode);
    qnode->type = FSEARCH_QUERY_NODE_TYPE_QUERY;
    qnode->needle = g_strdup(name);
    qnode->description = g_string_new("filelist");
    qnode->search_func = fsearch_query_matcher_file_list;
    qnode->flags = flags;
    return qnode;
}

FsearchQueryNode *
fsearch_query_node_new_hidden(FsearchQueryFlags flags) {
    return new_numeric_node(1,
                            1,
                            FSEARCH_QUERY_NODE_COMPARISON_EQUAL,
                            "hidden",
                            fsearch_query_matcher_hidden,
                            NULL,
                            flags);
}

FsearchQueryNode *
fsearch_query_node_new_size(FsearchQueryFlags flags,
                            int64_t size_start,
                            int64_t size_end,
                            FsearchQueryNodeComparison comp_type) {
    return new_numeric_node(size_start,
                            size_end,
                            comp_type,
                            "size",
                            fsearch_query_matcher_size,
                            fsearch_query_matcher_highlight_size,
                            flags);
}

FsearchQueryNode *
fsearch_query_node_new_depth(FsearchQueryFlags flags,
                             int64_t child_count_start,
                             int64_t child_count_end,
                             FsearchQueryNodeComparison comp_type) {
    return new_numeric_node(child_count_start,
                            child_count_end,
                            comp_type,
                            "depth",
                            fsearch_query_matcher_depth,
                            NULL,
                            flags);
}

FsearchQueryNode *
fsearch_query_node_new_name_length(FsearchQueryFlags flags,
                                   int64_t length_start,
                                   int64_t length_end,
                                   FsearchQueryNodeComparison comp_type) {
    return new_numeric_node(length_start,
                            length_end,
                            comp_type,
                            "name_length",
                            fsearch_query_matcher_name_length,
                            NULL,
                            flags);
}

FsearchQueryNode *
fsearch_query_node_new_result_limit(int64_t limit, FsearchQueryFlags flags) {
    FsearchQueryNode *qnode = fsearch_query_node_new_match_everything(flags);
    qnode->result_limit = limit;
    qnode->has_result_limit = true;
    return qnode;
}

FsearchQueryNode *
fsearch_query_node_new_duplicates(uint32_t duplicate_flags, FsearchQueryFlags flags) {
    // The query removes all others at the end
    FsearchQueryNode *qnode = fsearch_query_node_new_match_everything(flags);
    qnode->duplicate_flags = duplicate_flags;
    return qnode;
}

FsearchQueryNode *
fsearch_query_node_new_child(FsearchQuery *child_query, FsearchQueryFlags flags) {
    FsearchQueryNode *qnode = calloc(1, sizeof(FsearchQueryNode));
    g_assert(qnode);
    qnode->type = FSEARCH_QUERY_NODE_TYPE_QUERY;
    qnode->needle = g_strdup("");
    qnode->description = g_string_new("child");
    qnode->search_func = fsearch_query_matcher_child;
    qnode->child_query = child_query;
    qnode->flags = flags;
    return qnode;
}

FsearchQueryNode *
fsearch_query_node_new_childcount(FsearchQueryFlags flags,
                                  int64_t child_count_start,
                                  int64_t child_count_end,
                                  FsearchQueryNodeComparison comp_type) {
    return new_numeric_node(child_count_start,
                            child_count_end,
                            comp_type,
                            "childcount",
                            fsearch_query_matcher_childcount,
                            NULL,
                            flags);
}

FsearchQueryNode *
fsearch_query_node_new_childfilecount(FsearchQueryFlags flags,
                                      int64_t child_file_count_start,
                                      int64_t child_file_count_end,
                                      FsearchQueryNodeComparison comp_type) {
    return new_numeric_node(child_file_count_start,
                            child_file_count_end,
                            comp_type,
                            "childfilecount",
                            fsearch_query_matcher_childfilecount,
                            NULL,
                            flags);
}

FsearchQueryNode *
fsearch_query_node_new_childfoldercount(FsearchQueryFlags flags,
                                        int64_t child_folder_count_start,
                                        int64_t child_folder_count_end,
                                        FsearchQueryNodeComparison comp_type) {
    return new_numeric_node(child_folder_count_start,
                            child_folder_count_end,
                            comp_type,
                            "childfoldercount",
                            fsearch_query_matcher_childfoldercount,
                            NULL,
                            flags);
}

FsearchQueryNode *
fsearch_query_node_new_operator(FsearchQueryNodeOperator operator) {
    g_assert(operator== FSEARCH_QUERY_NODE_OPERATOR_AND || operator== FSEARCH_QUERY_NODE_OPERATOR_OR ||
        operator== FSEARCH_QUERY_NODE_OPERATOR_NOT);
    FsearchQueryNode *qnode = calloc(1, sizeof(FsearchQueryNode));
    g_assert(qnode);
    qnode->description = g_string_new(operator == FSEARCH_QUERY_NODE_OPERATOR_AND
                                          ? "AND"
                                          : (operator == FSEARCH_QUERY_NODE_OPERATOR_OR ? "OR" : "NOT")
        );
    qnode->type = FSEARCH_QUERY_NODE_TYPE_OPERATOR;
    qnode->operator =
        operator;
    return qnode;
}

FsearchQueryNode *
fsearch_query_node_new_match_nothing(void) {
    FsearchQueryNode *qnode = calloc(1, sizeof(FsearchQueryNode));
    g_assert(qnode);

    qnode->description = g_string_new("match_nothing");
    qnode->type = FSEARCH_QUERY_NODE_TYPE_QUERY;
    qnode->search_func = fsearch_query_matcher_false;
    qnode->highlight_func = fsearch_query_matcher_highlight_none;
    qnode->flags = 0;
    return qnode;
}

FsearchQueryNode *
fsearch_query_node_new_match_everything(FsearchQueryFlags flags) {
    FsearchQueryNode *qnode = calloc(1, sizeof(FsearchQueryNode));
    g_assert(qnode);

    qnode->description = g_string_new("match_everything");
    qnode->type = FSEARCH_QUERY_NODE_TYPE_QUERY;
    qnode->search_func = fsearch_query_matcher_true;
    qnode->highlight_func = fsearch_query_matcher_highlight_none;
    qnode->flags = flags;
    return qnode;
}

static FsearchQueryNode *
query_node_new_regex(const char *search_term, FsearchQueryFlags flags, uint32_t regex_options) {
    int error_code;

    PCRE2_SIZE erroroffset;
    regex_options |= PCRE2_UTF | (flags & QUERY_FLAG_MATCH_CASE ? 0 : PCRE2_CASELESS);
#ifdef PCRE2_MATCH_INVALID_UTF
    // File names can contain any bytes, without this the result is undefined if they aren't valid UTF-8
    regex_options |= PCRE2_MATCH_INVALID_UTF;
#endif
    pcre2_code *regex = pcre2_compile((PCRE2_SPTR)search_term,
                                      (PCRE2_SIZE)strlen(search_term),
                                      regex_options,
                                      &error_code,
                                      &erroroffset,
                                      NULL);
    if (!regex) {
        PCRE2_UCHAR buffer[256] = "";
        pcre2_get_error_message(error_code, buffer, sizeof(buffer));
        g_debug("[regex] PCRE2 compilation failed at offset %d. Error message: %s", (int)erroroffset, buffer);
        return fsearch_query_node_new_match_nothing();
    }

    FsearchQueryNode *qnode = calloc(1, sizeof(FsearchQueryNode));
    g_assert(qnode);

    qnode->description = g_string_new("regex");
    qnode->needle = g_strdup(search_term);
    qnode->regex = regex;
    qnode->type = FSEARCH_QUERY_NODE_TYPE_QUERY;
    qnode->flags = flags;

    if (pcre2_jit_compile(regex, PCRE2_JIT_COMPLETE) != 0) {
        g_debug("[regex] JIT compilation failed.");
        qnode->regex_jit_available = false;
    }
    else {
        qnode->regex_jit_available = true;
    }
    qnode->regex_match_data_for_threads = g_ptr_array_sized_new(FSEARCH_THREAD_LIMIT);
    g_ptr_array_set_free_func(qnode->regex_match_data_for_threads, (GDestroyNotify)pcre2_match_data_free);
    for (int32_t i = 0; i < FSEARCH_THREAD_LIMIT; i++) {
        g_ptr_array_add(qnode->regex_match_data_for_threads, pcre2_match_data_create_from_pattern(qnode->regex, NULL));
    }

    qnode->search_func = fsearch_query_matcher_regex;
    qnode->haystack_func = (FsearchQueryNodeHaystackFunc *)(flags & QUERY_FLAG_SEARCH_IN_PATH
                                                                ? fsearch_query_match_data_get_path_str
                                                                : fsearch_query_match_data_get_name_str);
    qnode->highlight_func = fsearch_query_matcher_highlight_regex;
    return qnode;
}

FsearchQueryNode *
fsearch_query_node_new_regex(const char *search_term, FsearchQueryFlags flags) {
    return query_node_new_regex(search_term, flags, 0);
}

FsearchQueryNode *
fsearch_query_node_new_parent(const char *search_term, FsearchQueryFlags flags) {
    FsearchQueryNode *qnode = calloc(1, sizeof(FsearchQueryNode));
    g_assert(qnode);
    qnode->type = FSEARCH_QUERY_NODE_TYPE_QUERY;
    node_init_needle(qnode, search_term);

    qnode->highlight_func = NULL;
    qnode->flags = flags;
    if (fsearch_string_is_ascii_icase(qnode->needle) || flags & QUERY_FLAG_MATCH_CASE) {
        qnode->search_func = flags & QUERY_FLAG_MATCH_CASE
                                 ? fsearch_query_matcher_strcmp
                                 : fsearch_query_matcher_strcasecmp;
        qnode->haystack_func = (FsearchQueryNodeHaystackFunc *)fsearch_query_match_data_get_parent_path_str;
        qnode->description = g_string_new("parent_ascii");
    }
    else {
        qnode->search_func = fsearch_query_matcher_utf_strcasecmp;
        qnode->haystack_func = (FsearchQueryNodeHaystackFunc *)fsearch_query_match_data_get_utf_parent_path_builder;
        qnode->description = g_string_new("parent_utf");
    }
    return qnode;
}

static int32_t
cmp_strcasecmp(gconstpointer a, gconstpointer b) {
    const char *aa = *(char **)a;
    const char *bb = *(char **)b;

    return strcasecmp(aa, bb);
}

static int32_t
cmp_strcmp(gconstpointer a, gconstpointer b) {
    const char *aa = *(char **)a;
    const char *bb = *(char **)b;

    return strcmp(aa, bb);
}

FsearchQueryNode *
fsearch_query_node_new_extension(const char *search_term, FsearchQueryFlags flags) {
    FsearchQueryNode *qnode = calloc(1, sizeof(FsearchQueryNode));
    g_assert(qnode);
    qnode->type = FSEARCH_QUERY_NODE_TYPE_QUERY;
    qnode->description = g_string_new("ext");
    qnode->search_func = fsearch_query_matcher_extension;
    qnode->highlight_func = fsearch_query_matcher_highlight_extension;
    qnode->flags = flags | QUERY_FLAG_FILES_ONLY;
    qnode->search_term_list = g_ptr_array_new_full(16, g_free);
    if (!search_term) {
        // Show all files with no extension
        qnode->needle = g_strdup("");
        g_ptr_array_add(qnode->search_term_list, g_strdup(""));
    }
    else {
        qnode->needle = g_strdup(search_term);
        g_auto(GStrv)
            search_terms = g_strsplit(search_term, ";", -1);
        const uint32_t num_search_terms = g_strv_length(search_terms);
        for (uint32_t i = 0; i < num_search_terms; ++i) {
            g_ptr_array_add(qnode->search_term_list, g_strdup(search_terms[i]));
        }
        g_ptr_array_sort(qnode->search_term_list, (qnode->flags & QUERY_FLAG_MATCH_CASE) ? cmp_strcmp : cmp_strcasecmp);
    }
    return qnode;
}

// File names can contain line breaks, which are characters like all others for * and ?
#define WILDCARD_REGEX_OPTIONS (PCRE2_DOTALL | PCRE2_DOLLAR_ENDONLY)

FsearchQueryNode *
fsearch_query_node_new_wildcard(const char *search_term, FsearchQueryFlags flags) {
    // We convert the wildcard pattern to a regex pattern
    // The regex engine is not only faster than fnmatch, but it also handles utf8 strings better
    // and it provides matching information, which are useful for the highlighting engine
    g_autofree char *regex_search_term = fsearch_string_convert_wildcard_to_regex_expression(search_term);
    if (!regex_search_term) {
        return fsearch_query_node_new_match_nothing();
    }
    return query_node_new_regex(regex_search_term, flags, WILDCARD_REGEX_OPTIONS);
}

static FsearchQueryNode *
query_node_new_string_comparison(const char *search_term, FsearchQueryFlags flags) {
    FsearchQueryNode *qnode = calloc(1, sizeof(FsearchQueryNode));
    g_assert(qnode);

    qnode->type = FSEARCH_QUERY_NODE_TYPE_QUERY;
    qnode->flags = flags;
    node_init_needle(qnode, search_term);

    if (fsearch_string_is_ascii_icase(search_term) || flags & QUERY_FLAG_MATCH_CASE) {
        if (flags & QUERY_FLAG_EXACT_MATCH) {
            qnode->search_func = flags & QUERY_FLAG_MATCH_CASE
                                     ? fsearch_query_matcher_strcmp
                                     : fsearch_query_matcher_strcasecmp;
        }
        else {
            qnode->search_func = flags & QUERY_FLAG_MATCH_CASE
                                     ? fsearch_query_matcher_strstr
                                     : fsearch_query_matcher_strcasestr;
        }
        qnode->haystack_func = (FsearchQueryNodeHaystackFunc *)(flags & QUERY_FLAG_SEARCH_IN_PATH
                                                                    ? fsearch_query_match_data_get_path_str
                                                                    : fsearch_query_match_data_get_name_str);
        qnode->highlight_func = fsearch_query_matcher_highlight_ascii;
        qnode->description = g_string_new("ascii_icase");
    }
    else {
        qnode->search_func = flags & QUERY_FLAG_EXACT_MATCH
                                 ? fsearch_query_matcher_utf_strcasecmp
                                 : fsearch_query_matcher_utf_strcasestr;
        qnode->haystack_func = (FsearchQueryNodeHaystackFunc *)(flags & QUERY_FLAG_SEARCH_IN_PATH
                                                                    ? fsearch_query_match_data_get_utf_path_builder
                                                                    : fsearch_query_match_data_get_utf_name_builder);
        qnode->highlight_func = NULL;
        qnode->description = g_string_new("utf_icase");
    }
    return qnode;
}

// Takes ownership of `file_test`
static FsearchQueryNode *
new_file_test_node(FsearchFileTest *file_test, const char *description, const char *search_term, FsearchQueryFlags flags) {
    if (!file_test) {
        // Not a valid regular expression
        return fsearch_query_node_new_match_nothing();
    }
    FsearchQueryNode *qnode = calloc(1, sizeof(FsearchQueryNode));
    g_assert(qnode);
    qnode->type = FSEARCH_QUERY_NODE_TYPE_QUERY;
    qnode->description = g_string_new(description);
    qnode->needle = g_strdup(search_term);
    qnode->file_test = file_test;
    qnode->search_func = fsearch_query_matcher_file_test;
    qnode->highlight_func = fsearch_query_matcher_highlight_none;
    qnode->flags = flags;
    return qnode;
}

static FsearchQueryFlags
apply_auto_match_case(const char *search_term, FsearchQueryFlags flags) {
    if (flags & QUERY_FLAG_AUTO_MATCH_CASE && fsearch_string_utf8_has_upper(search_term)) {
        flags |= QUERY_FLAG_MATCH_CASE;
    }
    return flags;
}

FsearchQueryNode *
fsearch_query_node_new_contenttype(const char *search_term, FsearchQueryFlags flags) {
    return new_file_test_node(fsearch_file_test_new_content_type(search_term, flags), "contenttype", search_term, flags);
}

FsearchQueryNode *
fsearch_query_node_new_content(const char *search_term, FsearchQueryFlags flags) {
    flags = apply_auto_match_case(search_term, flags) | QUERY_FLAG_FILES_ONLY;
    return new_file_test_node(fsearch_file_test_new_content(search_term, flags), "content", search_term, flags);
}

FsearchQueryNode *
fsearch_query_node_new_media_text(FsearchMediaText property, const char *search_term, FsearchQueryFlags flags) {
    flags = apply_auto_match_case(search_term, flags) | QUERY_FLAG_FILES_ONLY;
    return new_file_test_node(fsearch_file_test_new_media_text(property, search_term, flags), "tag", search_term, flags);
}

FsearchQueryNode *
fsearch_query_node_new_media_number(FsearchMediaNumber property,
                                    int64_t start,
                                    int64_t end,
                                    FsearchQueryNodeComparison comp_type,
                                    FsearchQueryFlags flags) {
    int64_t min = INT64_MIN;
    int64_t max = INT64_MAX;
    switch (comp_type) {
    case FSEARCH_QUERY_NODE_COMPARISON_GREATER:
        min = start < INT64_MAX ? start + 1 : start;
        break;
    case FSEARCH_QUERY_NODE_COMPARISON_GREATER_EQ:
        min = start;
        break;
    case FSEARCH_QUERY_NODE_COMPARISON_SMALLER:
        max = start > INT64_MIN ? start - 1 : start;
        break;
    case FSEARCH_QUERY_NODE_COMPARISON_SMALLER_EQ:
        max = start;
        break;
    case FSEARCH_QUERY_NODE_COMPARISON_RANGE:
        min = start;
        max = end > INT64_MIN ? end - 1 : end;
        break;
    case FSEARCH_QUERY_NODE_COMPARISON_EQUAL:
    default:
        min = start;
        max = start;
        break;
    }
    g_autofree char *needle = get_needle_description_for_comparison_type(start, end, comp_type);
    return new_file_test_node(fsearch_file_test_new_media_number(property, min, max),
                              "media",
                              needle,
                              flags | QUERY_FLAG_FILES_ONLY);
}

FsearchQueryNode *
fsearch_query_node_new_media_orientation(FsearchMediaOrientation orientation, FsearchQueryFlags flags) {
    return new_file_test_node(fsearch_file_test_new_media_orientation(orientation),
                              "orientation",
                              "",
                              flags | QUERY_FLAG_FILES_ONLY);
}

// The start and the end of a word. If the search term itself starts with something else than a letter or a digit, there's no
// word which could be cut in half. "_" separates words, since it's often used instead of a space in file names.
#define WORD_CHARACTERS "\\p{L}\\p{M}\\p{N}"
#define WORD_START "(?:(?<![" WORD_CHARACTERS "])|(?![" WORD_CHARACTERS "]))"
#define WORD_END "(?:(?![" WORD_CHARACTERS "])|(?<![" WORD_CHARACTERS "]))"

static FsearchQueryNode *
query_node_new_with_position(const char *search_term, FsearchQueryFlags flags) {
    g_autofree char *pattern = NULL;
    uint32_t regex_options = 0;
    if (flags & QUERY_FLAG_REGEX) {
        pattern = g_strdup(search_term);
    }
    else if (fsearch_string_has_wildcards(search_term)) {
        // "^...$" -> "...", the flags decide about the position
        g_autofree char *anchored = fsearch_string_convert_wildcard_to_regex_expression(search_term);
        pattern = g_strndup(anchored + 1, strlen(anchored) - 2);
        regex_options = WILDCARD_REGEX_OPTIONS;
    }
    else {
        pattern = g_regex_escape_string(search_term, -1);
        if (flags & QUERY_FLAG_EXACT_MATCH) {
            flags |= QUERY_FLAG_STARTS_WITH | QUERY_FLAG_ENDS_WITH;
        }
    }

    g_autofree char *positioned = g_strdup_printf("%s%s(?:%s)%s%s",
                                                  flags & QUERY_FLAG_STARTS_WITH ? "^" : "",
                                                  flags & QUERY_FLAG_WHOLE_WORD ? WORD_START : "",
                                                  pattern,
                                                  flags & QUERY_FLAG_WHOLE_WORD ? WORD_END : "",
                                                  flags & QUERY_FLAG_ENDS_WITH ? "\\z" : "");
    return query_node_new_regex(positioned, flags, regex_options);
}

FsearchQueryNode *
fsearch_query_node_new(const char *search_term, FsearchQueryFlags flags) {
    const bool has_separator = strchr(search_term, G_DIR_SEPARATOR) ? 1 : 0;

    const bool triggers_auto_match_case = !(flags & QUERY_FLAG_MATCH_CASE) && flags & QUERY_FLAG_AUTO_MATCH_CASE
                                          && fsearch_string_utf8_has_upper(search_term);
    const bool triggers_auto_match_path = !(flags & QUERY_FLAG_SEARCH_IN_PATH) && flags & QUERY_FLAG_AUTO_SEARCH_IN_PATH
                                          && has_separator;

    if (triggers_auto_match_path) {
        flags |= QUERY_FLAG_SEARCH_IN_PATH;
    }
    if (triggers_auto_match_case) {
        flags |= QUERY_FLAG_MATCH_CASE;
    }

    g_autoptr(GString) plain_search_term = NULL;
    if (flags & QUERY_FLAG_IGNORE_ACCENTS) {
        plain_search_term = g_string_new(NULL);
        fsearch_utf_remove_accents(search_term, plain_search_term, NULL);
        search_term = plain_search_term->str;
    }

    const bool has_position = flags & (QUERY_FLAG_WHOLE_WORD | QUERY_FLAG_STARTS_WITH | QUERY_FLAG_ENDS_WITH);
    // The matchers for case-insensitive Unicode strings only work with the original name
    const bool needs_unicode_matcher = flags & QUERY_FLAG_IGNORE_ACCENTS && !(flags & QUERY_FLAG_MATCH_CASE)
                                    && !fsearch_string_is_ascii_icase(search_term);

    FsearchQueryNode *res = NULL;
    if (has_position && !fsearch_string_is_empty(search_term)) {
        res = query_node_new_with_position(search_term, flags);
    }
    else if (flags & QUERY_FLAG_REGEX) {
        res = fsearch_query_node_new_regex(search_term, flags);
    }
    else if (fsearch_string_has_wildcards(search_term)) {
        res = fsearch_query_node_new_wildcard(search_term, flags);
    }
    else if (needs_unicode_matcher) {
        res = query_node_new_with_position(search_term, flags);
    }
    else {
        res = query_node_new_string_comparison(search_term, flags);
    }
    if (res) {
        if (flags & QUERY_FLAG_IGNORE_ACCENTS && res->haystack_func) {
            res->haystack_func = (FsearchQueryNodeHaystackFunc *)(flags & QUERY_FLAG_SEARCH_IN_PATH
                                                                      ? fsearch_query_match_data_get_plain_path_str
                                                                      : fsearch_query_match_data_get_plain_name_str);
        }
        res->triggers_auto_match_case = triggers_auto_match_case;
        res->triggers_auto_match_path = triggers_auto_match_path;
    }
    return res;
}