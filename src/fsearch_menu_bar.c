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

#include "fsearch_menu_bar.h"

#include "fsearch_column.h"
#include "fsearch_shortcuts_ui.h"

#include <glib/gi18n.h>

static GMenu *menu_bar = NULL;
static GMenu *filters_menu = NULL;
static GMenu *sort_menu = NULL;

// In the order of Everything, which has attributes instead of permissions
static const struct {
    const char *column_id;
    const char *label;
} SORT_ITEMS[] = {
    {"name", N_("_Name")},
    {"path", N_("_Path")},
    {"size", N_("_Size")},
    {"extension", N_("_Extension")},
    {"type", N_("_Type")},
    {"modified", N_("Date _Modified")},
    {"created", N_("Date _Created")},
    {"accessed", N_("Date Acce_ssed")},
    {"permissions", N_("Pe_rmissions")},
    {"owner", N_("_Owner")},
    {"runs", N_("R_un Count")},
    {"last-run", N_("Date Ru_n")},
};

void
fsearch_menu_bar_init(GtkBuilder *builder) {
    g_return_if_fail(!menu_bar);
    menu_bar = g_object_ref(G_MENU(gtk_builder_get_object(builder, "fsearch_main_menu")));
    filters_menu = g_object_ref(G_MENU(gtk_builder_get_object(builder, "fsearch_filters_menu")));
    sort_menu = g_object_ref(G_MENU(gtk_builder_get_object(builder, "fsearch_sort_menu")));
}

void
fsearch_menu_bar_free(void) {
    g_clear_object(&menu_bar);
    g_clear_object(&filters_menu);
    g_clear_object(&sort_menu);
}

void
fsearch_menu_fill_sort_menu(GMenu *menu, const FsearchConfig *config) {
    g_menu_remove_all(menu);
    for (uint32_t i = 0; i < G_N_ELEMENTS(SORT_ITEMS); ++i) {
        const FsearchColumn *column = fsearch_column_get_for_id(SORT_ITEMS[i].column_id);
        if (fsearch_column_is_available(column, config_get_index_flags(config))) {
            g_autoptr(GMenuItem) item = g_menu_item_new(_(SORT_ITEMS[i].label), NULL);
            g_menu_item_set_action_and_target(item, "win.sort_by", "s", column->id);
            g_menu_append_item(menu, item);
        }
    }
}

void
fsearch_menu_bar_update(const FsearchConfig *config) {
    if (!menu_bar) {
        return;
    }
    g_menu_remove_all(filters_menu);
    for (uint32_t i = 0; i < fsearch_filter_manager_get_num_filters(config->filters); ++i) {
        g_autoptr(FsearchFilter) filter = fsearch_filter_manager_get_filter(config->filters, i);
        // A single underscore would be taken for a mnemonic
        g_auto(GStrv) parts = g_strsplit(filter->name, "_", -1);
        g_autofree char *label = g_strjoinv("__", parts);
        g_autoptr(GMenuItem) item = g_menu_item_new(label, NULL);
        g_menu_item_set_action_and_target(item, "win.filter", "i", i);
        g_menu_append_item(filters_menu, item);
    }

    fsearch_menu_fill_sort_menu(sort_menu, config);
    fsearch_shortcuts_ui_update_menu_bar(menu_bar);
}

void
fsearch_menu_remove_icons(GMenu *menu) {
    for (int i = 0; i < g_menu_model_get_n_items(G_MENU_MODEL(menu)); ++i) {
        const char *links[] = {G_MENU_LINK_SECTION, G_MENU_LINK_SUBMENU};
        for (uint32_t l = 0; l < G_N_ELEMENTS(links); ++l) {
            g_autoptr(GMenuModel) link = g_menu_model_get_item_link(G_MENU_MODEL(menu), i, links[l]);
            if (G_IS_MENU(link)) {
                fsearch_menu_remove_icons(G_MENU(link));
            }
        }
        g_autoptr(GVariant) icon = g_menu_model_get_item_attribute_value(G_MENU_MODEL(menu),
                                                                         i,
                                                                         G_MENU_ATTRIBUTE_ICON,
                                                                         NULL);
        if (icon) {
            g_autoptr(GMenuItem) item = g_menu_item_new_from_model(G_MENU_MODEL(menu), i);
            g_menu_item_set_attribute_value(item, G_MENU_ATTRIBUTE_ICON, NULL);
            g_menu_remove(menu, i);
            g_menu_insert_item(menu, i, item);
        }
    }
}
