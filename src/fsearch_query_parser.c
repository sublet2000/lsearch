#include "fsearch_query_parser.h"

#include "fsearch_duplicates.h"
#include "fsearch_filter.h"
#include "fsearch_query.h"
#include "fsearch_query_lexer.h"
#include "fsearch_query_node.h"
#include "fsearch_query_tree.h"
#include "fsearch_size_utils.h"
#include "fsearch_string_utils.h"
#include "fsearch_time_utils.h"

#include <stdbool.h>

typedef FsearchQueryNode *
(FsearchQueryComparisonNewNodeFunc)(FsearchQueryFlags,
                                    int64_t,
                                    int64_t,
                                    FsearchQueryNodeComparison);
typedef bool
(FsearchQueryIntegerParserFunc)(const char *, int64_t *, int64_t *);

static GList *
parse_open_bracket(FsearchQueryParseContext *parse_ctx);

static GList *
parse_close_bracket(FsearchQueryParseContext *parse_ctx);

static GList *
parse_operator(FsearchQueryParseContext *parse_ctx, FsearchQueryToken token);

static GList *
parse_word(GString *field_name, FsearchQueryFlags flags);

static GList *
parse_field(FsearchQueryParseContext *parse_ctx, GString *field_name, bool is_empty_field, FsearchQueryFlags flags);

static GList *
parse_modifier(FsearchQueryParseContext *parse_ctx, bool is_empty_field, FsearchQueryFlags flags);

static GList *
parse_function_date_modified(FsearchQueryParseContext *parse_ctx, bool is_empty_field, FsearchQueryFlags flags);

static GList *
parse_function_date_created(FsearchQueryParseContext *parse_ctx, bool is_empty_field, FsearchQueryFlags flags);

static GList *
parse_function_date_accessed(FsearchQueryParseContext *parse_ctx, bool is_empty_field, FsearchQueryFlags flags);
static GList *
parse_function_date_run(FsearchQueryParseContext *parse_ctx, bool is_empty_field, FsearchQueryFlags flags);

static GList *
parse_function_run_count(FsearchQueryParseContext *parse_ctx, bool is_empty_field, FsearchQueryFlags flags);

static GList *
parse_function_owner(FsearchQueryParseContext *parse_ctx, bool is_empty_field, FsearchQueryFlags flags);

static GList *
parse_function_permissions(FsearchQueryParseContext *parse_ctx, bool is_empty_field, FsearchQueryFlags flags);

static GList *
parse_function_file_list(FsearchQueryParseContext *parse_ctx, bool is_empty_field, FsearchQueryFlags flags);

static GList *
parse_function_hidden(FsearchQueryParseContext *parse_ctx, bool is_empty_field, FsearchQueryFlags flags);

static GList *
parse_function_depth(FsearchQueryParseContext *parse_ctx, bool is_empty_field, FsearchQueryFlags flags);

static GList *
parse_function_size(FsearchQueryParseContext *parse_ctx, bool is_empty_field, FsearchQueryFlags flags);

static GList *
parse_function_empty(FsearchQueryParseContext *parse_ctx, bool is_empty_field, FsearchQueryFlags flags);

static GList *
parse_function_childcount(FsearchQueryParseContext *parse_ctx, bool is_empty_field, FsearchQueryFlags flags);

static GList *
parse_function_childfilecount(FsearchQueryParseContext *parse_ctx, bool is_empty_field, FsearchQueryFlags flags);

static GList *
parse_function_childfoldercount(FsearchQueryParseContext *parse_ctx, bool is_empty_field, FsearchQueryFlags flags);

static GList *
parse_function_child(FsearchQueryParseContext *parse_ctx, bool is_empty_field, FsearchQueryFlags flags);

static GList *
parse_function_child_file(FsearchQueryParseContext *parse_ctx, bool is_empty_field, FsearchQueryFlags flags);

static GList *
parse_function_child_folder(FsearchQueryParseContext *parse_ctx, bool is_empty_field, FsearchQueryFlags flags);

static GList *
parse_function_name_length(FsearchQueryParseContext *parse_ctx, bool is_empty_field, FsearchQueryFlags flags);

static GList *
parse_function_count(FsearchQueryParseContext *parse_ctx, bool is_empty_field, FsearchQueryFlags flags);

static GList *
parse_function_contenttype(FsearchQueryParseContext *parse_ctx, bool is_empty_field, FsearchQueryFlags flags);

static GList *
parse_function_content(FsearchQueryParseContext *parse_ctx, bool is_empty_field, FsearchQueryFlags flags);

static GList *
parse_function_dupe(FsearchQueryParseContext *parse_ctx, bool is_empty_field, FsearchQueryFlags flags);

static GList *
parse_function_namepartdupe(FsearchQueryParseContext *parse_ctx, bool is_empty_field, FsearchQueryFlags flags);

static GList *
parse_function_sizedupe(FsearchQueryParseContext *parse_ctx, bool is_empty_field, FsearchQueryFlags flags);

static GList *
parse_function_dmdupe(FsearchQueryParseContext *parse_ctx, bool is_empty_field, FsearchQueryFlags flags);

static GList *
parse_function_dcdupe(FsearchQueryParseContext *parse_ctx, bool is_empty_field, FsearchQueryFlags flags);

static GList *
parse_function_width(FsearchQueryParseContext *parse_ctx, bool is_empty_field, FsearchQueryFlags flags);

static GList *
parse_function_height(FsearchQueryParseContext *parse_ctx, bool is_empty_field, FsearchQueryFlags flags);

static GList *
parse_function_bitdepth(FsearchQueryParseContext *parse_ctx, bool is_empty_field, FsearchQueryFlags flags);

static GList *
parse_function_length(FsearchQueryParseContext *parse_ctx, bool is_empty_field, FsearchQueryFlags flags);

static GList *
parse_function_bitrate(FsearchQueryParseContext *parse_ctx, bool is_empty_field, FsearchQueryFlags flags);

static GList *
parse_function_track(FsearchQueryParseContext *parse_ctx, bool is_empty_field, FsearchQueryFlags flags);

static GList *
parse_function_year(FsearchQueryParseContext *parse_ctx, bool is_empty_field, FsearchQueryFlags flags);

static GList *
parse_function_title(FsearchQueryParseContext *parse_ctx, bool is_empty_field, FsearchQueryFlags flags);

static GList *
parse_function_artist(FsearchQueryParseContext *parse_ctx, bool is_empty_field, FsearchQueryFlags flags);

static GList *
parse_function_album(FsearchQueryParseContext *parse_ctx, bool is_empty_field, FsearchQueryFlags flags);

static GList *
parse_function_genre(FsearchQueryParseContext *parse_ctx, bool is_empty_field, FsearchQueryFlags flags);

static GList *
parse_function_comment(FsearchQueryParseContext *parse_ctx, bool is_empty_field, FsearchQueryFlags flags);

static GList *
parse_function_dimensions(FsearchQueryParseContext *parse_ctx, bool is_empty_field, FsearchQueryFlags flags);

static GList *
parse_function_orientation(FsearchQueryParseContext *parse_ctx, bool is_empty_field, FsearchQueryFlags flags);

static GList *
parse_function_extension(FsearchQueryParseContext *parse_ctx, bool is_empty_field, FsearchQueryFlags flags);

static GList *
parse_function_parent(FsearchQueryParseContext *parse_ctx, bool is_empty_field, FsearchQueryFlags flags);

