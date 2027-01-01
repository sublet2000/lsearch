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

#define G_LOG_DOMAIN "fsearch-advanced-search"

#include "fsearch_advanced_search_dialog.h"

#include "fsearch_advanced_search.h"
#include "fsearch_bookmarks.h"
#include "fsearch_config.h"
#include "fsearch_filter_manager.h"

#include <glib/gi18n.h>

typedef enum {
    FIELD_WORDS,
    FIELD_PHRASE,
    FIELD_ANY,
    FIELD_NONE,
    FIELD_FUNCTION,
    FIELD_RANGE,
    FIELD_SIZE,
    FIELD_FOLDER,
    FIELD_TYPE,
    FIELD_FILTER,
    FIELD_FLAGS,
} FieldKind;

typedef struct {
    FieldKind kind;
    const char *label;
    const char *function;
    const char *example;
} Field;

// In the order of Everything
static const Field FIELDS[] = {
    {FIELD_WORDS, N_("_All these words:"), NULL, NULL},
    {FIELD_PHRASE, N_("This _exact phrase:"), NULL, NULL},
    {FIELD_ANY, N_("Any _of these words:"), NULL, NULL},
    {FIELD_NONE, N_("_None of these words:"), NULL, NULL},
    {FIELD_FLAGS, NULL, NULL, NULL},
    {FIELD_FUNCTION, N_("A word or phrase _in the file:"), "content:", NULL},
    {FIELD_FOLDER, N_("_Located in:"), NULL, NULL},
    {FIELD_RANGE, N_("_Date modified:"), "dm:", N_("2026-12-31, today, last week…")},
    {FIELD_RANGE, N_("Date created:"), "dc:", NULL},
    {FIELD_RANGE, N_("Date accessed:"), "da:", NULL},
    {FIELD_FILTER, N_("_Filter:"), NULL, NULL},
    {FIELD_TYPE, N_("_Type:"), NULL, NULL},
    {FIELD_FUNCTION, N_("E_xtension:"), "ext:", N_("jpg;png")},
    {FIELD_SIZE, N_("_Size:"), "size:", NULL},
    {FIELD_FUNCTION, N_("Matches this _regular expression:"), "regex:", NULL},
    {FIELD_RANGE, N_("File na_me length:"), "len:", NULL},
    {FIELD_RANGE, N_("Folder de_pth:"), "depth:", NULL},
    {FIELD_RANGE, N_("R_un count:"), "runcount:", NULL},
    {FIELD_RANGE, N_("Date run:"), "dr:", NULL},
    {FIELD_FUNCTION, N_("Folders with this name of a _child:"), "child:", NULL},
    {FIELD_RANGE, N_("Folders with this many subfolders and files:"), "childcount:", NULL},
    {FIELD_RANGE, N_("Folders with this many files:"), "childfilecount:", NULL},
    {FIELD_RANGE, N_("Folders with this many subfolders:"), "childfoldercount:", NULL},
};

static const struct {
    const char *label;
    const char *term;
} TYPES[] = {
    {N_("(All Files and Folders)"), NULL},
    {N_("All File Types"), "file:"},
    {N_("Folders"), "folder:"},
    {N_("Empty Folders"), "empty:"},
};

static const struct {
    const char *label;
    const char *unit;
} UNITS[] = {
    {N_("bytes"), NULL},
    {N_("KB"), "kb"},
    {N_("MB"), "mb"},
    {N_("GB"), "gb"},
};

typedef struct {
    FsearchApplicationWindow *win;
    // For every field what's needed to read it
    GtkWidget *first[G_N_ELEMENTS(FIELDS)];
    GtkWidget *second[G_N_ELEMENTS(FIELDS)];
    GtkWidget *unit_combobox;
    GtkWidget *case_check;
    GtkWidget *word_check;
    GtkWidget *diacritics_check;
} AdvancedSearchDialog;

static const char *
get_text(GtkWidget *entry) {
    return gtk_entry_get_text(GTK_ENTRY(entry));
}

static bool
is_checked(GtkWidget *check) {
    return gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(check));
}

static char *
build_query(AdvancedSearchDialog *self) {
    GString *query = g_string_new(NULL);
    for (uint32_t i = 0; i < G_N_ELEMENTS(FIELDS); ++i) {
        const Field *field = &FIELDS[i];
        GtkWidget *first = self->first[i];
        GtkWidget *second = self->second[i];
        switch (field->kind) {
        case FIELD_WORDS:
            fsearch_advanced_search_add(query, get_text(first));
            break;
        case FIELD_PHRASE:
            fsearch_advanced_search_add_phrase(query, get_text(first));
            break;
        case FIELD_ANY:
            fsearch_advanced_search_add_any(query, get_text(first));
            break;
        case FIELD_NONE:
            fsearch_advanced_search_add_none(query, get_text(first));
            break;
        case FIELD_FUNCTION:
            fsearch_advanced_search_add_function(query, field->function, get_text(first));
            break;
        case FIELD_RANGE:
            fsearch_advanced_search_add_range(query, field->function, get_text(first), get_text(second), NULL);
            break;
        case FIELD_SIZE: {
            const int unit = gtk_combo_box_get_active(GTK_COMBO_BOX(self->unit_combobox));
            fsearch_advanced_search_add_range(query,
                                              field->function,
                                              get_text(first),
                                              get_text(second),
                                              UNITS[MAX(unit, 0)].unit);
            break;
        }
        case FIELD_FOLDER:
            fsearch_advanced_search_add_folder(query, get_text(first), is_checked(second));
            break;
        case FIELD_TYPE:
            fsearch_advanced_search_add(query, TYPES[MAX(gtk_combo_box_get_active(GTK_COMBO_BOX(first)), 0)].term);
            break;
        case FIELD_FILTER:
        case FIELD_FLAGS:
            // Not part of the text
            break;
        }
    }
    return g_string_free(query, FALSE);
}

