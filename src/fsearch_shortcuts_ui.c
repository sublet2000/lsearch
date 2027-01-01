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

#include "fsearch_shortcuts_ui.h"

#include "fsearch_config.h"
#include "fsearch_database_entry.h"
#include "fsearch_file_utils.h"
#include "fsearch_shortcuts.h"
#include "fsearch_ui_utils.h"

#include <glib/gi18n.h>
#include <limits.h>

#define NUM_RUNS_TO_CONFIRM 10

static FsearchShortcuts *current = NULL;
// The commands which have a shortcut at the moment
static uint32_t num_applied_commands = 0;

static char *
get_path(void) {
    char config_dir[PATH_MAX] = "";
    config_build_dir(config_dir, sizeof(config_dir));
    return g_build_filename(config_dir, "shortcuts.conf", NULL);
}

void
fsearch_shortcuts_ui_init(void) {
    g_return_if_fail(!current);
    g_autofree char *path = get_path();
    current = fsearch_shortcuts_load(path);
}

void
fsearch_shortcuts_ui_free(void) {
    g_clear_pointer(&current, fsearch_shortcuts_free);
}

static void
set_accel(GtkApplication *app, const char *action, const char *accel) {
    const char *accels[] = {accel && *accel ? accel : NULL, NULL};
    gtk_application_set_accels_for_action(app, action, accels);
}

void
fsearch_shortcuts_ui_apply(GtkApplication *app, bool exit_on_escape) {
    g_return_if_fail(current);

    uint32_t num_shortcuts = 0;
    const FsearchShortcut *shortcuts = fsearch_shortcuts_get_all(&num_shortcuts);
    for (uint32_t i = 0; i < num_shortcuts; ++i) {
        if (!shortcuts[i].results_only) {
            g_auto(GStrv) accels = fsearch_shortcuts_get_all_accels(current, &shortcuts[i]);
            if (exit_on_escape && g_strcmp0(shortcuts[i].action, "app.quit") == 0) {
                const guint num_accels = g_strv_length(accels);
                accels = g_renew(char *, accels, num_accels + 2);
                accels[num_accels] = g_strdup("Escape");
                accels[num_accels + 1] = NULL;
            }
            gtk_application_set_accels_for_action(app, shortcuts[i].action, (const char *const *)accels);
        }
    }
    // GTK doesn't accept Tab as a shortcut in the settings
    set_accel(app, "win.toggle_focus", "Tab");
    set_accel(app, "win.hide_window", exit_on_escape ? NULL : "Escape");

    for (uint32_t i = 0; i < MAX(num_applied_commands, current->commands->len); ++i) {
        g_autofree char *action = g_strdup_printf("win.run_command(uint32 %u)", i);
        const FsearchCommand *command = i < current->commands->len ? g_ptr_array_index(current->commands, i) : NULL;
        set_accel(app, action, command ? command->accel : NULL);
    }
    num_applied_commands = current->commands->len;
}

// region Keys in the results

static bool
activate_shortcut(FsearchApplicationWindow *win, guint keyval, GdkModifierType modifiers) {
    uint32_t num_shortcuts = 0;
    const FsearchShortcut *shortcuts = fsearch_shortcuts_get_all(&num_shortcuts);
    for (uint32_t i = 0; i < num_shortcuts; ++i) {
        if (!shortcuts[i].results_only) {
            continue;
        }
        g_auto(GStrv) accels = fsearch_shortcuts_get_all_accels(current, &shortcuts[i]);
        for (uint32_t a = 0; accels[a]; ++a) {
            guint accel_keyval = 0;
            GdkModifierType accel_modifiers = 0;
            gtk_accelerator_parse(accels[a], &accel_keyval, &accel_modifiers);
            if (accel_keyval != 0 && accel_keyval == keyval && accel_modifiers == modifiers) {
                // All of them belong to the window and have no parameter
                g_action_group_activate_action(G_ACTION_GROUP(win), shortcuts[i].action + strlen("win."), NULL);
                return true;
            }
        }
    }
    return false;
}