static GList *
get_implicit_and_if_necessary(FsearchQueryParseContext *parse_ctx,
                              FsearchQueryToken last_token,
                              FsearchQueryToken next_token);

typedef GList *
(FsearchTokenFunctionParser)(FsearchQueryParseContext *parse_ctx, bool, FsearchQueryFlags);

typedef enum {
    ADD_FLAG,
    REMOVE_FLAG,
} FsearchQueryFlagOperation;

typedef struct FsearchTokenModifier {
    const char *name;
    FsearchQueryFlags flag;
    FsearchQueryFlagOperation flag_operation;
} FsearchTokenModifier;

typedef struct FsearchTokenFunction {
    const char *name;
    FsearchTokenFunctionParser *parser;
} FsearchTokenFunction;

FsearchTokenModifier supported_modifiers[] = {
    {"case", QUERY_FLAG_MATCH_CASE, ADD_FLAG},
    {"nocase", QUERY_FLAG_MATCH_CASE, REMOVE_FLAG},
    {"exact", QUERY_FLAG_EXACT_MATCH, ADD_FLAG},
    {"file", QUERY_FLAG_FILES_ONLY, ADD_FLAG},
    {"nofileonly", QUERY_FLAG_FILES_ONLY, REMOVE_FLAG},
    {"files", QUERY_FLAG_FILES_ONLY, ADD_FLAG},
    {"nofilesonly", QUERY_FLAG_FILES_ONLY, REMOVE_FLAG},
    {"folder", QUERY_FLAG_FOLDERS_ONLY, ADD_FLAG},
    {"nofolderonly", QUERY_FLAG_FOLDERS_ONLY, REMOVE_FLAG},
    {"folders", QUERY_FLAG_FOLDERS_ONLY, ADD_FLAG},
    {"nofoldersonly", QUERY_FLAG_FOLDERS_ONLY, REMOVE_FLAG},
    {"path", QUERY_FLAG_SEARCH_IN_PATH, ADD_FLAG},
    {"nopath", QUERY_FLAG_SEARCH_IN_PATH, REMOVE_FLAG},
    {"regex", QUERY_FLAG_REGEX, ADD_FLAG},
    {"noregex", QUERY_FLAG_REGEX, REMOVE_FLAG},
    {"wholeword", QUERY_FLAG_WHOLE_WORD, ADD_FLAG},
    {"ww", QUERY_FLAG_WHOLE_WORD, ADD_FLAG},
    {"nowholeword", QUERY_FLAG_WHOLE_WORD, REMOVE_FLAG},
    {"noww", QUERY_FLAG_WHOLE_WORD, REMOVE_FLAG},
    {"startwith", QUERY_FLAG_STARTS_WITH, ADD_FLAG},
    {"startswith", QUERY_FLAG_STARTS_WITH, ADD_FLAG},
    {"endwith", QUERY_FLAG_ENDS_WITH, ADD_FLAG},
    {"endswith", QUERY_FLAG_ENDS_WITH, ADD_FLAG},
    {"accents", QUERY_FLAG_IGNORE_ACCENTS, REMOVE_FLAG},
    {"noaccents", QUERY_FLAG_IGNORE_ACCENTS, ADD_FLAG},
    {"diacritics", QUERY_FLAG_IGNORE_ACCENTS, REMOVE_FLAG},
    {"nodiacritics", QUERY_FLAG_IGNORE_ACCENTS, ADD_FLAG},
};

FsearchTokenFunction supported_functions[] = {
    {"child", parse_function_child},
    {"childfile", parse_function_child_file},
    {"childfolder", parse_function_child_folder},
    {"childcount", parse_function_childcount},
    {"childfilecount", parse_function_childfilecount},
    {"childfoldercount", parse_function_childfoldercount},
    {"content", parse_function_content},
    {"contenttype", parse_function_contenttype},
    {"count", parse_function_count},
    {"dupe", parse_function_dupe},
    {"namepartdupe", parse_function_namepartdupe},
    {"sizedupe", parse_function_sizedupe},
    {"dmdupe", parse_function_dmdupe},
    {"dcdupe", parse_function_dcdupe},
    {"depth", parse_function_depth},
    {"dm", parse_function_date_modified},
    {"datemodified", parse_function_date_modified},
    {"dc", parse_function_date_created},
    {"datecreated", parse_function_date_created},
    {"da", parse_function_date_accessed},
    {"dateaccessed", parse_function_date_accessed},
    {"dr", parse_function_date_run},
    {"daterun", parse_function_date_run},
    {"filelist", parse_function_file_list},
    {"filelistfilename", parse_function_file_list},
    {"hidden", parse_function_hidden},
    {"owner", parse_function_owner},
    {"perm", parse_function_permissions},
    {"empty", parse_function_empty},
    {"ext", parse_function_extension},
    {"len", parse_function_name_length},
    {"parent", parse_function_parent},
    {"parents", parse_function_depth},
    {"runcount", parse_function_run_count},
    {"size", parse_function_size},
    {"width", parse_function_width},
    {"height", parse_function_height},
    {"bitdepth", parse_function_bitdepth},
    {"length", parse_function_length},
    {"bitrate", parse_function_bitrate},
    {"track", parse_function_track},
    {"year", parse_function_year},
    {"title", parse_function_title},
    {"artist", parse_function_artist},
    {"album", parse_function_album},
    {"genre", parse_function_genre},
    {"comment", parse_function_comment},
    {"dimensions", parse_function_dimensions},
    {"orientation", parse_function_orientation},
};

static GList *
new_list(void *element) {
    return element ? g_list_append(NULL, element) : NULL;
}

static GList *
append_to_list_if_nonnull(GList *list, void *element) {
    return element ? g_list_append(list, element) : list;
}

static bool
expect_word(FsearchQueryLexer *lexer, GString **string) {
    if (fsearch_query_lexer_get_next_token(lexer, string) == FSEARCH_QUERY_TOKEN_WORD) {
        return true;
    }
    return false;
}

// Colons are part of the word instead of the end of a name, for functions with values like 3:20 or http://
static FsearchQueryToken
get_next_token_with_colons(FsearchQueryLexer *lexer, GString **string) {
    FsearchQueryToken token = fsearch_query_lexer_get_next_token(lexer, string);
    while (token == FSEARCH_QUERY_TOKEN_FIELD) {
        g_autoptr(GString) next = NULL;
        token = fsearch_query_lexer_get_next_token(lexer, &next);
        g_string_append_printf(*string, ":%s", next ? next->str : "");
        if (token != FSEARCH_QUERY_TOKEN_FIELD && token != FSEARCH_QUERY_TOKEN_FIELD_EMPTY) {
            return FSEARCH_QUERY_TOKEN_WORD;
        }
    }
    if (token == FSEARCH_QUERY_TOKEN_FIELD_EMPTY) {
        g_string_append_c(*string, ':');
        return FSEARCH_QUERY_TOKEN_WORD;
    }
    return token;
}

