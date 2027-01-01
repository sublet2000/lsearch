#pragma once

#include "fsearch_database_index_properties.h"

#include <gtk/gtk.h>

G_BEGIN_DECLS

// Preferences page to choose the optional properties which get indexed, and where the index is saved
GtkWidget *
fsearch_index_properties_page_new(FsearchDatabaseIndexPropertyFlags flags, const char *database_folder);

// NULL for the default folder
char *
fsearch_index_properties_page_get_database_folder(GtkWidget *page);

FsearchDatabaseIndexPropertyFlags
fsearch_index_properties_page_get_flags(GtkWidget *page);

void
fsearch_index_properties_page_set(GtkWidget *page, FsearchDatabaseIndexPropertyFlags flags, const char *database_folder);

G_END_DECLS