static void
set_flag(FsearchQueryFlags *flags, FsearchQueryFlags flag, bool value) {
    *flags = value ? *flags | flag : *flags & ~flag;
}

static void
on_response(GtkDialog *dialog, int response, gpointer user_data) {
    AdvancedSearchDialog *self = user_data;
    if (response == GTK_RESPONSE_OK) {
        g_autoptr(FsearchBookmark) search = fsearch_application_window_get_search(self->win);
        g_free(search->query);
        search->query = build_query(self);
        set_flag(&search->flags, QUERY_FLAG_MATCH_CASE, is_checked(self->case_check));
        set_flag(&search->flags, QUERY_FLAG_WHOLE_WORD, is_checked(self->word_check));
        set_flag(&search->flags, QUERY_FLAG_IGNORE_ACCENTS, !is_checked(self->diacritics_check));
        // The whole text would be taken for one
        set_flag(&search->flags, QUERY_FLAG_REGEX, false);
        for (uint32_t i = 0; i < G_N_ELEMENTS(FIELDS); ++i) {
            if (FIELDS[i].kind == FIELD_FILTER) {
                g_free(search->filter);
                search->filter = gtk_combo_box_text_get_active_text(GTK_COMBO_BOX_TEXT(self->first[i]));
            }
        }
        fsearch_application_window_set_search(self->win, search);
    }
    gtk_widget_destroy(GTK_WIDGET(dialog));
}

static void
on_folder_chosen(GtkNativeDialog *chooser, int response, gpointer user_data) {
    if (response == GTK_RESPONSE_ACCEPT) {
        g_autofree char *path = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(chooser));
        gtk_entry_set_text(GTK_ENTRY(user_data), path ? path : "");
    }
    g_object_unref(chooser);
}

static void
on_browse_clicked(GtkButton *button, gpointer user_data) {
    GtkWidget *dialog = gtk_widget_get_toplevel(GTK_WIDGET(button));
    GtkFileChooserNative *chooser = gtk_file_chooser_native_new(_("Located In"),
                                                                GTK_WINDOW(dialog),
                                                                GTK_FILE_CHOOSER_ACTION_SELECT_FOLDER,
                                                                NULL,
                                                                NULL);
    gtk_native_dialog_set_modal(GTK_NATIVE_DIALOG(chooser), TRUE);
    g_signal_connect_object(chooser, "response", G_CALLBACK(on_folder_chosen), user_data, 0);
    gtk_native_dialog_show(GTK_NATIVE_DIALOG(chooser));
}

static GtkWidget *
add_entry(GtkWidget *box, const char *example) {
    GtkWidget *entry = gtk_entry_new();
    gtk_entry_set_activates_default(GTK_ENTRY(entry), TRUE);
    gtk_entry_set_placeholder_text(GTK_ENTRY(entry), example ? _(example) : NULL);
    gtk_box_pack_start(GTK_BOX(box), entry, TRUE, TRUE, 0);
    return entry;
}

static GtkWidget *
add_check(GtkWidget *box, const char *text, bool is_active) {
    GtkWidget *check = gtk_check_button_new_with_label(text);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(check), is_active);
    gtk_box_pack_start(GTK_BOX(box), check, FALSE, FALSE, 0);
    return check;
}

static GtkWidget *
add_filters(GtkWidget *box, const char *active_filter) {
    const FsearchConfig *config = fsearch_application_get_config(FSEARCH_APPLICATION_DEFAULT);
    GtkWidget *combobox = gtk_combo_box_text_new();
    for (uint32_t i = 0; i < fsearch_filter_manager_get_num_filters(config->filters); ++i) {
        g_autoptr(FsearchFilter) filter = fsearch_filter_manager_get_filter(config->filters, i);
        gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(combobox), filter->name);
        if (i == 0 || g_strcmp0(filter->name, active_filter) == 0) {
            gtk_combo_box_set_active(GTK_COMBO_BOX(combobox), (int)i);
        }
    }
    gtk_box_pack_start(GTK_BOX(box), combobox, FALSE, FALSE, 0);
    return combobox;
}