static FsearchQueryNode *
parse_numeric_field_with_optional_range(const char *field_name,
                                        FsearchQueryIntegerParserFunc parse_value_func,
                                        FsearchQueryComparisonNewNodeFunc new_node_func,
                                        GString *string,
                                        FsearchQueryFlags flags) {
    g_auto(GStrv)
        elements = g_strsplit(string->str, "..", 2);
    if (!elements || !elements[0]) {
        goto fail;
    }

    int64_t start = 0;
    int64_t end = 0;
    FsearchQueryNodeComparison comp_type = FSEARCH_QUERY_NODE_COMPARISON_EQUAL;

    if (fsearch_string_is_empty(elements[0])) {
        // query starts with ..
        // e.g. dm:..january
        start = 0;
        comp_type = FSEARCH_QUERY_NODE_COMPARISON_RANGE;
    }
    else {
        if (parse_value_func(elements[0], &start, &end)) {
            comp_type = FSEARCH_QUERY_NODE_COMPARISON_RANGE;
        }
        else {
            goto fail;
        }
    }

    if (elements[1]) {
        if (fsearch_string_is_empty(elements[1])) {
            // query ends with ..
            // e.g. dm:january..
            end = INT32_MAX;
            comp_type = FSEARCH_QUERY_NODE_COMPARISON_GREATER_EQ;
        }
        else {
            if (parse_value_func(elements[1], NULL, &end)) {
                comp_type = FSEARCH_QUERY_NODE_COMPARISON_RANGE;
            }
            else {
                goto fail;
            }
        }
    }

    if (start == end) {
        comp_type = FSEARCH_QUERY_NODE_COMPARISON_EQUAL;
    }

    return new_node_func(flags, start, end, comp_type);

fail:
    g_debug("[%s:] invalid argument: %s", field_name, string->str);
    return fsearch_query_node_new_match_nothing();
}

static bool
parse_integer(const char *str, int64_t *num_out, int64_t *num_2_out) {
    char *num_suffix = NULL;
    int64_t num = strtoll(str, &num_suffix, 10);
    if (num_suffix == str) {
        // Failed to parse a number
        return false;
    }
    if (num_suffix && num_suffix[0] != '\0') {
        // We don't accept numbers followed by non-digit characters
        return false;
    }
    if (num_out) {
        *num_out = num;
    }
    if (num_2_out) {
        // The end of a range isn't part of it, but 1..3 has to include 3
        *num_2_out = num < INT64_MAX ? num + 1 : num;
    }
    return true;
}

static bool
parse_size(const char *str, int64_t *size_out, int64_t *size_end_out) {
    if (!fsearch_size_parse(str, size_out, size_end_out)) {
        return false;
    }
    // Like parse_integer(), the names of sizes already are ranges
    if (size_end_out && *size_end_out < INT64_MAX && !fsearch_size_parse_constant(str, NULL, NULL)) {
        ++*size_end_out;
    }
    return true;
}

static bool
parse_duration(const char *str, int64_t *num_out, int64_t *num_2_out);

static GList *
parse_numeric_function(FsearchQueryParseContext *parse_ctx,
                       bool is_empty_field,
                       FsearchQueryFlags flags,
                       const char *field_name,
                       FsearchQueryComparisonNewNodeFunc new_node_func,
                       FsearchQueryIntegerParserFunc parse_value_func) {
    if (is_empty_field) {
        // we want to match every entry for an empty numeric field
        return new_list(fsearch_query_node_new_match_everything(flags));
    }
    g_autoptr(GString) token_value = NULL;
    const bool has_colons = parse_value_func == parse_duration;
    FsearchQueryToken token = has_colons ? get_next_token_with_colons(parse_ctx->lexer, &token_value)
                                         : fsearch_query_lexer_get_next_token(parse_ctx->lexer, &token_value);
    FsearchQueryNodeComparison comp_type = FSEARCH_QUERY_NODE_COMPARISON_EQUAL;
    switch (token) {
    case FSEARCH_QUERY_TOKEN_EQUAL:
        comp_type = FSEARCH_QUERY_NODE_COMPARISON_EQUAL;
        break;
    case FSEARCH_QUERY_TOKEN_SMALLER:
        comp_type = FSEARCH_QUERY_NODE_COMPARISON_SMALLER;
        break;
    case FSEARCH_QUERY_TOKEN_SMALLER_EQ:
        comp_type = FSEARCH_QUERY_NODE_COMPARISON_SMALLER_EQ;
        break;
    case FSEARCH_QUERY_TOKEN_GREATER:
        comp_type = FSEARCH_QUERY_NODE_COMPARISON_GREATER;
        break;
    case FSEARCH_QUERY_TOKEN_GREATER_EQ:
        comp_type = FSEARCH_QUERY_NODE_COMPARISON_GREATER_EQ;
        break;
    case FSEARCH_QUERY_TOKEN_WORD:
        // query has the form of field:<val> or field:<opt_val_1>..<opt_val_2>
        return new_list(
            parse_numeric_field_with_optional_range(field_name, parse_value_func, new_node_func, token_value, flags));
    default:
        g_debug("[%s:] invalid or missing argument", field_name);
        return new_list(fsearch_query_node_new_match_nothing());
    }

    g_autoptr(GString) next_token_value = NULL;
    token = has_colons ? get_next_token_with_colons(parse_ctx->lexer, &next_token_value)
                       : fsearch_query_lexer_get_next_token(parse_ctx->lexer, &next_token_value);
    if (token == FSEARCH_QUERY_TOKEN_WORD) {
        int64_t val_1 = 0;
        int64_t val_2 = 0;
        if (parse_value_func(next_token_value->str, &val_1, &val_2)) {
            if (parse_value_func == fsearch_date_time_parse_interval) {
                // Until the end of the day, month, etc.
                if (comp_type == FSEARCH_QUERY_NODE_COMPARISON_SMALLER_EQ) {
                    val_1 = val_2;
                    comp_type = FSEARCH_QUERY_NODE_COMPARISON_SMALLER;
                }
            }
            else if (parse_value_func == parse_size && fsearch_size_parse_constant(next_token_value->str, NULL, NULL)) {
                // The name of a size stands for a range: larger than "small" means larger than all small sizes
                if (comp_type == FSEARCH_QUERY_NODE_COMPARISON_EQUAL) {
                    comp_type = FSEARCH_QUERY_NODE_COMPARISON_RANGE;
                }
                else if (comp_type == FSEARCH_QUERY_NODE_COMPARISON_GREATER) {
                    val_1 = val_2;
                    comp_type = FSEARCH_QUERY_NODE_COMPARISON_GREATER_EQ;
                }
                else if (comp_type == FSEARCH_QUERY_NODE_COMPARISON_SMALLER_EQ) {
                    val_1 = val_2;
                    comp_type = FSEARCH_QUERY_NODE_COMPARISON_SMALLER;
                }
            }
            return new_list(new_node_func(flags, val_1, val_2, comp_type));
        }
    }

    return new_list(fsearch_query_node_new_match_nothing());
}

static GList *
parse_function_size(FsearchQueryParseContext *parse_ctx, bool is_empty_field, FsearchQueryFlags flags) {
    return parse_numeric_function(parse_ctx,
                                  is_empty_field,
                                  flags,
                                  "size",
                                  fsearch_query_node_new_size,
                                  parse_size);
}

static GList *
parse_function_empty(FsearchQueryParseContext *parse_ctx, bool is_empty_field, FsearchQueryFlags flags) {
    return new_list(fsearch_query_node_new_childcount(flags, 0, 0, FSEARCH_QUERY_NODE_COMPARISON_EQUAL));
}

static GList *
parse_function_depth(FsearchQueryParseContext *parse_ctx, bool is_empty_field, FsearchQueryFlags flags) {
    return parse_numeric_function(parse_ctx,
                                  is_empty_field,
                                  flags,
                                  "depth",
                                  fsearch_query_node_new_depth,
                                  parse_integer);
}