gboolean
fsearch_shortcuts_ui_handle_key(FsearchApplicationWindow *win, GdkEvent *event) {
    g_return_val_if_fail(current, GDK_EVENT_PROPAGATE);

    guint keyval = 0;
    GdkModifierType state = 0;
    if (!gdk_event_get_keyval(event, &keyval) || !gdk_event_get_state(event, &state)) {
        return GDK_EVENT_PROPAGATE;
    }
    keyval = keyval == GDK_KEY_KP_Enter ? GDK_KEY_Return : gdk_keyval_to_lower(keyval);
    const GdkModifierType modifiers = state & gtk_accelerator_get_default_mod_mask();
    if (activate_shortcut(win, keyval, modifiers)) {
        return GDK_EVENT_STOP;
    }

    // Some keyboards need Shift to type e.g. a plus sign, then it isn't part of the shortcut
    guint16 keycode = 0;
    GdkModifierType consumed = 0;
    gdk_event_get_keycode(event, &keycode);
    gdk_keymap_translate_keyboard_state(gdk_keymap_get_for_display(gtk_widget_get_display(GTK_WIDGET(win))),
                                        keycode,
                                        state,
                                        event->key.group,
                                        NULL,
                                        NULL,
                                        NULL,
                                        &consumed);
    if ((modifiers & consumed) != 0 && gdk_keyval_to_lower(keyval) == gdk_keyval_to_upper(keyval)
        && activate_shortcut(win, keyval, modifiers & ~consumed)) {
        return GDK_EVENT_STOP;
    }
    return GDK_EVENT_PROPAGATE;
}

static bool
activate_detailed_action(FsearchApplicationWindow *win, const char *detailed_action) {
    const bool is_app_action = g_str_has_prefix(detailed_action, "app.");
    g_autofree char *name = NULL;
    g_autoptr(GVariant) target = NULL;
    // "win." is just as long
    if (!g_action_parse_detailed_name(detailed_action + strlen("app."), &name, &target, NULL)) {
        return false;
    }
    GActionGroup *group = is_app_action ? G_ACTION_GROUP(FSEARCH_APPLICATION_DEFAULT) : G_ACTION_GROUP(win);
    g_action_group_activate_action(group, name, target);
    return true;
}

gboolean
fsearch_shortcuts_ui_handle_shift(FsearchApplicationWindow *win, GdkEventKey *event) {
    g_return_val_if_fail(current, GDK_EVENT_PROPAGATE);

    const GdkModifierType modifiers = event->state & gtk_accelerator_get_default_mod_mask();
    // Shift alone is needed to type
    if (!(modifiers & GDK_SHIFT_MASK) || modifiers == GDK_SHIFT_MASK) {
        return GDK_EVENT_PROPAGATE;
    }
    GdkKeymap *keymap = gdk_keymap_get_for_display(gtk_widget_get_display(GTK_WIDGET(win)));
    const GdkKeymapKey key = {.keycode = event->hardware_keycode, .group = event->group, .level = 0};
    const GdkKeymapKey shifted_key = {.keycode = event->hardware_keycode, .group = event->group, .level = 1};
    const guint keyval = gdk_keymap_lookup_key(keymap, &key);
    // On some keyboards a digit needs Shift itself
    const guint shifted_keyval = gdk_keymap_lookup_key(keymap, &shifted_key);
    const guint digit = shifted_keyval >= GDK_KEY_0 && shifted_keyval <= GDK_KEY_9 ? shifted_keyval : 0;

    uint32_t num_shortcuts = 0;
    const FsearchShortcut *shortcuts = fsearch_shortcuts_get_all(&num_shortcuts);
    for (uint32_t i = 0; i < num_shortcuts; ++i) {
        if (shortcuts[i].results_only) {
            continue;
        }
        g_auto(GStrv) accels = fsearch_shortcuts_get_all_accels(current, &shortcuts[i]);
        for (uint32_t a = 0; accels[a]; ++a) {
            guint accel_keyval = 0;
            GdkModifierType accel_modifiers = 0;
            gtk_accelerator_parse(accels[a], &accel_keyval, &accel_modifiers);
            if (accel_keyval != 0 && accel_modifiers == modifiers
                && (accel_keyval == keyval || accel_keyval == digit)
                && activate_detailed_action(win, shortcuts[i].action)) {
                return GDK_EVENT_STOP;
            }
        }
    }
    return GDK_EVENT_PROPAGATE;
}

// endregion

// region Context menu

static const FsearchShortcut *
get_shortcut_for_menu_item(GMenuModel *menu, int idx) {
    g_autofree char *action = NULL;
    if (!g_menu_model_get_item_attribute(menu, idx, G_MENU_ATTRIBUTE_ACTION, "s", &action)) {
        return NULL;
    }
    uint32_t num_shortcuts = 0;
    const FsearchShortcut *shortcuts = fsearch_shortcuts_get_all(&num_shortcuts);
    for (uint32_t i = 0; i < num_shortcuts; ++i) {
        if (g_strcmp0(shortcuts[i].action, action) == 0) {
            return &shortcuts[i];
        }
    }
    return NULL;
}

