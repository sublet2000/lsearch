#pragma once

#include "fsearch_database_entry.h"
#include "fsearch_query_highlights.h"
#include "fsearch_utf.h"

#include <stdbool.h>
#include <stdint.h>

typedef struct FsearchQueryMatchData FsearchQueryMatchData;

FsearchQueryMatchData *
fsearch_query_match_data_new(size_t *file_attr_offsets, size_t *folder_attr_offsets);

void
fsearch_query_match_data_free(FsearchQueryMatchData *match_data);

void
fsearch_query_match_data_set_entry(FsearchQueryMatchData *match_data, FsearchDatabaseEntry *entry);

void
fsearch_query_match_data_add_highlight(FsearchQueryMatchData *match_data,
                                       FsearchDatabaseIndexProperty idx,
                                       uint32_t start,
                                       uint32_t end);

FsearchQueryHighlights *
fsearch_query_match_data_steal_highlights(FsearchQueryMatchData *match_data);

void
fsearch_query_match_data_set_thread_id(FsearchQueryMatchData *match_data, int32_t thread_id);

int32_t
fsearch_query_match_data_get_thread_id(FsearchQueryMatchData *match_data);

// For each of the `child_nodes` of the query: a hash table with all folders which have a matching child. Must outlive
// the match data.
void
fsearch_query_match_data_set_child_matches(FsearchQueryMatchData *match_data, GPtrArray *child_matches);

GPtrArray *
fsearch_query_match_data_get_child_matches(FsearchQueryMatchData *match_data);

// The result isn't known before the file of the entry has been read. This is reset when the next entry is set.
void
fsearch_query_match_data_set_needs_file(FsearchQueryMatchData *match_data);

bool
fsearch_query_match_data_needs_file(FsearchQueryMatchData *match_data);

void
fsearch_query_match_data_set_result(FsearchQueryMatchData *match_data, bool result);

bool
fsearch_query_match_data_get_result(FsearchQueryMatchData *match_data);

const char *
fsearch_query_match_data_get_name_str(FsearchQueryMatchData *match_data);

const char *
fsearch_query_match_data_get_parent_path_str(FsearchQueryMatchData *match_data);

// The name and the path without accents
const char *
fsearch_query_match_data_get_plain_name_str(FsearchQueryMatchData *match_data);

const char *
fsearch_query_match_data_get_plain_path_str(FsearchQueryMatchData *match_data);

// Converts an offset in the string without accents to the one in the original string
uint32_t
fsearch_query_match_data_get_name_offset(FsearchQueryMatchData *match_data, uint32_t plain_offset);

uint32_t
fsearch_query_match_data_get_path_offset(FsearchQueryMatchData *match_data, uint32_t plain_offset);

const char *
fsearch_query_match_data_get_path_str(FsearchQueryMatchData *match_data);

const char *
fsearch_query_match_data_get_content_type_str(FsearchQueryMatchData *match_data);

FsearchUtfBuilder *
fsearch_query_match_data_get_utf_parent_path_builder(FsearchQueryMatchData *match_data);

FsearchUtfBuilder *
fsearch_query_match_data_get_utf_path_builder(FsearchQueryMatchData *match_data);

FsearchUtfBuilder *
fsearch_query_match_data_get_utf_name_builder(FsearchQueryMatchData *match_data);

FsearchDatabaseEntry *
fsearch_query_match_data_get_entry(FsearchQueryMatchData *match_data);