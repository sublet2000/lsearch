#pragma once

#include <stdbool.h>

typedef enum FsearchQueryFlags {
    QUERY_FLAG_MATCH_CASE = 1 << 0,
    QUERY_FLAG_AUTO_MATCH_CASE = 1 << 1,
    QUERY_FLAG_REGEX = 1 << 2,
    QUERY_FLAG_SEARCH_IN_PATH = 1 << 3,
    QUERY_FLAG_AUTO_SEARCH_IN_PATH = 1 << 4,
    QUERY_FLAG_FILES_ONLY = 1 << 5,
    QUERY_FLAG_FOLDERS_ONLY = 1 << 6,
    QUERY_FLAG_EXACT_MATCH = 1 << 7,
    QUERY_FLAG_WHOLE_WORD = 1 << 8,
    QUERY_FLAG_STARTS_WITH = 1 << 9,
    QUERY_FLAG_ENDS_WITH = 1 << 10,
    QUERY_FLAG_IGNORE_ACCENTS = 1 << 11,
} FsearchQueryFlags;