static void
update_accels(GMenuModel *menu, bool is_menu_bar) {
    for (int i = 0; i < g_menu_model_get_n_items(menu); ++i) {
        for (uint32_t l = 0; l < 2; ++l) {
            g_autoptr(GMenuModel) link = g_menu_model_get_item_link(menu,
                                                                    i,
                                                                    l == 0 ? G_MENU_LINK_SECTION : G_MENU_LINK_SUBMENU);
            if (link) {
                update_accels(link, is_menu_bar);
            }
        }
        const FsearchShortcut *shortcut = get_shortcut_for_menu_item(menu, i);
        // GTK adds the others to the menu bar on its own
        if (shortcut && G_IS_MENU(menu) && (shortcut->results_only || !is_menu_bar)) {
            const char *accel = fsearch_shortcuts_get_accel(current, shortcut);
            g_autoptr(GMenuItem) item = g_menu_item_new_from_model(menu, i);
            g_menu_item_set_attribute(item, "accel", *accel ? "s" : NULL, accel);
            g_menu_remove(G_MENU(menu), i);
            g_menu_insert_item(G_MENU(menu), i, item);
        }
    }
}

void
fsearch_shortcuts_ui_update_menu_bar(GMenu *menu) {
    g_return_if_fail(current);
    update_accels(G_MENU_MODEL(menu), true);
}

void
fsearch_shortcuts_ui_fill_menu(GMenu *menu) {
    g_return_if_fail(current);

    update_accels(G_MENU_MODEL(menu), false);
    if (current->commands->len == 0) {
        return;
    }
    g_autoptr(GMenu) section = g_menu_new();
    for (uint32_t i = 0; i < current->commands->len; ++i) {
        const FsearchCommand *command = g_ptr_array_index(current->commands, i);
        // An underscore marks the key to select a menu item, unless it's doubled
        g_auto(GStrv) parts = g_strsplit(command->name, "_", -1);
        g_autofree char *label = g_strjoinv("__", parts);
        g_autoptr(GMenuItem) item = g_menu_item_new(label, NULL);
        g_menu_item_set_action_and_target(item, "win.run_command", "u", i);
        g_menu_append_item(section, item);
    }
    // After the items to open something
    g_menu_insert_section(menu, 1, NULL, G_MENU_MODEL(section));
}

// endregion

// region Running commands

typedef struct {
    FsearchApplicationWindow *win;
    // GStrv, one for each program to start
    GPtrArray *commands;
    // Where the first file is
    char *folder;
} RunContext;

static void
run_context_free(RunContext *ctx) {
    g_ptr_array_unref(ctx->commands);
    g_free(ctx->folder);
    g_object_unref(ctx->win);
    g_free(ctx);
}

static void
run(RunContext *ctx) {
    g_autoptr(GString) errors = g_string_new(NULL);
    for (uint32_t i = 0; i < ctx->commands->len; ++i) {
        g_autoptr(GError) error = NULL;
        if (!fsearch_file_utils_spawn(ctx->folder, g_ptr_array_index(ctx->commands, i), &error)) {
            g_string_append_printf(errors, "%s\n", error->message);
            // The others would most likely fail for the same reason
            break;
        }
    }
    if (errors->len > 0) {
        ui_utils_run_gtk_dialog_async(GTK_WIDGET(ctx->win),
                                      GTK_MESSAGE_WARNING,
                                      GTK_BUTTONS_OK,
                                      _("Something went wrong."),
                                      errors->str,
                                      G_CALLBACK(gtk_widget_destroy),
                                      NULL,
                                      NULL);
    }
}

static void
on_run_response(GtkDialog *dialog, int response, gpointer user_data) {
    if (response == GTK_RESPONSE_YES) {
        run(user_data);
    }
    gtk_widget_destroy(GTK_WIDGET(dialog));
}

static void
append_path(FsearchDatabaseEntry *entry, gpointer user_data) {
    g_ptr_array_add(user_data, g_string_free(db_entry_get_path_full(entry), FALSE));
}

