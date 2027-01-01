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

#include "fsearch_appearance.h"

#include "fsearch_column.h"

#include <glib/gi18n.h>
#include <time.h>

// Has to be the one in windows.css
#define WINDOWS_FONT_SIZE 9

#define WINDOWS_CSS "/io/github/cboxdoerfer/fsearch/ui/windows.css"

typedef struct {
    const char *name;
    const char *light;
    const char *dark;
} WindowsColor;

static const WindowsColor WINDOWS_COLORS[] = {
    {"win_base", "#ffffff", "#202020"},
    {"win_face", "#f0f0f0", "#2b2b2b"},
    {"win_text", "#000000", "#ffffff"},
    {"win_disabled", "#6d6d6d", "#8a8a8a"},
    {"win_line", "#e5e5e5", "#404040"},
    {"win_accent", "#0078d7", "#0078d7"},
    {"win_accent_text", "#ffffff", "#ffffff"},
    {"win_inactive", "#d9d9d9", "#4d4d4d"},
    {"win_hover", "#e5f3ff", "#383838"},
    {"win_hover_line", "#cce8ff", "#505050"},
    {"win_menu", "#f2f2f2", "#2b2b2b"},
    {"win_menu_line", "#a0a0a0", "#606060"},
    {"win_menu_hover", "#91c9f7", "#414141"},
    {"win_field_line", "#abadb3", "#606060"},
    {"win_button", "#e1e1e1", "#333333"},
    {"win_button_line", "#adadad", "#666666"},
    {"win_mark_line", "#333333", "#c0c0c0"},
    {"win_trough", "#f0f0f0", "#2b2b2b"},
    {"win_slider", "#cdcdcd", "#4d4d4d"},
    {"win_slider_hover", "#a6a6a6", "#7a7a7a"},
    {"win_slider_active", "#606060", "#a6a6a6"},
    {"win_tooltip", "#ffffff", "#2b2b2b"},
};

typedef struct {
    GtkWidget *windows_check;
    GtkWidget *size_combobox;
    GtkWidget *font_check;
    GtkWidget *font_button;
    GtkWidget *date_combobox;
    GtkWidget *date_example;
} AppearanceWidget;

static const char *DATE_FORMATS[] = {
    FSEARCH_COLUMN_DEFAULT_DATE_FORMAT,
    "%Y-%m-%d %H:%M:%S",
    "%Y-%m-%d",
    "%d.%m.%Y %H:%M",
    "%d/%m/%Y %H:%M",
    "%m/%d/%Y %I:%M %p",
    "%e %b %Y %H:%M",
    // Whatever is usual in the language of the system
    "%x %X",
};

static void
append_css_string(GString *css, const char *text) {
    g_string_append_c(css, '"');
    for (const char *c = text; *c; ++c) {
        if (*c == '"' || *c == '\\') {
            g_string_append_c(css, '\\');
        }
        g_string_append_c(css, *c);
    }
    g_string_append_c(css, '"');
}

static char *
font_to_css(const char *font) {
    if (!font || !*font) {
        return NULL;
    }
    g_autoptr(PangoFontDescription) description = pango_font_description_from_string(font);
    const PangoFontMask fields = pango_font_description_get_set_fields(description);

    GString *css = g_string_new(".fsearch_results, .fsearch_results button {");
    const char *family = pango_font_description_get_family(description);
    if (family && *family) {
        // Might be a list with alternatives
        g_auto(GStrv) names = g_strsplit(family, ",", -1);
        g_string_append(css, "font-family:");
        for (uint32_t i = 0; names[i]; ++i) {
            g_string_append(css, i > 0 ? "," : "");
            append_css_string(css, g_strstrip(names[i]));
        }
        g_string_append_c(css, ';');
    }
    const int size = pango_font_description_get_size(description);
    if (size > 0) {
        // CSS wants a dot, no matter what the language of the system is
        char number[G_ASCII_DTOSTR_BUF_SIZE] = "";
        g_ascii_formatd(number, sizeof(number), "%.2f", (double)size / PANGO_SCALE);
        g_string_append_printf(css,
                               "font-size:%s%s;",
                               number,
                               pango_font_description_get_size_is_absolute(description) ? "px" : "pt");
    }
    if (fields & PANGO_FONT_MASK_WEIGHT) {
        // CSS knows only multiples of 100
        const int weight = CLAMP((pango_font_description_get_weight(description) + 50) / 100 * 100, 100, 900);
        g_string_append_printf(css, "font-weight:%d;", weight);
    }
    if (fields & PANGO_FONT_MASK_STYLE) {
        const PangoStyle style = pango_font_description_get_style(description);
        g_string_append_printf(css,
                               "font-style:%s;",
                               style == PANGO_STYLE_ITALIC    ? "italic"
                               : style == PANGO_STYLE_OBLIQUE ? "oblique"
                                                              : "normal");
    }
    g_string_append_c(css, '}');
    return g_string_free(css, FALSE);
}