static GList *
parse_function_name_length(FsearchQueryParseContext *parse_ctx, bool is_empty_field, FsearchQueryFlags flags) {
    return parse_numeric_function(parse_ctx,
                                  is_empty_field,
                                  flags,
                                  "len",
                                  fsearch_query_node_new_name_length,
                                  parse_integer);
}

static GList *
parse_function_count(FsearchQueryParseContext *parse_ctx, bool is_empty_field, FsearchQueryFlags flags) {
    if (is_empty_field) {
        return new_list(fsearch_query_node_new_match_everything(flags));
    }
    g_autoptr(GString) token_value = NULL;
    int64_t limit = 0;
    if (expect_word(parse_ctx->lexer, &token_value) && parse_integer(token_value->str, &limit, NULL) && limit >= 0) {
        return new_list(fsearch_query_node_new_result_limit(limit, flags));
    }
    return new_list(fsearch_query_node_new_match_nothing());
}

static GList *
parse_duplicate_function(uint32_t duplicate_flags, FsearchQueryFlags flags) {
    if (flags & QUERY_FLAG_MATCH_CASE) {
        duplicate_flags |= FSEARCH_DUPLICATE_MATCH_CASE;
    }
    return new_list(fsearch_query_node_new_duplicates(duplicate_flags, flags));
}

static GList *
parse_function_dupe(FsearchQueryParseContext *parse_ctx, bool is_empty_field, FsearchQueryFlags flags) {
    return parse_duplicate_function(FSEARCH_DUPLICATE_NAME, flags);
}

static GList *
parse_function_namepartdupe(FsearchQueryParseContext *parse_ctx, bool is_empty_field, FsearchQueryFlags flags) {
    return parse_duplicate_function(FSEARCH_DUPLICATE_NAME_PART, flags);
}

static GList *
parse_function_sizedupe(FsearchQueryParseContext *parse_ctx, bool is_empty_field, FsearchQueryFlags flags) {
    return parse_duplicate_function(FSEARCH_DUPLICATE_SIZE, flags);
}

static GList *
parse_function_dmdupe(FsearchQueryParseContext *parse_ctx, bool is_empty_field, FsearchQueryFlags flags) {
    return parse_duplicate_function(FSEARCH_DUPLICATE_DATE_MODIFIED, flags);
}

static GList *
parse_function_dcdupe(FsearchQueryParseContext *parse_ctx, bool is_empty_field, FsearchQueryFlags flags) {
    return parse_duplicate_function(FSEARCH_DUPLICATE_DATE_CREATED, flags);
}

// Seconds, or minutes and seconds like 3:20
static bool
parse_duration(const char *str, int64_t *num_out, int64_t *num_2_out) {
    g_auto(GStrv) parts = g_strsplit(str, ":", 3);
    int64_t seconds = 0;
    for (uint32_t i = 0; parts[i]; ++i) {
        int64_t num = 0;
        if (!parse_integer(parts[i], &num, NULL) || num < 0 || num > INT32_MAX) {
            return false;
        }
        seconds = seconds * 60 + num;
    }
    if (num_out) {
        *num_out = seconds;
    }
    if (num_2_out) {
        *num_2_out = seconds + 1;
    }
    return parts[0] != NULL;
}

static FsearchQueryNode *
new_width_node(FsearchQueryFlags flags, int64_t start, int64_t end, FsearchQueryNodeComparison comp_type) {
    return fsearch_query_node_new_media_number(FSEARCH_MEDIA_WIDTH, start, end, comp_type, flags);
}

static GList *
parse_function_width(FsearchQueryParseContext *parse_ctx, bool is_empty_field, FsearchQueryFlags flags) {
    return parse_numeric_function(parse_ctx, is_empty_field, flags, "width", new_width_node, parse_integer);
}

static FsearchQueryNode *
new_height_node(FsearchQueryFlags flags, int64_t start, int64_t end, FsearchQueryNodeComparison comp_type) {
    return fsearch_query_node_new_media_number(FSEARCH_MEDIA_HEIGHT, start, end, comp_type, flags);
}

static GList *
parse_function_height(FsearchQueryParseContext *parse_ctx, bool is_empty_field, FsearchQueryFlags flags) {
    return parse_numeric_function(parse_ctx, is_empty_field, flags, "height", new_height_node, parse_integer);
}

static FsearchQueryNode *
new_bitdepth_node(FsearchQueryFlags flags, int64_t start, int64_t end, FsearchQueryNodeComparison comp_type) {
    return fsearch_query_node_new_media_number(FSEARCH_MEDIA_BIT_DEPTH, start, end, comp_type, flags);
}

static GList *
parse_function_bitdepth(FsearchQueryParseContext *parse_ctx, bool is_empty_field, FsearchQueryFlags flags) {
    return parse_numeric_function(parse_ctx, is_empty_field, flags, "bitdepth", new_bitdepth_node, parse_integer);
}

static FsearchQueryNode *
new_length_node(FsearchQueryFlags flags, int64_t start, int64_t end, FsearchQueryNodeComparison comp_type) {
    return fsearch_query_node_new_media_number(FSEARCH_MEDIA_LENGTH, start, end, comp_type, flags);
}

static GList *
parse_function_length(FsearchQueryParseContext *parse_ctx, bool is_empty_field, FsearchQueryFlags flags) {
    return parse_numeric_function(parse_ctx, is_empty_field, flags, "length", new_length_node, parse_duration);
}

static FsearchQueryNode *
new_bitrate_node(FsearchQueryFlags flags, int64_t start, int64_t end, FsearchQueryNodeComparison comp_type) {
    return fsearch_query_node_new_media_number(FSEARCH_MEDIA_BITRATE, start, end, comp_type, flags);
}

static GList *
parse_function_bitrate(FsearchQueryParseContext *parse_ctx, bool is_empty_field, FsearchQueryFlags flags) {
    return parse_numeric_function(parse_ctx, is_empty_field, flags, "bitrate", new_bitrate_node, parse_integer);
}

static FsearchQueryNode *
new_track_node(FsearchQueryFlags flags, int64_t start, int64_t end, FsearchQueryNodeComparison comp_type) {
    return fsearch_query_node_new_media_number(FSEARCH_MEDIA_TRACK, start, end, comp_type, flags);
}

static GList *
parse_function_track(FsearchQueryParseContext *parse_ctx, bool is_empty_field, FsearchQueryFlags flags) {
    return parse_numeric_function(parse_ctx, is_empty_field, flags, "track", new_track_node, parse_integer);
}

static FsearchQueryNode *
new_year_node(FsearchQueryFlags flags, int64_t start, int64_t end, FsearchQueryNodeComparison comp_type) {
    return fsearch_query_node_new_media_number(FSEARCH_MEDIA_YEAR, start, end, comp_type, flags);
}

static GList *
parse_function_year(FsearchQueryParseContext *parse_ctx, bool is_empty_field, FsearchQueryFlags flags) {
    return parse_numeric_function(parse_ctx, is_empty_field, flags, "year", new_year_node, parse_integer);
}

static GList *
parse_media_text(FsearchQueryParseContext *parse_ctx, bool is_empty_field, FsearchMediaText property, FsearchQueryFlags flags) {
    if (is_empty_field) {
        return new_list(fsearch_query_node_new_match_everything(flags));
    }
    g_autoptr(GString) token_value = NULL;
    if (get_next_token_with_colons(parse_ctx->lexer, &token_value) == FSEARCH_QUERY_TOKEN_WORD) {
        return new_list(fsearch_query_node_new_media_text(property, token_value->str, flags));
    }
    return new_list(fsearch_query_node_new_match_nothing());
}