void
fsearch_shortcuts_ui_run_command(FsearchApplicationWindow *win, uint32_t idx) {
    g_return_if_fail(current);
    if (idx >= current->commands->len) {
        return;
    }
    g_autoptr(GPtrArray) paths = g_ptr_array_new_with_free_func(g_free);
    fsearch_application_window_selection_for_each(win, append_path, paths);
    if (paths->len == 0) {
        return;
    }

    const FsearchCommand *command = g_ptr_array_index(current->commands, idx);
    g_autoptr(GError) error = NULL;
    g_autoptr(GPtrArray) commands = fsearch_command_build(command->command, paths, &error);
    if (!commands) {
        ui_utils_run_gtk_dialog_async(GTK_WIDGET(win),
                                      GTK_MESSAGE_WARNING,
                                      GTK_BUTTONS_OK,
                                      _("Something went wrong."),
                                      error->message,
                                      G_CALLBACK(gtk_widget_destroy),
                                      NULL,
                                      NULL);
        return;
    }

    RunContext *ctx = g_new0(RunContext, 1);
    ctx->win = g_object_ref(win);
    ctx->folder = g_path_get_dirname(g_ptr_array_index(paths, 0));
    ctx->commands = g_steal_pointer(&commands);
    if (ctx->commands->len < NUM_RUNS_TO_CONFIRM) {
        run(ctx);
        run_context_free(ctx);
        return;
    }
    g_autofree char *question = g_strdup_printf(ngettext("Do you really want to start “%s” %'u time?",
                                                         "Do you really want to start “%s” %'u times?",
                                                         ctx->commands->len),
                                                command->name,
                                                ctx->commands->len);
    ui_utils_run_gtk_dialog_async(GTK_WIDGET(win),
                                  GTK_MESSAGE_WARNING,
                                  GTK_BUTTONS_YES_NO,
                                  _("Running Command…"),
                                  question,
                                  G_CALLBACK(on_run_response),
                                  ctx,
                                  (GDestroyNotify)run_context_free);
}

// endregion

// region Settings

enum { SHORTCUT_COLUMN_TITLE, SHORTCUT_COLUMN_KEY, SHORTCUT_COLUMN_MODIFIERS, NUM_SHORTCUT_COLUMNS };
enum { COMMAND_COLUMN_NAME, COMMAND_COLUMN_COMMAND, COMMAND_COLUMN_KEY, COMMAND_COLUMN_MODIFIERS, NUM_COMMAND_COLUMNS };

typedef struct {
    FsearchShortcuts *shortcuts;
    GtkListStore *shortcut_store;
    GtkListStore *command_store;
    GtkWidget *shortcut_view;
    GtkWidget *command_view;
    GtkWidget *shortcut_message;
    GtkWidget *command_message;
    GtkWidget *reset_button;
    GtkWidget *remove_button;
    GtkWidget *up_button;
    GtkWidget *down_button;
} Settings;

static void
settings_free(Settings *self) {
    fsearch_shortcuts_free(self->shortcuts);
    g_object_unref(self->shortcut_store);
    g_object_unref(self->command_store);
    g_free(self);
}

static void
show_message(Settings *self, const char *message) {
    gtk_label_set_text(GTK_LABEL(self->shortcut_message), message);
    gtk_label_set_text(GTK_LABEL(self->command_message), message);
}

static int
get_selected(GtkWidget *view) {
    GtkTreeModel *model = NULL;
    GtkTreeIter iter = {};
    if (!gtk_tree_selection_get_selected(gtk_tree_view_get_selection(GTK_TREE_VIEW(view)), &model, &iter)) {
        return -1;
    }
    g_autoptr(GtkTreePath) path = gtk_tree_model_get_path(model, &iter);
    return gtk_tree_path_get_indices(path)[0];
}

static void
update_buttons(Settings *self) {
    const int num_commands = (int)self->shortcuts->commands->len;
    const int selected = get_selected(self->command_view);
    gtk_widget_set_sensitive(self->remove_button, selected >= 0);
    gtk_widget_set_sensitive(self->up_button, selected > 0);
    gtk_widget_set_sensitive(self->down_button, selected >= 0 && selected + 1 < num_commands);
    gtk_widget_set_sensitive(self->reset_button, get_selected(self->shortcut_view) >= 0);
}

