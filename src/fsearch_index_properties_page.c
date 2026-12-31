#include "fsearch_index_properties_page.h"

#include <glib/gi18n.h>

#define FLAG_KEY "index-property-flag"

static const struct {
    FsearchDatabaseIndexPropertyFlags flag;
    const char *label;
} OPTIONAL_PROPERTIES[] = {
    {DATABASE_INDEX_PROPERTY_FLAG_CREATION_TIME, N_("Date Created (if the file system stores it)")},
    {DATABASE_INDEX_PROPERTY_FLAG_ACCESS_TIME, N_("Date Accessed (as of the last scan)")},
    {DATABASE_INDEX_PROPERTY_FLAG_OWNER, N_("Owner")},
    {DATABASE_INDEX_PROPERTY_FLAG_PERMISSIONS, N_("Permissions")},
};

GtkWidget *
fsearch_index_properties_page_new(FsearchDatabaseIndexPropertyFlags flags) {
    GtkWidget *page = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    g_object_set(page, "margin", 12, NULL);

    GtkWidget *description = gtk_label_new(_("Name, path, size and modification date are always indexed. "
                                             "Every additional property needs more memory, "
                                             "and changing the selection scans all folders again."));
    gtk_label_set_line_wrap(GTK_LABEL(description), TRUE);
    gtk_label_set_xalign(GTK_LABEL(description), 0);
    // Without this the label asks for the width of its whole text
    gtk_label_set_max_width_chars(GTK_LABEL(description), 60);
    gtk_box_pack_start(GTK_BOX(page), description, FALSE, FALSE, 0);

    for (uint32_t i = 0; i < G_N_ELEMENTS(OPTIONAL_PROPERTIES); ++i) {
        GtkWidget *button = gtk_check_button_new_with_label(_(OPTIONAL_PROPERTIES[i].label));
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(button), (flags & OPTIONAL_PROPERTIES[i].flag) != 0);
        g_object_set_data(G_OBJECT(button), FLAG_KEY, GUINT_TO_POINTER(OPTIONAL_PROPERTIES[i].flag));
        gtk_box_pack_start(GTK_BOX(page), button, FALSE, FALSE, 0);
    }
    gtk_widget_show_all(page);
    return page;
}

static void
add_button_flag(GtkWidget *child, gpointer user_data) {
    FsearchDatabaseIndexPropertyFlags *flags = user_data;
    if (GTK_IS_TOGGLE_BUTTON(child) && gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(child))) {
        *flags |= GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(child), FLAG_KEY));
    }
}

FsearchDatabaseIndexPropertyFlags
fsearch_index_properties_page_get_flags(GtkWidget *page) {
    FsearchDatabaseIndexPropertyFlags flags = DATABASE_INDEX_PROPERTY_FLAG_DEFAULT;
    gtk_container_foreach(GTK_CONTAINER(page), add_button_flag, &flags);
    return flags;
}
