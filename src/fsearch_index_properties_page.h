#pragma once

#include "fsearch_database_index_properties.h"

#include <gtk/gtk.h>

G_BEGIN_DECLS

// Preferences page to choose the optional properties which get indexed
GtkWidget *
fsearch_index_properties_page_new(FsearchDatabaseIndexPropertyFlags flags);

FsearchDatabaseIndexPropertyFlags
fsearch_index_properties_page_get_flags(GtkWidget *page);

G_END_DECLS