// Keeps the rows, so the selection and the scroll position don't change
static void
update_stores(Settings *self) {
    uint32_t num_shortcuts = 0;
    const FsearchShortcut *shortcuts = fsearch_shortcuts_get_all(&num_shortcuts);
    GtkTreeIter iter = {};
    for (uint32_t i = 0; i < num_shortcuts; ++i) {
        if (!gtk_tree_model_iter_nth_child(GTK_TREE_MODEL(self->shortcut_store), &iter, NULL, (int)i)) {
            gtk_list_store_append(self->shortcut_store, &iter);
        }
        guint keyval = 0;
        GdkModifierType modifiers = 0;
        gtk_accelerator_parse(fsearch_shortcuts_get_accel(self->shortcuts, &shortcuts[i]), &keyval, &modifiers);
        gtk_list_store_set(self->shortcut_store,
                           &iter,
                           SHORTCUT_COLUMN_TITLE,
                           _(shortcuts[i].title),
                           SHORTCUT_COLUMN_KEY,
                           keyval,
                           SHORTCUT_COLUMN_MODIFIERS,
                           modifiers,
                           -1);
    }

    GPtrArray *commands = self->shortcuts->commands;
    for (uint32_t i = 0; i < commands->len; ++i) {
        const FsearchCommand *command = g_ptr_array_index(commands, i);
        if (!gtk_tree_model_iter_nth_child(GTK_TREE_MODEL(self->command_store), &iter, NULL, (int)i)) {
            gtk_list_store_append(self->command_store, &iter);
        }
        guint keyval = 0;
        GdkModifierType modifiers = 0;
        gtk_accelerator_parse(command->accel, &keyval, &modifiers);
        gtk_list_store_set(self->command_store,
                           &iter,
                           COMMAND_COLUMN_NAME,
                           command->name,
                           COMMAND_COLUMN_COMMAND,
                           command->command,
                           COMMAND_COLUMN_KEY,
                           keyval,
                           COMMAND_COLUMN_MODIFIERS,
                           modifiers,
                           -1);
    }
    while (gtk_tree_model_iter_nth_child(GTK_TREE_MODEL(self->command_store), &iter, NULL, (int)commands->len)) {
        gtk_list_store_remove(self->command_store, &iter);
    }
    update_buttons(self);
}

// Some keys are needed to type a search or to move around
static bool
is_key_allowed(guint keyval, GdkModifierType modifiers, bool results_only) {
    if ((modifiers & ~GDK_SHIFT_MASK) != 0) {
        return true;
    }
    switch (keyval) {
    case GDK_KEY_Up:
    case GDK_KEY_Down:
    case GDK_KEY_Left:
    case GDK_KEY_Right:
    case GDK_KEY_Page_Up:
    case GDK_KEY_Page_Down:
    case GDK_KEY_Home:
    case GDK_KEY_End:
    case GDK_KEY_Menu:
    case GDK_KEY_Escape:
        return false;
    case GDK_KEY_Return:
    case GDK_KEY_KP_Enter:
    case GDK_KEY_Delete:
    case GDK_KEY_KP_Delete:
    case GDK_KEY_BackSpace:
        return results_only;
    default:
        return results_only || gdk_keyval_to_unicode(keyval) < 0x20;
    }
}

static bool
is_same_accel(const char *accel, guint keyval, GdkModifierType modifiers) {
    guint accel_keyval = 0;
    GdkModifierType accel_modifiers = 0;
    gtk_accelerator_parse(accel, &accel_keyval, &accel_modifiers);
    return accel_keyval != 0 && accel_keyval == keyval && accel_modifiers == modifiers;
}

// Either `shortcut` or `command` is NULL
static void
assign(Settings *self, const FsearchShortcut *shortcut, FsearchCommand *command, guint keyval, GdkModifierType modifiers) {
    g_autofree char *label = gtk_accelerator_get_label(keyval, modifiers);
    if (!is_key_allowed(keyval, modifiers, shortcut && shortcut->results_only)) {
        g_autofree char *message = g_strdup_printf(_("“%s” has another use. Try it together with Ctrl or Alt."), label);
        show_message(self, message);
        return;
    }
    show_message(self, "");

    // Every key can only have one meaning
    const char *old_owner = NULL;
    uint32_t num_shortcuts = 0;
    const FsearchShortcut *shortcuts = fsearch_shortcuts_get_all(&num_shortcuts);
    for (uint32_t i = 0; i < num_shortcuts; ++i) {
        if (&shortcuts[i] != shortcut
            && is_same_accel(fsearch_shortcuts_get_accel(self->shortcuts, &shortcuts[i]), keyval, modifiers)) {
            fsearch_shortcuts_set_accel(self->shortcuts, &shortcuts[i], "");
            old_owner = _(shortcuts[i].title);
        }
    }
    for (uint32_t i = 0; i < self->shortcuts->commands->len; ++i) {
        FsearchCommand *other = g_ptr_array_index(self->shortcuts->commands, i);
        if (other != command && is_same_accel(other->accel, keyval, modifiers)) {
            other->accel[0] = '\0';
            old_owner = other->name;
        }
    }
    if (old_owner) {
        g_autofree char *message = g_strdup_printf(_("“%s” was the shortcut of “%s”, which has none anymore."),
                                                   label,
                                                   old_owner);
        show_message(self, message);
    }

    if (shortcut) {
        const bool is_default = is_same_accel(shortcut->default_accel, keyval, modifiers);
        g_autofree char *accel = gtk_accelerator_name(keyval, modifiers);
        fsearch_shortcuts_set_accel(self->shortcuts, shortcut, is_default ? NULL : accel);
    }
    else {
        g_free(command->accel);
        command->accel = gtk_accelerator_name(keyval, modifiers);
    }
    update_stores(self);
}

