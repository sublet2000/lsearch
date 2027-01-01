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

#include "fsearch_advanced_search.h"

#include <stdint.h>
#include <string.h>

// The stripped text, or NULL if nothing is left
static char *
get_text(const char *text) {
    char *result = text ? g_strstrip(g_strdup(text)) : NULL;
    if (result && !*result) {
        g_clear_pointer(&result, g_free);
    }
    return result;
}

static void
start_term(GString *query) {
    if (query->len > 0) {
        g_string_append_c(query, ' ');
    }
}

// Everything between double quotes is taken literally, there's no way to escape one of them in between
static void
append_quoted(GString *query, const char *text) {
    g_auto(GStrv) parts = g_strsplit(text, "\"", -1);
    for (uint32_t i = 0; parts[i]; ++i) {
        g_string_append_printf(query, "%s\"%s\"", i > 0 ? "\\\"" : "", parts[i]);
    }
}

static void
append_escaped(GString *query, const char *text) {
    if (strpbrk(text, " \t\"\\():=<>!|")) {
        append_quoted(query, text);
    }
    else {
        g_string_append(query, text);
    }
}

// array of char *, still with their quotes
static GPtrArray *
split_words(const char *text) {
    GPtrArray *words = g_ptr_array_new_with_free_func(g_free);
    g_autoptr(GString) word = g_string_new(NULL);
    gboolean is_quoted = FALSE;
    for (const char *c = text ? text : "";; ++c) {
        if (!*c || (g_ascii_isspace(*c) && !is_quoted)) {
            if (word->len > 0) {
                // A missing one would swallow the rest of the search
                g_string_append(word, is_quoted ? "\"" : "");
                g_ptr_array_add(words, g_strdup(word->str));
                g_string_truncate(word, 0);
            }
            if (!*c) {
                return words;
            }
            continue;
        }
        if (*c == '"') {
            is_quoted = !is_quoted;
        }
        g_string_append_c(word, *c);
    }
}

void
fsearch_advanced_search_add(GString *query, const char *text) {
    g_autofree char *term = get_text(text);
    if (term) {
        start_term(query);
        g_string_append(query, term);
    }
}

void
fsearch_advanced_search_add_phrase(GString *query, const char *text) {
    g_autofree char *phrase = get_text(text);
    if (phrase) {
        start_term(query);
        append_quoted(query, phrase);
    }
}

void
fsearch_advanced_search_add_any(GString *query, const char *words) {
    g_autoptr(GPtrArray) split = split_words(words);
    if (split->len == 0) {
        return;
    }
    start_term(query);
    for (uint32_t i = 0; i < split->len; ++i) {
        g_string_append_printf(query, "%s%s", i == 0 ? "(" : " | ", (char *)g_ptr_array_index(split, i));
    }
    g_string_append_c(query, ')');
}

void
fsearch_advanced_search_add_none(GString *query, const char *words) {
    g_autoptr(GPtrArray) split = split_words(words);
    for (uint32_t i = 0; i < split->len; ++i) {
        start_term(query);
        g_string_append_printf(query, "!%s", (char *)g_ptr_array_index(split, i));
    }
}

void
fsearch_advanced_search_add_function(GString *query, const char *function, const char *text) {
    g_autofree char *value = get_text(text);
    if (value) {
        start_term(query);
        g_string_append(query, function);
        append_escaped(query, value);
    }
}

static void
append_limit(GString *query, const char *limit, const char *unit) {
    g_string_append(query, limit);
    if (unit && strspn(limit, "0123456789.") == strlen(limit)) {
        g_string_append(query, unit);
    }
}

void
fsearch_advanced_search_add_range(GString *query, const char *function, const char *from, const char *to, const char *unit) {
    g_autofree char *min = get_text(from);
    g_autofree char *max = get_text(to);
    if (!min && !max) {
        return;
    }
    start_term(query);
    g_string_append(query, function);
    if (!min) {
        g_string_append(query, "<=");
        append_limit(query, max, unit);
    }
    else if (!max) {
        g_string_append(query, ">=");
        append_limit(query, min, unit);
    }
    else {
        append_limit(query, min, unit);
        g_string_append(query, "..");
        append_limit(query, max, unit);
    }
}

void
fsearch_advanced_search_add_folder(GString *query, const char *folder, gboolean with_subfolders) {
    g_autofree char *path = get_text(folder);
    if (!path) {
        return;
    }
    while (strlen(path) > 1 && g_str_has_suffix(path, "/")) {
        path[strlen(path) - 1] = '\0';
    }
    if (!with_subfolders) {
        fsearch_advanced_search_add_function(query, "parent:", path);
        return;
    }
    // The slash keeps e.g. /home/user2 out
    g_autofree char *start = g_str_has_suffix(path, "/") ? g_strdup(path) : g_strconcat(path, "/", NULL);
    fsearch_advanced_search_add_function(query, g_path_is_absolute(path) ? "startwith:path:" : "path:", start);
}