static GList *
parse_function_title(FsearchQueryParseContext *parse_ctx, bool is_empty_field, FsearchQueryFlags flags) {
    return parse_media_text(parse_ctx, is_empty_field, FSEARCH_MEDIA_TITLE, flags);
}

static GList *
parse_function_artist(FsearchQueryParseContext *parse_ctx, bool is_empty_field, FsearchQueryFlags flags) {
    return parse_media_text(parse_ctx, is_empty_field, FSEARCH_MEDIA_ARTIST, flags);
}

static GList *
parse_function_album(FsearchQueryParseContext *parse_ctx, bool is_empty_field, FsearchQueryFlags flags) {
    return parse_media_text(parse_ctx, is_empty_field, FSEARCH_MEDIA_ALBUM, flags);
}

static GList *
parse_function_genre(FsearchQueryParseContext *parse_ctx, bool is_empty_field, FsearchQueryFlags flags) {
    return parse_media_text(parse_ctx, is_empty_field, FSEARCH_MEDIA_GENRE, flags);
}

static GList *
parse_function_comment(FsearchQueryParseContext *parse_ctx, bool is_empty_field, FsearchQueryFlags flags) {
    return parse_media_text(parse_ctx, is_empty_field, FSEARCH_MEDIA_COMMENT, flags);
}

// <width>x<height>
static GList *
parse_function_dimensions(FsearchQueryParseContext *parse_ctx, bool is_empty_field, FsearchQueryFlags flags) {
    if (is_empty_field) {
        return new_list(fsearch_query_node_new_match_everything(flags));
    }
    g_autoptr(GString) token_value = NULL;
    if (expect_word(parse_ctx->lexer, &token_value)) {
        g_auto(GStrv) parts = g_strsplit_set(token_value->str, "xX", 2);
        int64_t width = 0;
        int64_t height = 0;
        if (parts[0] && parts[1] && parse_integer(parts[0], &width, NULL) && parse_integer(parts[1], &height, NULL)) {
            const FsearchQueryNodeComparison comp_type = FSEARCH_QUERY_NODE_COMPARISON_EQUAL;
            GList *res = new_list(fsearch_query_node_new_media_number(FSEARCH_MEDIA_WIDTH, width, width, comp_type, flags));
            res = append_to_list_if_nonnull(
                res,
                fsearch_query_node_new_media_number(FSEARCH_MEDIA_HEIGHT, height, height, comp_type, flags));
            return append_to_list_if_nonnull(res, fsearch_query_node_new_operator(FSEARCH_QUERY_NODE_OPERATOR_AND));
        }
    }
    return new_list(fsearch_query_node_new_match_nothing());
}

static GList *
parse_function_orientation(FsearchQueryParseContext *parse_ctx, bool is_empty_field, FsearchQueryFlags flags) {
    if (is_empty_field) {
        return new_list(fsearch_query_node_new_match_everything(flags));
    }
    g_autoptr(GString) token_value = NULL;
    if (expect_word(parse_ctx->lexer, &token_value)) {
        static const char *const names[] = {"landscape", "portrait", "square"};
        for (uint32_t i = 0; i < G_N_ELEMENTS(names); ++i) {
            if (g_ascii_strcasecmp(token_value->str, names[i]) == 0) {
                return new_list(fsearch_query_node_new_media_orientation((FsearchMediaOrientation)i, flags));
            }
        }
    }
    return new_list(fsearch_query_node_new_match_nothing());
}

static GList *
parse_function_childcount(FsearchQueryParseContext *parse_ctx, bool is_empty_field, FsearchQueryFlags flags) {
    return parse_numeric_function(parse_ctx,
                                  is_empty_field,
                                  flags,
                                  "childcount",
                                  fsearch_query_node_new_childcount,
                                  parse_integer);
}

static GList *
parse_function_childfilecount(FsearchQueryParseContext *parse_ctx, bool is_empty_field, FsearchQueryFlags flags) {
    return parse_numeric_function(parse_ctx,
                                  is_empty_field,
                                  flags,
                                  "childfilecount",
                                  fsearch_query_node_new_childfilecount,
                                  parse_integer);
}

static GList *
parse_function_childfoldercount(FsearchQueryParseContext *parse_ctx, bool is_empty_field, FsearchQueryFlags flags) {
    return parse_numeric_function(parse_ctx,
                                  is_empty_field,
                                  flags,
                                  "childfoldercount",
                                  fsearch_query_node_new_childfoldercount,
                                  parse_integer);
}

static GList *
parse_function_date_modified(FsearchQueryParseContext *parse_ctx, bool is_empty_field, FsearchQueryFlags flags) {
    return parse_numeric_function(parse_ctx,
                                  is_empty_field,
                                  flags,
                                  "date-modified",
                                  fsearch_query_node_new_date_modified,
                                  fsearch_date_time_parse_interval);
}

static GList *
parse_function_date_created(FsearchQueryParseContext *parse_ctx, bool is_empty_field, FsearchQueryFlags flags) {
    return parse_numeric_function(parse_ctx,
                                  is_empty_field,
                                  flags,
                                  "date-created",
                                  fsearch_query_node_new_date_created,
                                  fsearch_date_time_parse_interval);
}

static GList *
parse_function_date_accessed(FsearchQueryParseContext *parse_ctx, bool is_empty_field, FsearchQueryFlags flags) {
    return parse_numeric_function(parse_ctx,
                                  is_empty_field,
                                  flags,
                                  "date-accessed",
                                  fsearch_query_node_new_date_accessed,
                                  fsearch_date_time_parse_interval);
}

static GList *
parse_function_date_run(FsearchQueryParseContext *parse_ctx, bool is_empty_field, FsearchQueryFlags flags) {
    return parse_numeric_function(parse_ctx,
                                  is_empty_field,
                                  flags,
                                  "date-run",
                                  fsearch_query_node_new_date_run,
                                  fsearch_date_time_parse_interval);
}

static GList *
parse_function_run_count(FsearchQueryParseContext *parse_ctx, bool is_empty_field, FsearchQueryFlags flags) {
    return parse_numeric_function(parse_ctx,
                                  is_empty_field,
                                  flags,
                                  "run-count",
                                  fsearch_query_node_new_run_count,
                                  parse_integer);
}

static GList *
parse_function_owner(FsearchQueryParseContext *parse_ctx, bool is_empty_field, FsearchQueryFlags flags) {
    if (is_empty_field) {
        return new_list(fsearch_query_node_new_match_everything(flags));
    }

    g_autoptr(GString) token_value = NULL;
    if (!expect_word(parse_ctx->lexer, &token_value)) {
        return new_list(fsearch_query_node_new_match_nothing());
    }
    // owner:a;b;c -> a OR b OR c, in postfix notation
    GList *res = NULL;
    g_auto(GStrv) owners = g_strsplit(token_value->str, ";", -1);
    for (uint32_t i = 0; owners[i]; ++i) {
        const bool is_first = res == NULL;
        res = g_list_append(res, fsearch_query_node_new_owner(owners[i], flags));
        if (!is_first) {
            res = g_list_append(res, fsearch_query_node_new_operator(FSEARCH_QUERY_NODE_OPERATOR_OR));
        }
    }
    return res ? res : new_list(fsearch_query_node_new_match_nothing());
}