static const FsearchShortcut *
get_shortcut_for_path(const char *path) {
    uint32_t num_shortcuts = 0;
    const FsearchShortcut *shortcuts = fsearch_shortcuts_get_all(&num_shortcuts);
    const guint64 idx = g_ascii_strtoull(path, NULL, 10);
    return idx < num_shortcuts ? &shortcuts[idx] : NULL;
}

static FsearchCommand *
get_command_for_path(Settings *self, const char *path) {
    const guint64 idx = g_ascii_strtoull(path, NULL, 10);
    return idx < self->shortcuts->commands->len ? g_ptr_array_index(self->shortcuts->commands, idx) : NULL;
}

static void
on_shortcut_edited(GtkCellRendererAccel *renderer,
                   const char *path,
                   guint keyval,
                   GdkModifierType modifiers,
                   guint keycode,
                   Settings *self) {
    const FsearchShortcut *shortcut = get_shortcut_for_path(path);
    if (shortcut) {
        assign(self, shortcut, NULL, keyval, modifiers);
    }
}

static void
on_shortcut_cleared(GtkCellRendererAccel *renderer, const char *path, Settings *self) {
    const FsearchShortcut *shortcut = get_shortcut_for_path(path);
    if (shortcut) {
        show_message(self, "");
        fsearch_shortcuts_set_accel(self->shortcuts, shortcut, "");
        update_stores(self);
    }
}

static void
reset_shortcut(Settings *self, const FsearchShortcut *shortcut) {
    guint keyval = 0;
    GdkModifierType modifiers = 0;
    gtk_accelerator_parse(shortcut->default_accel, &keyval, &modifiers);
    if (keyval != 0) {
        assign(self, shortcut, NULL, keyval, modifiers);
    }
    fsearch_shortcuts_set_accel(self->shortcuts, shortcut, NULL);
}

static void
on_reset_clicked(Settings *self) {
    const int selected = get_selected(self->shortcut_view);
    uint32_t num_shortcuts = 0;
    const FsearchShortcut *shortcuts = fsearch_shortcuts_get_all(&num_shortcuts);
    if (selected >= 0) {
        show_message(self, "");
        reset_shortcut(self, &shortcuts[selected]);
        update_stores(self);
    }
}

static void
on_reset_all_clicked(Settings *self) {
    uint32_t num_shortcuts = 0;
    const FsearchShortcut *shortcuts = fsearch_shortcuts_get_all(&num_shortcuts);
    show_message(self, "");
    g_hash_table_remove_all(self->shortcuts->accels);
    // Takes them away from the commands
    for (uint32_t i = 0; i < num_shortcuts; ++i) {
        reset_shortcut(self, &shortcuts[i]);
    }
    update_stores(self);
}

static void
on_command_shortcut_edited(GtkCellRendererAccel *renderer,
                           const char *path,
                           guint keyval,
                           GdkModifierType modifiers,
                           guint keycode,
                           Settings *self) {
    FsearchCommand *command = get_command_for_path(self, path);
    if (command) {
        assign(self, NULL, command, keyval, modifiers);
    }
}

static void
on_command_shortcut_cleared(GtkCellRendererAccel *renderer, const char *path, Settings *self) {
    FsearchCommand *command = get_command_for_path(self, path);
    if (command) {
        show_message(self, "");
        command->accel[0] = '\0';
        update_stores(self);
    }
}

static void
on_command_name_edited(GtkCellRendererText *renderer, const char *path, const char *text, Settings *self) {
    FsearchCommand *command = get_command_for_path(self, path);
    if (command) {
        g_free(command->name);
        command->name = g_strdup(text);
        update_stores(self);
    }
}

static void
on_command_edited(GtkCellRendererText *renderer, const char *path, const char *text, Settings *self) {
    FsearchCommand *command = get_command_for_path(self, path);
    if (!command) {
        return;
    }
    g_free(command->command);
    command->command = g_strdup(text);
    update_stores(self);

    g_autoptr(GPtrArray) no_paths = g_ptr_array_new();
    g_autoptr(GError) error = NULL;
    g_autoptr(GPtrArray) commands = fsearch_command_build(text, no_paths, &error);
    show_message(self, commands ? "" : error->message);
}

static void
select_command(Settings *self, int idx, bool edit) {
    g_autoptr(GtkTreePath) path = gtk_tree_path_new_from_indices(idx, -1);
    gtk_widget_grab_focus(self->command_view);
    gtk_tree_view_set_cursor(GTK_TREE_VIEW(self->command_view),
                             path,
                             gtk_tree_view_get_column(GTK_TREE_VIEW(self->command_view), 0),
                             edit);
}