static void
add_field(AdvancedSearchDialog *self, GtkWidget *grid, uint32_t i, const FsearchBookmark *search) {
    const Field *field = &FIELDS[i];
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_widget_set_hexpand(box, TRUE);
    gtk_grid_attach(GTK_GRID(grid), box, 1, (int)i, 1, 1);

    switch (field->kind) {
    case FIELD_WORDS:
    case FIELD_PHRASE:
    case FIELD_ANY:
    case FIELD_NONE:
    case FIELD_FUNCTION:
        self->first[i] = add_entry(box, field->example);
        break;
    case FIELD_RANGE:
    case FIELD_SIZE:
        self->first[i] = add_entry(box, field->example);
        gtk_box_pack_start(GTK_BOX(box), gtk_label_new(_("to")), FALSE, FALSE, 0);
        self->second[i] = add_entry(box, field->example);
        if (field->kind == FIELD_SIZE) {
            self->unit_combobox = gtk_combo_box_text_new();
            for (uint32_t u = 0; u < G_N_ELEMENTS(UNITS); ++u) {
                gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(self->unit_combobox), _(UNITS[u].label));
            }
            gtk_combo_box_set_active(GTK_COMBO_BOX(self->unit_combobox), 1);
            gtk_box_pack_start(GTK_BOX(box), self->unit_combobox, FALSE, FALSE, 0);
        }
        break;
    case FIELD_FOLDER: {
        self->first[i] = add_entry(box, field->example);
        GtkWidget *button = gtk_button_new_with_mnemonic(_("Bro_wse…"));
        g_signal_connect(button, "clicked", G_CALLBACK(on_browse_clicked), self->first[i]);
        gtk_box_pack_start(GTK_BOX(box), button, FALSE, FALSE, 0);
        self->second[i] = add_check(box, _("Include subfolders"), true);
        break;
    }
    case FIELD_TYPE:
        self->first[i] = gtk_combo_box_text_new();
        for (uint32_t t = 0; t < G_N_ELEMENTS(TYPES); ++t) {
            gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(self->first[i]), _(TYPES[t].label));
        }
        gtk_combo_box_set_active(GTK_COMBO_BOX(self->first[i]), 0);
        gtk_box_pack_start(GTK_BOX(box), self->first[i], FALSE, FALSE, 0);
        break;
    case FIELD_FILTER:
        self->first[i] = add_filters(box, search->filter);
        break;
    case FIELD_FLAGS:
        self->case_check = add_check(box, _("Match case"), search->flags & QUERY_FLAG_MATCH_CASE);
        self->word_check = add_check(box, _("Match whole words"), search->flags & QUERY_FLAG_WHOLE_WORD);
        self->diacritics_check = add_check(box,
                                           _("Match diacritics"),
                                           !(search->flags & QUERY_FLAG_IGNORE_ACCENTS));
        return;
    }

    GtkWidget *label = gtk_label_new_with_mnemonic(_(field->label));
    gtk_label_set_xalign(GTK_LABEL(label), 0.0f);
    gtk_label_set_mnemonic_widget(GTK_LABEL(label), self->first[i]);
    gtk_grid_attach(GTK_GRID(grid), label, 0, (int)i, 1, 1);
}

void
fsearch_advanced_search_dialog_show(FsearchApplicationWindow *win) {
    AdvancedSearchDialog *self = g_new0(AdvancedSearchDialog, 1);
    self->win = win;
    GtkWidget *dialog = gtk_dialog_new_with_buttons(_("Advanced Search"),
                                                    GTK_WINDOW(win),
                                                    GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
                                                    _("_OK"),
                                                    GTK_RESPONSE_OK,
                                                    _("_Cancel"),
                                                    GTK_RESPONSE_CANCEL,
                                                    NULL);
    gtk_dialog_set_default_response(GTK_DIALOG(dialog), GTK_RESPONSE_OK);
    gtk_window_set_default_size(GTK_WINDOW(dialog), 680, 520);

    GtkWidget *grid = gtk_grid_new();
    gtk_grid_set_row_spacing(GTK_GRID(grid), 6);
    gtk_grid_set_column_spacing(GTK_GRID(grid), 12);
    gtk_container_set_border_width(GTK_CONTAINER(grid), 12);
    g_autoptr(FsearchBookmark) search = fsearch_application_window_get_search(win);
    for (uint32_t i = 0; i < G_N_ELEMENTS(FIELDS); ++i) {
        add_field(self, grid, i, search);
    }
    // What's there already can be refined, but a regular expression wouldn't be one anymore
    if (!(search->flags & QUERY_FLAG_REGEX)) {
        gtk_entry_set_text(GTK_ENTRY(self->first[0]), search->query);
    }

    GtkWidget *scrolled = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scrolled), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_container_add(GTK_CONTAINER(scrolled), grid);
    gtk_box_pack_start(GTK_BOX(gtk_dialog_get_content_area(GTK_DIALOG(dialog))), scrolled, TRUE, TRUE, 0);
    g_signal_connect_data(dialog, "response", G_CALLBACK(on_response), self, (GClosureNotify)(void (*)(void))g_free, 0);
    gtk_widget_show_all(dialog);
}