static GList *
parse_function_permissions(FsearchQueryParseContext *parse_ctx, bool is_empty_field, FsearchQueryFlags flags) {
    if (is_empty_field) {
        return new_list(fsearch_query_node_new_match_everything(flags));
    }

    g_autoptr(GString) token_value = NULL;
    if (expect_word(parse_ctx->lexer, &token_value)) {
        return new_list(fsearch_query_node_new_permissions(token_value->str, flags));
    }
    return new_list(fsearch_query_node_new_match_nothing());
}

static GList *
parse_function_file_list(FsearchQueryParseContext *parse_ctx, bool is_empty_field, FsearchQueryFlags flags) {
    if (is_empty_field) {
        // Everything in any file list
        return new_list(fsearch_query_node_new_file_list("", flags));
    }
    g_autoptr(GString) token_value = NULL;
    if (expect_word(parse_ctx->lexer, &token_value)) {
        return new_list(fsearch_query_node_new_file_list(token_value->str, flags));
    }
    return new_list(fsearch_query_node_new_match_nothing());
}

static GList *
parse_function_hidden(FsearchQueryParseContext *parse_ctx, bool is_empty_field, FsearchQueryFlags flags) {
    return new_list(fsearch_query_node_new_hidden(flags));
}

static GList *
parse_function_extension(FsearchQueryParseContext *parse_ctx, bool is_empty_field, FsearchQueryFlags flags) {
    if (is_empty_field) {
        // an empty field means that we want to match all files which lack file extensions
        return new_list(fsearch_query_node_new_extension(NULL, flags));
    }

    g_autoptr(GString) token_value = NULL;
    if (expect_word(parse_ctx->lexer, &token_value)) {
        return new_list(fsearch_query_node_new_extension(token_value->str, flags));
    }
    return new_list(fsearch_query_node_new_match_nothing());
}

static GList *
parse_function_content(FsearchQueryParseContext *parse_ctx, bool is_empty_field, FsearchQueryFlags flags) {
    if (is_empty_field) {
        return new_list(fsearch_query_node_new_match_everything(flags));
    }

    g_autoptr(GString) token_value = NULL;
    if (get_next_token_with_colons(parse_ctx->lexer, &token_value) == FSEARCH_QUERY_TOKEN_WORD) {
        return new_list(fsearch_query_node_new_content(token_value->str, flags));
    }
    return new_list(fsearch_query_node_new_match_nothing());
}

static GList *
parse_function_contenttype(FsearchQueryParseContext *parse_ctx, bool is_empty_field, FsearchQueryFlags flags) {
    if (is_empty_field) {
        return new_list(fsearch_query_node_new_match_everything(flags));
    }

    g_autoptr(GString) token_value = NULL;
    if (expect_word(parse_ctx->lexer, &token_value)) {
        return new_list(fsearch_query_node_new_contenttype(token_value->str, flags));
    }
    return new_list(fsearch_query_node_new_match_nothing());
}

static GList *
parse_function_parent(FsearchQueryParseContext *parse_ctx, bool is_empty_field, FsearchQueryFlags flags) {
    FsearchQueryFlags parent_flags = flags | QUERY_FLAG_EXACT_MATCH;
    if (is_empty_field) {
        // an empty field means that we want to match all entries without a parent
        return new_list(fsearch_query_node_new_parent("", parent_flags));
    }

    g_autoptr(GString) token_value = NULL;
    if (expect_word(parse_ctx->lexer, &token_value)) {
        return new_list(fsearch_query_node_new_parent(token_value->str, parent_flags));
    }
    return new_list(fsearch_query_node_new_match_nothing());
}

static GList *
parse_modifier(FsearchQueryParseContext *parse_ctx, bool is_empty_field, FsearchQueryFlags flags) {
    if (is_empty_field) {
        return new_list(fsearch_query_node_new_match_everything(flags));
    }
    g_autoptr(GString) token_value = NULL;
    FsearchQueryToken token = fsearch_query_lexer_get_next_token(parse_ctx->lexer, &token_value);
    if (token == FSEARCH_QUERY_TOKEN_WORD) {
        return parse_word(token_value, flags);
    }
    else if (token == FSEARCH_QUERY_TOKEN_BRACKET_OPEN) {
        GList *res = parse_open_bracket(parse_ctx);
        return g_list_concat(res, fsearch_query_parser_parse_expression(parse_ctx, true, flags));
    }
    else if (token == FSEARCH_QUERY_TOKEN_FIELD) {
        return parse_field(parse_ctx, token_value, false, flags);
    }
    else if (token == FSEARCH_QUERY_TOKEN_FIELD_EMPTY) {
        return parse_field(parse_ctx, token_value, true, flags);
    }
    return new_list(fsearch_query_node_new_match_nothing());
}

static GList *
parse_child(FsearchQueryParseContext *parse_ctx, bool is_empty_field, FsearchQueryFlags flags, FsearchQueryFlags child_type) {
    if (is_empty_field) {
        // folders with at least one child
        return new_list(child_type & QUERY_FLAG_FILES_ONLY
                            ? fsearch_query_node_new_childfilecount(flags, 0, 0, FSEARCH_QUERY_NODE_COMPARISON_GREATER)
                        : child_type & QUERY_FLAG_FOLDERS_ONLY
                            ? fsearch_query_node_new_childfoldercount(flags, 0, 0, FSEARCH_QUERY_NODE_COMPARISON_GREATER)
                            : fsearch_query_node_new_childcount(flags, 0, 0, FSEARCH_QUERY_NODE_COMPARISON_GREATER));
    }
    // Those flags are about the folder and not about its children
    FsearchQueryFlags child_flags = flags
                                  & ~(QUERY_FLAG_FILES_ONLY | QUERY_FLAG_FOLDERS_ONLY | QUERY_FLAG_SEARCH_IN_PATH
                                      | QUERY_FLAG_AUTO_SEARCH_IN_PATH);
    child_flags |= child_type;
    // Everything what can follow a modifier can also describe a child, e.g. child:ext:jpg or child:(a | b)
    // They need their own operator stack, because they end up in their own tree.
    GQueue *main_operator_stack = parse_ctx->operator_stack;
    parse_ctx->operator_stack = g_queue_new();
    g_autoptr(GList) nodes = parse_modifier(parse_ctx, false, child_flags);
    g_clear_pointer(&parse_ctx->operator_stack, g_queue_free);
    parse_ctx->operator_stack = main_operator_stack;
    GNode *tree = fsearch_query_node_tree_new_from_nodes(nodes, child_flags);
    return new_list(fsearch_query_node_new_child(fsearch_query_new_from_tree(tree, child_flags), flags));
}

static GList *
parse_function_child(FsearchQueryParseContext *parse_ctx, bool is_empty_field, FsearchQueryFlags flags) {
    return parse_child(parse_ctx, is_empty_field, flags, 0);
}

static GList *
parse_function_child_file(FsearchQueryParseContext *parse_ctx, bool is_empty_field, FsearchQueryFlags flags) {
    return parse_child(parse_ctx, is_empty_field, flags, QUERY_FLAG_FILES_ONLY);
}

static GList *
parse_function_child_folder(FsearchQueryParseContext *parse_ctx, bool is_empty_field, FsearchQueryFlags flags) {
    return parse_child(parse_ctx, is_empty_field, flags, QUERY_FLAG_FOLDERS_ONLY);
}