// The size of the text in the results and the search field
static char *
zoom_to_css(const FsearchConfig *config) {
    if (config->text_zoom == 0) {
        return g_strdup("");
    }
    g_autofree char *system_font = NULL;
    g_object_get(gtk_settings_get_default(), "gtk-font-name", &system_font, NULL);
    const char *fonts[] = {config->list_font, config->windows_style ? NULL : system_font};
    double size = WINDOWS_FONT_SIZE;
    const char *unit = "pt";
    for (uint32_t i = 0; i < G_N_ELEMENTS(fonts); ++i) {
        g_autoptr(PangoFontDescription) description = pango_font_description_from_string(fonts[i] ? fonts[i] : "");
        if (pango_font_description_get_size(description) > 0) {
            size = (double)pango_font_description_get_size(description) / PANGO_SCALE;
            unit = pango_font_description_get_size_is_absolute(description) ? "px" : "pt";
            break;
        }
    }
    char number[G_ASCII_DTOSTR_BUF_SIZE] = "";
    g_ascii_formatd(number, sizeof(number), "%.2f", MAX(size + config->text_zoom, 5));
    return g_strdup_printf(".fsearch_results, .fsearch_results button, .fsearch-main-window entry {font-size:%s%s;}",
                           number,
                           unit);
}

static char *
get_windows_css(bool dark) {
    g_autoptr(GBytes) bytes = g_resources_lookup_data(WINDOWS_CSS, G_RESOURCE_LOOKUP_FLAGS_NONE, NULL);
    g_return_val_if_fail(bytes, NULL);

    GString *css = g_string_new(NULL);
    for (uint32_t i = 0; i < G_N_ELEMENTS(WINDOWS_COLORS); ++i) {
        const WindowsColor *color = &WINDOWS_COLORS[i];
        g_string_append_printf(css, "@define-color %s %s;\n", color->name, dark ? color->dark : color->light);
    }
    gsize size = 0;
    const char *data = g_bytes_get_data(bytes, &size);
    g_string_append_len(css, data, (gssize)size);
    return g_string_free(css, FALSE);
}