static void
on_add_command_clicked(Settings *self) {
    g_ptr_array_add(self->shortcuts->commands, fsearch_command_new(_("New command"), "", NULL));
    update_stores(self);
    select_command(self, (int)self->shortcuts->commands->len - 1, true);
}

static void
on_remove_command_clicked(Settings *self) {
    const int selected = get_selected(self->command_view);
    if (selected >= 0) {
        g_ptr_array_remove_index(self->shortcuts->commands, selected);
        update_stores(self);
    }
}

static void
move_command(Settings *self, int offset) {
    const int selected = get_selected(self->command_view);
    const int new_idx = selected + offset;
    GPtrArray *commands = self->shortcuts->commands;
    if (selected >= 0 && new_idx >= 0 && new_idx < (int)commands->len) {
        g_ptr_array_insert(commands, new_idx, g_ptr_array_steal_index(commands, selected));
        update_stores(self);
        select_command(self, new_idx, false);
    }
}

static void
on_up_clicked(Settings *self) {
    move_command(self, -1);
}

static void
on_down_clicked(Settings *self) {
    move_command(self, 1);
}

static GtkWidget *
add_button(Settings *self, GtkWidget *box, const char *label, GCallback callback) {
    GtkWidget *button = gtk_button_new_with_mnemonic(label);
    gtk_container_add(GTK_CONTAINER(box), button);
    g_signal_connect_swapped(button, "clicked", callback, self);
    return button;
}

static void
add_text_column(GtkWidget *view, const char *title, int column_id, int width, GCallback edited, Settings *self) {
    GtkCellRenderer *renderer = gtk_cell_renderer_text_new();
    g_object_set(renderer, "ellipsize", PANGO_ELLIPSIZE_END, NULL);
    if (edited) {
        g_object_set(renderer, "editable", TRUE, NULL);
        g_signal_connect(renderer, "edited", edited, self);
    }
    GtkTreeViewColumn *column = gtk_tree_view_column_new_with_attributes(title, renderer, "text", column_id, NULL);
    gtk_tree_view_column_set_resizable(column, TRUE);
    gtk_tree_view_column_set_expand(column, TRUE);
    gtk_tree_view_column_set_min_width(column, width);
    gtk_tree_view_append_column(GTK_TREE_VIEW(view), column);
}

static void
add_accel_column(GtkWidget *view, int key_column, GCallback edited, GCallback cleared, Settings *self) {
    GtkCellRenderer *renderer = gtk_cell_renderer_accel_new();
    g_object_set(renderer, "editable", TRUE, NULL);
    g_signal_connect(renderer, "accel-edited", edited, self);
    g_signal_connect(renderer, "accel-cleared", cleared, self);
    GtkTreeViewColumn *column = gtk_tree_view_column_new_with_attributes(_("Shortcut"),
                                                                         renderer,
                                                                         "accel-key",
                                                                         key_column,
                                                                         "accel-mods",
                                                                         key_column + 1,
                                                                         NULL);
    gtk_tree_view_column_set_min_width(column, 120);
    gtk_tree_view_append_column(GTK_TREE_VIEW(view), column);
}

static GtkWidget *
new_label(const char *text) {
    GtkWidget *label = gtk_label_new(text);
    gtk_label_set_xalign(GTK_LABEL(label), 0);
    gtk_label_set_line_wrap(GTK_LABEL(label), TRUE);
    gtk_label_set_max_width_chars(GTK_LABEL(label), 60);
    return label;
}

static GtkWidget *
new_page(GtkWidget *view, GtkWidget *buttons, GtkWidget *help, GtkWidget *message) {
    GtkWidget *scrolled = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(scrolled), GTK_SHADOW_IN);
    gtk_container_add(GTK_CONTAINER(scrolled), view);

    GtkWidget *list_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    gtk_box_pack_start(GTK_BOX(list_box), scrolled, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(list_box), buttons, FALSE, FALSE, 0);

    GtkWidget *page = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_container_set_border_width(GTK_CONTAINER(page), 12);
    gtk_box_pack_start(GTK_BOX(page), help, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(page), list_box, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(page), message, FALSE, FALSE, 0);
    return page;
}

