#pragma once

#include "fsearch_config.h"
#include "fsearch_database_entry_info.h"
#include "fsearch_database_index_properties.h"
#include "fsearch_file_utils.h"

#include <glib.h>
#include <stdbool.h>
#include <stdint.h>

G_BEGIN_DECLS

#define FSEARCH_COLUMN_DEFAULT_DATE_FORMAT "%Y-%m-%d %H:%M"

// Everything there is to know about a result column, independent of where it's shown
typedef struct {
    FsearchDatabaseIndexProperty property;
    // Stored in the config and used in action names: "win.show_<id>_column"
    const char *id;
    // Stored in the config to remember the sort order
    const char *sort_name;
    // Not translated
    const char *title;
    bool align_right;
    bool visible_by_default;
    uint32_t default_width;
    size_t config_visible_offset;
    size_t config_width_offset;
} FsearchColumn;

const FsearchColumn *
fsearch_column_get_for_property(FsearchDatabaseIndexProperty property);

const FsearchColumn *
fsearch_column_get_for_id(const char *id);

const FsearchColumn *
fsearch_column_get_for_sort_name(const char *sort_name);

// All columns (const FsearchColumn *), in the order of the comma separated ids. Unknown and repeated ids are skipped,
// missing columns are added at the end. NULL returns the default order.
GPtrArray *
fsearch_column_get_all(const char *order);

// Some columns only have something to show if the property is part of the index
bool
fsearch_column_is_available(const FsearchColumn *column, FsearchDatabaseIndexPropertyFlags index_flags);

// Whether the user wants to see the column. It should still be hidden while it isn't available.
bool
fsearch_column_get_visible(const FsearchColumn *column, const FsearchConfig *config);

void
fsearch_column_set_visible(const FsearchColumn *column, FsearchConfig *config, bool visible);

uint32_t
fsearch_column_get_width(const FsearchColumn *column, const FsearchConfig *config);

void
fsearch_column_set_width(const FsearchColumn *column, FsearchConfig *config, uint32_t width);

// The text for the property of an entry. It's empty if the value is unknown.
char *
fsearch_column_get_text(FsearchDatabaseIndexProperty property,
                        FsearchDatabaseEntryInfo *info,
                        FsearchSizeFormat size_format,
                        const char *date_format);

// `format`: see strftime(), NULL or "" for the default one. The result is always UTF-8.
char *
fsearch_column_format_time(int64_t seconds, const char *format);

// Same, but meant for other programs: names as they are on disk, sizes in bytes and dates with seconds
char *
fsearch_column_get_raw_text(FsearchDatabaseIndexProperty property, FsearchDatabaseEntryInfo *info);

// What an entry info has to contain for the text
FsearchDatabaseEntryInfoFlags
fsearch_column_get_info_flags(FsearchDatabaseIndexProperty property);

G_END_DECLS