static void
apply_windows_style(const FsearchConfig *config) {
    static GtkCssProvider *provider = NULL;
    GtkSettings *settings = gtk_settings_get_default();
    if (!config->windows_style) {
        if (provider) {
            gtk_style_context_remove_provider_for_screen(gdk_screen_get_default(), GTK_STYLE_PROVIDER(provider));
            g_clear_object(&provider);
            gtk_settings_reset_property(settings, "gtk-theme-name");
            gtk_settings_reset_property(settings, "gtk-overlay-scrolling");
        }
        return;
    }
    if (!provider) {
        provider = gtk_css_provider_new();
        gtk_style_context_add_provider_for_screen(gdk_screen_get_default(),
                                                  GTK_STYLE_PROVIDER(provider),
                                                  GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
        g_object_set(settings,
                     // It's part of GTK, and the only one which the style was made for
                     "gtk-theme-name",
                     "Adwaita",
                     "gtk-overlay-scrolling",
                     FALSE,
                     NULL);
    }
    g_autofree char *css = get_windows_css(config->enable_dark_theme);
    g_autoptr(GError) error = NULL;
    if (!gtk_css_provider_load_from_data(provider, css, -1, &error)) {
        g_warning("Failed to load the Windows style: %s", error->message);
    }
}

void
fsearch_appearance_apply(const FsearchConfig *config) {
    // The font of the results has to be able to replace the one of the style
    apply_windows_style(config);

    static GtkCssProvider *provider = NULL;
    if (!provider) {
        provider = gtk_css_provider_new();
        gtk_style_context_add_provider_for_screen(gdk_screen_get_default(),
                                                  GTK_STYLE_PROVIDER(provider),
                                                  GTK_STYLE_PROVIDER_PRIORITY_APPLICATION + 1);
    }
    g_autofree char *font_css = font_to_css(config->list_font);
    g_autofree char *zoom_css = zoom_to_css(config);
    g_autofree char *css = g_strconcat(font_css ? font_css : "", zoom_css, NULL);
    g_autoptr(GError) error = NULL;
    if (!gtk_css_provider_load_from_data(provider, css, -1, &error)) {
        g_warning("Failed to use the font \"%s\": %s", config->list_font, error->message);
    }
}

static char *
get_date_format(AppearanceWidget *self) {
    return gtk_combo_box_text_get_active_text(GTK_COMBO_BOX_TEXT(self->date_combobox));
}

static void
on_date_format_changed(AppearanceWidget *self) {
    g_autofree char *format = get_date_format(self);
    g_autofree char *example = fsearch_column_format_time(time(NULL), format);
    gtk_label_set_text(GTK_LABEL(self->date_example), example);
}

GtkWidget *
fsearch_appearance_widget_new(const FsearchConfig *config) {
    AppearanceWidget *self = g_new0(AppearanceWidget, 1);

    GtkWidget *grid = gtk_grid_new();
    gtk_grid_set_column_spacing(GTK_GRID(grid), 12);
    gtk_grid_set_row_spacing(GTK_GRID(grid), 6);
    gtk_widget_set_margin_start(grid, 12);
    gtk_widget_set_margin_end(grid, 6);
    gtk_widget_set_margin_top(grid, 4);
    gtk_widget_set_margin_bottom(grid, 6);

    self->windows_check = gtk_check_button_new_with_mnemonic(_("_Windows style instead of the theme of the desktop"));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(self->windows_check), config->windows_style);
    gtk_grid_attach(GTK_GRID(grid), self->windows_check, 0, 3, 2, 1);

    GtkWidget *size_label = gtk_label_new_with_mnemonic(_("Format of _sizes:"));
    gtk_widget_set_halign(size_label, GTK_ALIGN_START);
    self->size_combobox = gtk_combo_box_text_new();
    // In the order of FsearchConfigSizeFormat
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(self->size_combobox), _("Automatic"));
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(self->size_combobox), _("KB"));
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(self->size_combobox), _("Bytes"));
    gtk_combo_box_set_active(GTK_COMBO_BOX(self->size_combobox),
                             CLAMP((int)config->size_format, 0, N_CONFIG_SIZE_FORMATS - 1));
    gtk_label_set_mnemonic_widget(GTK_LABEL(size_label), self->size_combobox);
    gtk_grid_attach(GTK_GRID(grid), size_label, 0, 4, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), self->size_combobox, 1, 4, 1, 1);

    self->font_check = gtk_check_button_new_with_mnemonic(_("_Font of the results:"));
    self->font_button = gtk_font_button_new();
    gtk_widget_set_hexpand(self->font_button, TRUE);
    gtk_font_button_set_title(GTK_FONT_BUTTON(self->font_button), _("Font of the Results"));
    const bool has_font = config->list_font && *config->list_font;
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(self->font_check), has_font);
    if (has_font) {
        gtk_font_chooser_set_font(GTK_FONT_CHOOSER(self->font_button), config->list_font);
    }
    else {
        g_autofree char *system_font = NULL;
        g_object_get(gtk_settings_get_default(), "gtk-font-name", &system_font, NULL);
        gtk_font_chooser_set_font(GTK_FONT_CHOOSER(self->font_button), system_font);
    }
    g_object_bind_property(self->font_check, "active", self->font_button, "sensitive", G_BINDING_SYNC_CREATE);
    gtk_grid_attach(GTK_GRID(grid), self->font_check, 0, 0, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), self->font_button, 1, 0, 1, 1);

    GtkWidget *date_label = gtk_label_new_with_mnemonic(_("Format of _dates:"));
    gtk_widget_set_halign(date_label, GTK_ALIGN_START);
    self->date_combobox = gtk_combo_box_text_new_with_entry();
    gtk_widget_set_tooltip_text(self->date_combobox,
                                _("%Y year, %m month, %d day, %H hour, %M minute, %S second. All other codes of "
                                  "“date” work as well."));
    for (uint32_t i = 0; i < G_N_ELEMENTS(DATE_FORMATS); ++i) {
        gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(self->date_combobox), DATE_FORMATS[i]);
    }
    GtkWidget *date_entry = gtk_bin_get_child(GTK_BIN(self->date_combobox));
    gtk_entry_set_text(GTK_ENTRY(date_entry),
                       config->date_format && *config->date_format ? config->date_format
                                                                   : FSEARCH_COLUMN_DEFAULT_DATE_FORMAT);
    gtk_label_set_mnemonic_widget(GTK_LABEL(date_label), date_entry);
    self->date_example = gtk_label_new(NULL);
    gtk_widget_set_halign(self->date_example, GTK_ALIGN_START);
    gtk_label_set_ellipsize(GTK_LABEL(self->date_example), PANGO_ELLIPSIZE_END);
    gtk_style_context_add_class(gtk_widget_get_style_context(self->date_example), GTK_STYLE_CLASS_DIM_LABEL);
    gtk_grid_attach(GTK_GRID(grid), date_label, 0, 1, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), self->date_combobox, 1, 1, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), self->date_example, 1, 2, 1, 1);
    g_signal_connect_swapped(self->date_combobox, "changed", G_CALLBACK(on_date_format_changed), self);
    on_date_format_changed(self);

    GtkWidget *title = gtk_label_new(NULL);
    g_autofree char *markup = g_markup_printf_escaped("<b>%s</b>", _("Appearance:"));
    gtk_label_set_markup(GTK_LABEL(title), markup);
    GtkWidget *frame = gtk_frame_new(NULL);
    gtk_frame_set_shadow_type(GTK_FRAME(frame), GTK_SHADOW_NONE);
    gtk_frame_set_label_widget(GTK_FRAME(frame), title);
    gtk_container_add(GTK_CONTAINER(frame), grid);
    g_object_set_data_full(G_OBJECT(frame), "appearance-widget", self, g_free);
    gtk_widget_show_all(frame);
    return frame;
}

void
fsearch_appearance_widget_update_config(GtkWidget *widget, FsearchConfig *config) {
    AppearanceWidget *self = g_object_get_data(G_OBJECT(widget), "appearance-widget");
    g_return_if_fail(self);

    config->windows_style = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(self->windows_check));
    config->size_format = gtk_combo_box_get_active(GTK_COMBO_BOX(self->size_combobox));

    g_clear_pointer(&config->list_font, g_free);
    if (gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(self->font_check))) {
        config->list_font = gtk_font_chooser_get_font(GTK_FONT_CHOOSER(self->font_button));
    }

    g_clear_pointer(&config->date_format, g_free);
    g_autofree char *format = get_date_format(self);
    if (format && *g_strstrip(format) && g_strcmp0(format, FSEARCH_COLUMN_DEFAULT_DATE_FORMAT) != 0) {
        config->date_format = g_steal_pointer(&format);
    }
}
