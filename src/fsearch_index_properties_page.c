#include "fsearch_index_properties_page.h"

#include <glib/gi18n.h>
#include <glib/gstdio.h>
#include <unistd.h>

#define FLAG_KEY "index-property-flag"
#define FOLDER_KEY "fsearch-database-folder"

static const struct {
    FsearchDatabaseIndexPropertyFlags flag;
    const char *label;
} OPTIONAL_PROPERTIES[] = {
    {DATABASE_INDEX_PROPERTY_FLAG_CREATION_TIME, N_("Date Created (if the file system stores it)")},
    {DATABASE_INDEX_PROPERTY_FLAG_ACCESS_TIME, N_("Date Accessed (as of the last scan)")},
    {DATABASE_INDEX_PROPERTY_FLAG_OWNER, N_("Owner")},
    {DATABASE_INDEX_PROPERTY_FLAG_PERMISSIONS, N_("Permissions")},
};

// The folder has to exist: creating it could hide that a disk isn't mounted
static gboolean
is_folder_usable(const char *folder) {
    return g_path_is_absolute(folder) && g_file_test(folder, G_FILE_TEST_IS_DIR) && g_access(folder, W_OK) == 0;
}

static void
on_folder_changed(GtkEntry *entry, gpointer user_data) {
    const char *folder = gtk_entry_get_text(entry);
    const gboolean has_error = *folder && !is_folder_usable(folder);
    GtkStyleContext *context = gtk_widget_get_style_context(GTK_WIDGET(entry));
    if (has_error) {
        gtk_style_context_add_class(context, GTK_STYLE_CLASS_ERROR);
    }
    else {
        gtk_style_context_remove_class(context, GTK_STYLE_CLASS_ERROR);
    }
    gtk_widget_set_tooltip_text(GTK_WIDGET(entry),
                                has_error ? _("This folder doesn't exist or can't be written to. The default folder is used.")
                                          : NULL);
}

static void
on_select_folder(GtkEntry *entry, GtkEntryIconPosition position, GdkEvent *event, gpointer user_data) {
    g_autoptr(GtkFileChooserNative) chooser =
        gtk_file_chooser_native_new(_("Folder of the index"),
                                    GTK_WINDOW(gtk_widget_get_toplevel(GTK_WIDGET(entry))),
                                    GTK_FILE_CHOOSER_ACTION_SELECT_FOLDER,
                                    NULL,
                                    NULL);
    if (gtk_native_dialog_run(GTK_NATIVE_DIALOG(chooser)) == GTK_RESPONSE_ACCEPT) {
        g_autofree char *folder = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(chooser));
        if (folder) {
            gtk_entry_set_text(entry, folder);
        }
    }
}

GtkWidget *
fsearch_index_properties_page_new(FsearchDatabaseIndexPropertyFlags flags, const char *database_folder) {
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
    GtkWidget *folder_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_widget_set_margin_top(folder_box, 12);
    GtkWidget *folder_label = gtk_label_new(_("Folder of the index:"));
    GtkWidget *entry = gtk_entry_new();
    gtk_entry_set_text(GTK_ENTRY(entry), database_folder ? database_folder : "");
    gtk_entry_set_placeholder_text(GTK_ENTRY(entry), _("Default"));
    gtk_entry_set_icon_from_icon_name(GTK_ENTRY(entry), GTK_ENTRY_ICON_SECONDARY, "folder-open-symbolic");
    gtk_entry_set_icon_tooltip_text(GTK_ENTRY(entry), GTK_ENTRY_ICON_SECONDARY, _("Select a folder"));
    gtk_label_set_mnemonic_widget(GTK_LABEL(folder_label), entry);
    g_signal_connect(entry, "icon-press", G_CALLBACK(on_select_folder), NULL);
    g_signal_connect(entry, "changed", G_CALLBACK(on_folder_changed), NULL);
    gtk_box_pack_start(GTK_BOX(folder_box), folder_label, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(folder_box), entry, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(page), folder_box, FALSE, FALSE, 0);
    g_object_set_data(G_OBJECT(page), FOLDER_KEY, entry);
    g_object_set_data_full(G_OBJECT(entry), FOLDER_KEY, g_strdup(database_folder), g_free);

    gtk_widget_show_all(page);
    return page;
}

char *
fsearch_index_properties_page_get_database_folder(GtkWidget *page) {
    GtkEntry *entry = g_object_get_data(G_OBJECT(page), FOLDER_KEY);
    const char *folder = gtk_entry_get_text(entry);
    // Don't forget a folder only because its disk isn't there at the moment
    const gboolean is_unchanged = g_strcmp0(folder, g_object_get_data(G_OBJECT(entry), FOLDER_KEY)) == 0;
    return is_unchanged || is_folder_usable(folder) ? g_strdup(folder) : NULL;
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

static void
set_button_flag(GtkWidget *child, gpointer user_data) {
    const FsearchDatabaseIndexPropertyFlags *flags = user_data;
    if (GTK_IS_TOGGLE_BUTTON(child)) {
        const guint flag = GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(child), FLAG_KEY));
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(child), (*flags & flag) != 0);
    }
}

void
fsearch_index_properties_page_set(GtkWidget *page, FsearchDatabaseIndexPropertyFlags flags, const char *database_folder) {
    gtk_container_foreach(GTK_CONTAINER(page), set_button_flag, &flags);
    gtk_entry_set_text(g_object_get_data(G_OBJECT(page), FOLDER_KEY), database_folder ? database_folder : "");
}