static GList *
parse_filter_macros(FsearchQueryParseContext *parse_ctx, GString *name, FsearchQueryFlags flags) {
    GList *res = NULL;
    for (uint32_t i = 0; i < parse_ctx->macro_filters->len; ++i) {
        FsearchFilter *filter = g_ptr_array_index(parse_ctx->macro_filters, i);
        if (strcmp(name->str, filter->macro) != 0) {
            continue;
        }

        // Make sure that macros don't call themselves, which would end up in an endless loop
        if (g_queue_find(parse_ctx->macro_stack, filter)) {
            g_debug("[expand_filter_macros] nested macro detected. Stop parsing of macro.");
            break;
        }
        if (fsearch_string_is_empty(filter->query)) {
            // We don't need to process an empty macro query
            break;
        }

        // Apply the filter flags
        if (filter->flags & QUERY_FLAG_SEARCH_IN_PATH) {
            flags |= QUERY_FLAG_SEARCH_IN_PATH;
        }
        if (filter->flags & QUERY_FLAG_MATCH_CASE) {
            flags |= QUERY_FLAG_MATCH_CASE;
        }
        if (filter->flags & QUERY_FLAG_REGEX) {
            flags |= QUERY_FLAG_REGEX;
        }

        g_queue_push_tail(parse_ctx->macro_stack, filter);

        // The process of parsing macros gets its own lexer and operator stack
        // to make sure that they're not affected by the current parsing state
        // and vice versa
        GQueue *main_operator_stack = parse_ctx->operator_stack;
        FsearchQueryLexer *main_lexer = parse_ctx->lexer;

        parse_ctx->lexer = fsearch_query_lexer_new(filter->query);
        parse_ctx->operator_stack = g_queue_new();
        res = fsearch_query_parser_parse_expression(parse_ctx, false, flags);
        // There's something left if the parser gave up because of a closing bracket without an open one
        g_clear_pointer(&parse_ctx->lexer, fsearch_query_lexer_free);
        g_clear_pointer(&parse_ctx->operator_stack, g_queue_free);

        parse_ctx->operator_stack = main_operator_stack;
        parse_ctx->lexer = main_lexer;
        g_queue_pop_tail(parse_ctx->macro_stack);

        break;
    }
    return res;
}

static GList *
parse_field(FsearchQueryParseContext *parse_ctx, GString *field_name, bool is_empty_field, FsearchQueryFlags flags) {
    // Macros have precedence over native fields
    GList *res = parse_filter_macros(parse_ctx, field_name, flags);
    if (!res) {
        for (uint32_t i = 0; i < G_N_ELEMENTS(supported_modifiers); ++i) {
            FsearchTokenModifier *modifier = &supported_modifiers[i];
            if (!strcmp(modifier->name, field_name->str)) {
                if (modifier->flag_operation == ADD_FLAG) {
                    flags |= modifier->flag;
                }
                else {
                    flags &= ~modifier->flag;
                    // The user asked for it, so the search term doesn't decide anymore
                    if (modifier->flag == QUERY_FLAG_MATCH_CASE) {
                        flags &= ~QUERY_FLAG_AUTO_MATCH_CASE;
                    }
                    else if (modifier->flag == QUERY_FLAG_SEARCH_IN_PATH) {
                        flags &= ~QUERY_FLAG_AUTO_SEARCH_IN_PATH;
                    }
                }
                return parse_modifier(parse_ctx, is_empty_field, flags);
            }
        }
        for (uint32_t i = 0; i < G_N_ELEMENTS(supported_functions); ++i) {
            FsearchTokenFunction *function = &supported_functions[i];
            if (!strcmp(function->name, field_name->str)) {
                return function->parser(parse_ctx, is_empty_field, flags);
            }
        }
    }
    return res ? res : new_list(fsearch_query_node_new_match_nothing());
}

static GList *
parse_word(GString *field_name, FsearchQueryFlags flags) {
    if (!field_name) {
        return NULL;
    }
    return new_list(fsearch_query_node_new(field_name->str, flags));
}

static FsearchQueryToken
top_query_token(GQueue *stack) {
    if (g_queue_is_empty(stack)) {
        return FSEARCH_QUERY_TOKEN_NONE;
    }
    return (FsearchQueryToken)GPOINTER_TO_UINT(g_queue_peek_tail(stack));
}

static FsearchQueryToken
pop_query_token(GQueue *stack) {
    if (g_queue_is_empty(stack)) {
        return FSEARCH_QUERY_TOKEN_NONE;
    }
    return (FsearchQueryToken)GPOINTER_TO_UINT(g_queue_pop_tail(stack));
}

static void
push_query_token(GQueue *stack, FsearchQueryToken token) {
    g_queue_push_tail(stack, GUINT_TO_POINTER((guint)token));
}

static uint32_t
get_operator_precedence(FsearchQueryToken operator) {
    switch (operator) {
    case FSEARCH_QUERY_TOKEN_NOT:
        return 3;
    case FSEARCH_QUERY_TOKEN_AND:
        return 2;
    case FSEARCH_QUERY_TOKEN_OR:
        return 1;
    default:
        return 0;
    }
}

static FsearchQueryNode *
get_operator_node_for_query_token(FsearchQueryToken token) {
    FsearchQueryNodeOperator op = 0;
    switch (token) {
    case FSEARCH_QUERY_TOKEN_AND:
        op = FSEARCH_QUERY_NODE_OPERATOR_AND;
        break;
    case FSEARCH_QUERY_TOKEN_OR:
        op = FSEARCH_QUERY_NODE_OPERATOR_OR;
        break;
    case FSEARCH_QUERY_TOKEN_NOT:
        op = FSEARCH_QUERY_NODE_OPERATOR_NOT;
        break;
    default:
        return NULL;
    }
    return fsearch_query_node_new_operator(op);
}

static bool
is_operand_token(FsearchQueryToken token) {
    switch (token) {
    case FSEARCH_QUERY_TOKEN_WORD:
    case FSEARCH_QUERY_TOKEN_FIELD:
    case FSEARCH_QUERY_TOKEN_FIELD_EMPTY:
        return true;
    default:
        return false;
    }
}

static GList *
get_implicit_and_if_necessary(FsearchQueryParseContext *parse_ctx,
                              FsearchQueryToken last_token,
                              FsearchQueryToken next_token) {
    // Before an implicit and there must either be an operand or a closing bracket
    if (is_operand_token(last_token) || last_token == FSEARCH_QUERY_TOKEN_BRACKET_CLOSE) {
        // After an implicit AND there must either be an operand or an opening bracket or a NOT operator
        if (is_operand_token(next_token) || next_token == FSEARCH_QUERY_TOKEN_BRACKET_OPEN
            || next_token == FSEARCH_QUERY_TOKEN_NOT) {
            return parse_operator(parse_ctx, FSEARCH_QUERY_TOKEN_AND);
        }
    }
    return NULL;
}

static bool
is_binary_operator_token(FsearchQueryToken token) {
    if (token == FSEARCH_QUERY_TOKEN_AND || token == FSEARCH_QUERY_TOKEN_OR) {
        return true;
    }
    return false;
}

static bool
is_operator_token(FsearchQueryToken token) {
    if (is_binary_operator_token(token) || token == FSEARCH_QUERY_TOKEN_NOT) {
        return true;
    }
    return false;
}

static bool
is_operator_token_followed_by_operand(FsearchQueryLexer *lexer, FsearchQueryToken op_token) {
    g_assert(is_operator_token(op_token));

    FsearchQueryToken next_token = fsearch_query_lexer_peek_next_token(lexer, NULL);
    // FIXME: while a NOT operator usually is followed directly by an operand this assumption might cause some bugs
    if (is_binary_operator_token(op_token) && next_token == FSEARCH_QUERY_TOKEN_NOT) {
        return true;
    }
    return is_operand_token(next_token) || next_token == FSEARCH_QUERY_TOKEN_BRACKET_OPEN;
}

