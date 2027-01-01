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

#pragma once

#include <glib.h>

G_BEGIN_DECLS

// Puts a search together from single fields. Every function adds a term, unless its text is NULL or blank.

// What the user typed, so it can contain functions and operators
void
fsearch_advanced_search_add(GString *query, const char *text);

// Exactly this text
void
fsearch_advanced_search_add_phrase(GString *query, const char *text);

// Words are separated by spaces, unless they are in double quotes
void
fsearch_advanced_search_add_any(GString *query, const char *words);

void
fsearch_advanced_search_add_none(GString *query, const char *words);

// `function`: with the colon
void
fsearch_advanced_search_add_function(GString *query, const char *function, const char *text);

// One of the limits can be blank. `unit` is added to those which are just a number, and can be NULL.
void
fsearch_advanced_search_add_range(GString *query, const char *function, const char *from, const char *to, const char *unit);

void
fsearch_advanced_search_add_folder(GString *query, const char *folder, gboolean with_subfolders);

G_END_DECLS