void
fsearch_shortcuts_ui_add_settings(GtkNotebook *notebook) {
    g_return_if_fail(current);

    Settings *self = g_new0(Settings, 1);
    self->shortcuts = fsearch_shortcuts_copy(current);
    self->shortcut_store = gtk_list_store_new(NUM_SHORTCUT_COLUMNS, G_TYPE_STRING, G_TYPE_UINT, GDK_TYPE_MODIFIER_TYPE);
    self->command_store = gtk_list_store_new(NUM_COMMAND_COLUMNS,
                                             G_TYPE_STRING,
                                             G_TYPE_STRING,
                                             G_TYPE_UINT,
                                             GDK_TYPE_MODIFIER_TYPE);
    self->shortcut_message = new_label(NULL);
    self->command_message = new_label(NULL);

    self->shortcut_view = gtk_tree_view_new_with_model(GTK_TREE_MODEL(self->shortcut_store));
    add_text_column(self->shortcut_view, _("Action"), SHORTCUT_COLUMN_TITLE, 250, NULL, self);
    add_accel_column(self->shortcut_view,
                     SHORTCUT_COLUMN_KEY,
                     G_CALLBACK(on_shortcut_edited),
                     G_CALLBACK(on_shortcut_cleared),
                     self);
    GtkWidget *shortcut_buttons = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    self->reset_button = add_button(self, shortcut_buttons, _("_Reset"), G_CALLBACK(on_reset_clicked));
    add_button(self, shortcut_buttons, _("Reset _All"), G_CALLBACK(on_reset_all_clicked));

    self->command_view = gtk_tree_view_new_with_model(GTK_TREE_MODEL(self->command_store));
    add_text_column(self->command_view,
                    _("Name"),
                    COMMAND_COLUMN_NAME,
                    120,
                    G_CALLBACK(on_command_name_edited),
                    self);
    add_text_column(self->command_view,
                    _("Command"),
                    COMMAND_COLUMN_COMMAND,
                    180,
                    G_CALLBACK(on_command_edited),
                    self);
    add_accel_column(self->command_view,
                     COMMAND_COLUMN_KEY,
                     G_CALLBACK(on_command_shortcut_edited),
                     G_CALLBACK(on_command_shortcut_cleared),
                     self);
    GtkWidget *command_buttons = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    add_button(self, command_buttons, _("_Add"), G_CALLBACK(on_add_command_clicked));
    self->remove_button = add_button(self, command_buttons, _("_Remove"), G_CALLBACK(on_remove_command_clicked));
    self->up_button = add_button(self, command_buttons, _("Move _Up"), G_CALLBACK(on_up_clicked));
    self->down_button = add_button(self, command_buttons, _("Move _Down"), G_CALLBACK(on_down_clicked));

    g_signal_connect_swapped(gtk_tree_view_get_selection(GTK_TREE_VIEW(self->shortcut_view)),
                             "changed",
                             G_CALLBACK(update_buttons),
                             self);
    g_signal_connect_swapped(gtk_tree_view_get_selection(GTK_TREE_VIEW(self->command_view)),
                             "changed",
                             G_CALLBACK(update_buttons),
                             self);

    GtkWidget *shortcut_page = new_page(self->shortcut_view,
                                        shortcut_buttons,
                                        new_label(_("Click on a shortcut and press the new keys, or Backspace to "
                                                    "remove it.")),
                                        self->shortcut_message);
    GtkWidget *command_page = new_page(self->command_view,
                                       command_buttons,
                                       new_label(_("Commands are part of the context menu of the results. {files} "
                                                   "stands for all selected files. With {file}, {folder} or {name} the "
                                                   "command is run for every file on its own.")),
                                       self->command_message);
    update_stores(self);
    gtk_widget_show_all(shortcut_page);
    gtk_widget_show_all(command_page);
    gtk_notebook_append_page(notebook, shortcut_page, gtk_label_new(_("Shortcuts")));
    gtk_notebook_append_page(notebook, command_page, gtk_label_new(_("Commands")));
    // The signals above can still be emitted while the dialog gets destroyed, so this has to be freed after its widgets
    g_object_set_data_full(G_OBJECT(notebook), "shortcut-settings", self, (GDestroyNotify)settings_free);
}

void
fsearch_shortcuts_ui_save_settings(GtkNotebook *notebook) {
    Settings *self = g_object_get_data(G_OBJECT(notebook), "shortcut-settings");
    g_return_if_fail(self);

    // Those which can't do anything
    for (uint32_t i = self->shortcuts->commands->len; i > 0; --i) {
        const FsearchCommand *command = g_ptr_array_index(self->shortcuts->commands, i - 1);
        if (!*command->command) {
            g_ptr_array_remove_index(self->shortcuts->commands, i - 1);
        }
    }

    fsearch_shortcuts_free(current);
    current = fsearch_shortcuts_copy(self->shortcuts);
    g_autofree char *path = get_path();
    g_autoptr(GError) error = NULL;
    if (!fsearch_shortcuts_save(current, path, &error)) {
        g_warning("Failed to save the shortcuts: %s", error->message);
    }
}

// endregion