static GList *
parse_operator(FsearchQueryParseContext *parse_ctx, FsearchQueryToken token) {
    g_assert(is_operator_token(token));

    parse_ctx->last_token = token;
    GList *res = NULL;
    // Before we can add the operator token to the operator stack we first have to pop and handle all operators on the
    // stack until we find the first one with a lower precedence than the one we're about to add
    while (!g_queue_is_empty(parse_ctx->operator_stack)
           && get_operator_precedence(token) <= get_operator_precedence(top_query_token(parse_ctx->operator_stack))) {
        res = append_to_list_if_nonnull(res,
                                        get_operator_node_for_query_token(pop_query_token(parse_ctx->operator_stack)));
    }
    push_query_token(parse_ctx->operator_stack, token);
    return res;
}

static bool
consume_consecutive_not_token(FsearchQueryLexer *lexer) {
    bool uneven_number_of_not_tokens = true;
    while (fsearch_query_lexer_peek_next_token(lexer, NULL) == FSEARCH_QUERY_TOKEN_NOT) {
        fsearch_query_lexer_get_next_token(lexer, NULL);
        uneven_number_of_not_tokens = !uneven_number_of_not_tokens;
    }
    return uneven_number_of_not_tokens;
}

static void
discard_consecutive_binary_operator_tokens(FsearchQueryLexer *lexer) {
    // discard all consecutive AND and OR operators until we find a different token
    while (is_binary_operator_token(fsearch_query_lexer_peek_next_token(lexer, NULL))) {
        fsearch_query_lexer_get_next_token(lexer, NULL);
    }
}

static GList *
parse_close_bracket(FsearchQueryParseContext *parse_ctx) {
    GList *res = NULL;
    // pop and handle all operators from the stack until we either find our matching open bracket
    // or reach the end of the stack
    while (true) {
        FsearchQueryToken t = top_query_token(parse_ctx->operator_stack);
        if (t == FSEARCH_QUERY_TOKEN_BRACKET_OPEN) {
            // Found first and matching open bracket. Done.
            pop_query_token(parse_ctx->operator_stack);
            break;
        }
        if (t == FSEARCH_QUERY_TOKEN_NONE) {
            // There hasn't been an open bracket on the stack. This must not happen, because we earlier made sure
            // that closing brackets will only be handled if there are at least as much open as closing brackets.
            g_warning("[infix-postfix] Matching open bracket not found!\n");
            g_assert_not_reached();
        }
        // AND, OR, NOT operator found, append them to the result list
        res = append_to_list_if_nonnull(res,
                                        get_operator_node_for_query_token(pop_query_token(parse_ctx->operator_stack)));
    }

    parse_ctx->last_token = FSEARCH_QUERY_TOKEN_BRACKET_CLOSE;
    return res;
}

static GList *
parse_open_bracket(FsearchQueryParseContext *parse_ctx) {
    parse_ctx->last_token = FSEARCH_QUERY_TOKEN_BRACKET_OPEN;
    push_query_token(parse_ctx->operator_stack, FSEARCH_QUERY_TOKEN_BRACKET_OPEN);
    return NULL;
}

GList *
fsearch_query_parser_parse_expression(FsearchQueryParseContext *parse_ctx,
                                      bool in_open_bracket,
                                      FsearchQueryFlags flags) {
    GList *res = NULL;

    uint32_t num_open_brackets = in_open_bracket ? 1 : 0;
    uint32_t num_close_brackets = 0;

    while (true) {
        g_autoptr(GString) token_value = NULL;
        FsearchQueryToken token = fsearch_query_lexer_get_next_token(parse_ctx->lexer, &token_value);
        FsearchQueryToken last_token = parse_ctx->last_token;

        // Must be emitted before the token is parsed, since parsing can descend into a bracketed
        // sub-expression (e.g. `case:(a || b)`) and push the AND onto the operator stack too late.
        GList *implicit_and = NULL;
        if (is_operand_token(token) || token == FSEARCH_QUERY_TOKEN_BRACKET_OPEN) {
            implicit_and = get_implicit_and_if_necessary(parse_ctx, last_token, token);
        }

        GList *to_append = NULL;
        switch (token) {
        case FSEARCH_QUERY_TOKEN_EOS:
            goto out;
        case FSEARCH_QUERY_TOKEN_NOT:
            if (consume_consecutive_not_token(parse_ctx->lexer)) {
                // We want to support consecutive NOT operators (i.e. `NOT NOT a`)
                // so even numbers of NOT operators get ignored and for uneven numbers we add a single one only
                if (is_operator_token_followed_by_operand(parse_ctx->lexer, token)) {
                    to_append = get_implicit_and_if_necessary(parse_ctx, last_token, token);
                    to_append = g_list_concat(to_append, parse_operator(parse_ctx, token));
                }
            }
            break;
        case FSEARCH_QUERY_TOKEN_AND:
        case FSEARCH_QUERY_TOKEN_OR:
            // only add an operator if it's followed by an operand
            if (is_operator_token_followed_by_operand(parse_ctx->lexer, token)) {
                to_append = parse_operator(parse_ctx, token);
            }
            break;
        case FSEARCH_QUERY_TOKEN_BRACKET_OPEN:
            num_open_brackets++;
            to_append = parse_open_bracket(parse_ctx);
            // We discard any operator tokens directly after an open bracket (excluding NOT operators),
            // because there's no left-hand side operand they could act on.
            // It's safe to assume that queries like `( OR abc OR efg)` should be interpreted as `(abc OR efg)` anyway
            discard_consecutive_binary_operator_tokens(parse_ctx->lexer);
            break;
        case FSEARCH_QUERY_TOKEN_BRACKET_CLOSE:
            // only add closing bracket if there's a matching open bracket
            if (num_open_brackets > num_close_brackets) {
                num_close_brackets++;
                to_append = parse_close_bracket(parse_ctx);

                if (in_open_bracket && num_close_brackets == num_open_brackets) {
                    // We found the matching closing bracket which marks the end of this expression, return.
                    if (to_append) {
                        return g_list_concat(res, to_append);
                    }
                    else {
                        return res;
                    }
                }
            }
            else {
                g_debug("[infix-postfix] closing bracket found without a corresponding open bracket, abort "
                    "parsing!\n");
                g_list_free_full(g_steal_pointer(&res), (GDestroyNotify)fsearch_query_node_free);
                return new_list(fsearch_query_node_new_match_nothing());
            }
            break;
        case FSEARCH_QUERY_TOKEN_WORD:
            to_append = parse_word(token_value, flags);
            break;
        case FSEARCH_QUERY_TOKEN_FIELD:
            to_append = parse_field(parse_ctx, token_value, false, flags);
            break;
        case FSEARCH_QUERY_TOKEN_FIELD_EMPTY:
            to_append = parse_field(parse_ctx, token_value, true, flags);
            break;
        default:
            g_debug("[infix-postfix] ignoring unexpected token: %d", token);
            break;
        }

        res = g_list_concat(res, implicit_and);
        if (to_append) {
            parse_ctx->last_token = token;
            res = g_list_concat(res, to_append);
        }
    }

out:
    while (!g_queue_is_empty(parse_ctx->operator_stack)) {
        res = append_to_list_if_nonnull(res,
                                        get_operator_node_for_query_token(pop_query_token(parse_ctx->operator_stack)));
    }
    return res;
}