/*
   FSearch - A fast file search utility
   Copyright © 2026 Christian Boxdörfer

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

#define G_LOG_DOMAIN "fsearch-application"

#include "fsearch.h"
#include "fsearch_menu_bar.h"
#include "fsearch_appearance.h"
#include "fsearch_bookmarks_ui.h"
#include "fsearch_history_ui.h"
#include "fsearch_instance.h"
#include "fsearch_shortcuts_ui.h"
#include "fsearch_config.h"
#include "fsearch_database.h"
#include "fsearch_database_exclude_manager.h"
#include "fsearch_database_include_manager.h"
#include "fsearch_database_index_properties.h"
#include "fsearch_database_info.h"
#include "fsearch_database_work.h"
#include "fsearch_dbus_service.h"
#include "fsearch_file_utils.h"
#include "fsearch_preferences_dialog.h"
#include "fsearch_preview.h"
#include "fsearch_window.h"

#ifdef HAVE_CONFIG_H
#include <config.h>
#endif

#include <gdk/gdk.h>
#include <gio/gio.h>
#include <gio/gmenumodel.h>
#include <glib-object.h>
#include <glib.h>
#include <glib/gi18n.h>
#include <gtk/gtk.h>
#include <gtk/gtkcssprovider.h>
#include <linux/limits.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <sys/stat.h>

struct _FsearchApplication {
    GtkApplication parent;
    FsearchDatabase *db;
    FsearchConfig *config;

    char *option_search_term;
    bool new_window;
    bool minimized;

    guint file_manager_watch_id;
    bool has_file_manager_on_bus;

    FsearchDatabaseState db_state;
    bool has_index;

    FsearchDbusService *dbus_service;

    uint32_t num_files;
    uint32_t num_folders;
};


G_DEFINE_TYPE(FsearchApplication, fsearch_application, GTK_TYPE_APPLICATION)

static void
move_search_term_to_window(FsearchApplication *self, FsearchApplicationWindow *win) {
    if (!self->option_search_term) {
        return;
    }
    GtkEntry *entry = fsearch_application_window_get_search_entry(win);
    g_return_if_fail(entry);

    gtk_entry_set_text(entry, self->option_search_term);
    g_clear_pointer(&self->option_search_term, g_free);
}

static FsearchApplicationWindow *
get_first_application_window(FsearchApplication *self) {
    GList *windows = gtk_application_get_windows(GTK_APPLICATION(self));

    if (!windows || !FSEARCH_IS_APPLICATION_WINDOW(windows->data)) {
        return NULL;
    }

    return FSEARCH_APPLICATION_WINDOW(windows->data);
}

static GString *
get_application_version(void) {
    GString *version = g_string_new(PACKAGE_VERSION);
#ifdef BUILD_CHANNEL
    if (g_strcmp0(BUILD_CHANNEL, "other") != 0) {
        g_string_append(version, " (");
        g_string_append(version, BUILD_CHANNEL);
        g_string_append(version, ")");
    }
#endif
    return version;
}

static bool
show_url(FsearchApplication *self, const char *url) {
    g_return_val_if_fail(url, false);
    g_return_val_if_fail(FSEARCH_IS_APPLICATION(self), false);

    FsearchApplicationWindow *window = get_first_application_window(self);
    if (!window) {
        return false;
    }

    return gtk_show_uri_on_window(GTK_WINDOW(window), url, GDK_CURRENT_TIME, NULL);
}

static void
action_forum_activated(GSimpleAction *action, GVariant *parameter, gpointer app) {
    show_url(app, "https://github.com/cboxdoerfer/fsearch/discussions/");
}

static void
action_bug_report_activated(GSimpleAction *action, GVariant *parameter, gpointer app) {
    show_url(app, PACKAGE_WEBSITE "/issues/");
}

static void
action_donate_github_activated(GSimpleAction *action, GVariant *parameter, gpointer app) {
    show_url(app, "https://github.com/sponsors/cboxdoerfer");
}

static void
action_donate_paypal_activated(GSimpleAction *action, GVariant *parameter, gpointer app) {
    show_url(app, "https://www.paypal.com/donate/?hosted_button_id=TTXBUD7PMZXN2");
}

static void
action_online_help_activated(GSimpleAction *action, GVariant *parameter, gpointer app) {
    show_url(app, "https://github.com/cboxdoerfer/fsearch/wiki/");
}

static void
show_help(gpointer app, const char *page) {
    g_autofree char *url = g_strdup_printf("help:" APP_DIR_NAME "%s%s", page ? "/" : "", page ? page : "");
    // The help viewer can't see the pages inside a sandbox, and not every desktop has one
    if (fsearch_file_utils_is_sandboxed() || !show_url(app, url)) {
        g_autofree char *online_url = g_strdup_printf(PACKAGE_HELP_URL "%s%s", page ? page : "", page ? ".html" : "");
        show_url(app, online_url);
    }
}

static void
action_help_activated(GSimpleAction *action, GVariant *parameter, gpointer app) {
    show_help(app, NULL);
}

static void
action_search_syntax_help_activated(GSimpleAction *action, GVariant *parameter, gpointer app) {
    show_help(app, "search_syntax");
}

static void
action_regex_help_activated(GSimpleAction *action, GVariant *parameter, gpointer app) {
    show_url(app, "https://www.pcre.org/current/doc/html/pcre2syntax.html");
}

static void
action_website_activated(GSimpleAction *action, GVariant *parameter, gpointer app) {
    show_url(app, PACKAGE_WEBSITE);
}

static void
action_about_activated(GSimpleAction *action, GVariant *parameter, gpointer app) {
    g_assert(FSEARCH_IS_APPLICATION(app));
    FsearchApplicationWindow *window = get_first_application_window(app);
    if (!window) {
        return;
    }

    g_autoptr(GString) version = get_application_version();

    gtk_show_about_dialog(GTK_WINDOW(window),
                          "program-name",
                          PACKAGE_NAME,
                          "logo-icon-name",
                          PACKAGE_ICON_NAME,
                          "license-type",
                          GTK_LICENSE_GPL_2_0,
                          "copyright",
                          "Christian Boxdörfer",
                          "website",
                          PACKAGE_WEBSITE,
                          "version",
                          version->str,
                          "translator-credits",
                          _("translator-credits"),
                          "comments",
                          _("A search utility focusing on performance and advanced features"),
                          NULL);
}

static void
action_quit_activated(GSimpleAction *action, GVariant *parameter, gpointer app) {
    // Close all open windows. This ensures that all refernces to the database will be dropped and the database
    // is properly finalized.
    GList *windows = gtk_application_get_windows(GTK_APPLICATION(app));
    for (GList *l = windows; l != NULL; l = l->next) {
        gtk_window_close(GTK_WINDOW(l->data));
    }
}

static void
on_preferences_dialog_response(GtkDialog *dialog, gint response_id, gpointer user_data) {
    FsearchApplication *self = FSEARCH_APPLICATION(user_data);
    FsearchPreferencesDialog *pref_dialog = FSEARCH_PREFERENCES_DIALOG(dialog);
    if (response_id == GTK_RESPONSE_OK || response_id == GTK_RESPONSE_APPLY) {
        FsearchConfigCompareResult config_diff = {.listview_config_changed = true, .search_config_changed = true};

        FsearchConfig *new_config = fsearch_preferences_dialog_get_config(pref_dialog);
        if (self->config) {
            config_diff = config_cmp(self->config, new_config);
            g_clear_pointer(&self->config, config_free);
        }
        self->config = new_config;
        config_save(self->config);

        g_autofree char *database_path = config_get_database_path(self->config);
        fsearch_database_move_file(self->db, database_path);

        if (config_diff.database_config_changed) {
            fsearch_database_cancel_scan(self->db);
            g_autoptr(FsearchDatabaseWork) work = fsearch_database_work_new_scan(self->config->includes,
                                                                                 self->config->excludes,
                                                                                 config_get_index_flags(self->config));
            fsearch_database_queue_work(self->db, work);
        }

        g_object_set(gtk_settings_get_default(), "gtk-application-prefer-dark-theme", new_config->enable_dark_theme, NULL);
        fsearch_appearance_apply(new_config);

        GList *windows = gtk_application_get_windows(GTK_APPLICATION(self));
        for (GList *w = windows; w; w = w->next) {
            FsearchApplicationWindow *window = w->data;
            if (config_diff.search_config_changed) {
                fsearch_application_window_update_query_flags(window);
            }
            if (config_diff.listview_config_changed || config_diff.database_config_changed) {
                fsearch_application_window_update_listview_config(window);
            }
        }

        fsearch_preferences_dialog_applied(pref_dialog);
        fsearch_shortcuts_ui_apply(GTK_APPLICATION(self), self->config->exit_on_escape);
        fsearch_menu_bar_update(self->config);
    }

    if (response_id != GTK_RESPONSE_APPLY) {
        gtk_widget_destroy(GTK_WIDGET(dialog));
    }
}

static void
action_preferences_activated(GSimpleAction *action, GVariant *parameter, gpointer gapp) {
    g_assert(FSEARCH_IS_APPLICATION(gapp));
    FsearchApplication *self = FSEARCH_APPLICATION(gapp);

    const FsearchPreferencesDialogPage page = g_variant_get_uint32(parameter);

    GtkWindow *win_active = gtk_application_get_active_window(GTK_APPLICATION(self));
    if (!win_active) {
        return;
    }

    GtkWidget *pref = GTK_WIDGET(fsearch_preferences_dialog_new(win_active, self->config));
    fsearch_preferences_dialog_set_page(FSEARCH_PREFERENCES_DIALOG(pref), page);
    g_signal_connect(GTK_DIALOG(pref), "response", G_CALLBACK(on_preferences_dialog_response), self);
    gtk_widget_show(pref);
}

static void
action_cancel_update_database_activated(GSimpleAction *action, GVariant *parameter, gpointer user_data) {
    FsearchApplication *self = FSEARCH_APPLICATION_DEFAULT;
    fsearch_database_cancel_scan(self->db);
}

static void
action_update_database_activated(GSimpleAction *action, GVariant *parameter, gpointer user_data) {
    FsearchApplication *self = FSEARCH_APPLICATION_DEFAULT;

    fsearch_database_cancel_scan(self->db);

    g_autoptr(FsearchDatabaseWork) work = fsearch_database_work_new_rescan();
    fsearch_database_queue_work(self->db, work);
}

static void
show_app_window(FsearchApplication *self, FsearchApplicationWindow *app_window, gboolean minimized) {
    g_return_if_fail(FSEARCH_IS_APPLICATION(self));
    g_return_if_fail(FSEARCH_IS_APPLICATION_WINDOW(app_window));

    move_search_term_to_window(self, app_window);
    fsearch_application_window_focus_search_entry(app_window);

    if (minimized) {
        gtk_widget_show(GTK_WIDGET(app_window));
        gtk_window_iconify(GTK_WINDOW(app_window));
    }
    else {
        gtk_window_present_with_time(GTK_WINDOW(app_window), gtk_get_current_event_time());
    }
}

static void
action_new_window_activated(GSimpleAction *action, GVariant *parameter, gpointer app) {
    FsearchApplicationWindow *app_window = fsearch_application_window_new(FSEARCH_APPLICATION(app));
    FsearchApplication *self = FSEARCH_APPLICATION(app);
    gboolean minimized = g_variant_get_boolean(parameter);

    if (!self->option_search_term) {
        fsearch_bookmarks_ui_start_window(app_window);
    }
    show_app_window(self, app_window, minimized);
}

static void
fsearch_application_shutdown(GApplication *app) {
    g_assert(FSEARCH_IS_APPLICATION(app));
    FsearchApplication *self = FSEARCH_APPLICATION(app);

    for (GList *windows = gtk_application_get_windows(GTK_APPLICATION(app)); windows; windows = windows->next) {
        GtkWindow *window = windows->data;
        if (FSEARCH_IS_APPLICATION_WINDOW(window)) {
            fsearch_application_window_prepare_shutdown(window);
        }
    }

    if (self->file_manager_watch_id) {
        g_bus_unwatch_name(self->file_manager_watch_id);
        self->file_manager_watch_id = 0;
    }

    // close the preview
    fsearch_preview_call_close();

    // All windows have been closed by now, now we need to notify the windowing system about that
    // otherwise the windows would be stuck unresponsive during the rest of the shutdown process
    GdkDisplay *display = gdk_display_get_default();
    if (display) {
        gdk_display_sync(display);
    }

    // Notify the session manager that the database and config are saved, in order to prevent the system from getting
    // shut down.
    const guint inhibit_cookie = gtk_application_inhibit(GTK_APPLICATION(self),
                                                         NULL,
                                                         GTK_APPLICATION_INHIBIT_LOGOUT | GTK_APPLICATION_INHIBIT_SUSPEND,
                                                         _("Saving database and config…"));

    g_clear_pointer(&self->dbus_service, fsearch_dbus_service_free);
    g_clear_object(&self->db); // blocks until the database is saved

    g_clear_pointer(&self->option_search_term, g_free);

    config_save(self->config);

    // database and config have been written at this point.
    if (inhibit_cookie != 0) {
        gtk_application_uninhibit(GTK_APPLICATION(self), inhibit_cookie);
    }

    g_clear_pointer(&self->config, config_free);
    fsearch_menu_bar_free();
    fsearch_bookmarks_ui_free();
    fsearch_history_ui_free();
    fsearch_shortcuts_ui_free();

    G_APPLICATION_CLASS(fsearch_application_parent_class)->shutdown(app);
}

static void
fsearch_application_finalize(GObject *object) {
    G_OBJECT_CLASS(fsearch_application_parent_class)->finalize(object);
}

static void
on_file_manager_name_appeared(GDBusConnection *connection, const gchar *name, const gchar *name_owner, gpointer user_data) {
    FsearchApplication *self = FSEARCH_APPLICATION_DEFAULT;
    g_return_if_fail(self);
    self->has_file_manager_on_bus = true;
}

static void
on_file_manager_name_vanished(GDBusConnection *connection, const gchar *name, gpointer user_data) {
    FsearchApplication *self = FSEARCH_APPLICATION_DEFAULT;
    g_return_if_fail(self);
    self->has_file_manager_on_bus = false;
}

static void
set_accel_for_action(GApplication *app, const char *action, const char *accel) {
    gtk_application_set_accels_for_action(GTK_APPLICATION(app), action, (const gchar *const[]){accel, NULL});
}

static void
on_database_scan_started(FsearchDatabase *db, gpointer user_data) {
    FsearchApplication *self = (FsearchApplication *)user_data;
    g_assert(FSEARCH_IS_APPLICATION(self));
    self->db_state = FSEARCH_DATABASE_STATE_SCANNING;
}

static void
on_database_load_started(FsearchDatabase *db, gpointer user_data) {
    FsearchApplication *self = (FsearchApplication *)user_data;
    g_assert(FSEARCH_IS_APPLICATION(self));
    self->db_state = FSEARCH_DATABASE_STATE_LOADING;
}

static void
on_database_update_finished(FsearchDatabase *db, FsearchDatabaseInfo *info, gpointer user_data) {
    FsearchApplication *self = (FsearchApplication *)user_data;
    g_assert(FSEARCH_IS_APPLICATION(self));
    self->num_files = fsearch_database_info_get_num_files(info);
    self->num_folders = fsearch_database_info_get_num_folders(info);
    self->db_state = FSEARCH_DATABASE_STATE_IDLE;
    self->has_index = self->has_index || fsearch_database_info_get_num_folders(info) > 0;
}

static void
on_database_load_finished(FsearchDatabase *db, FsearchDatabaseInfo *info, gpointer user_data) {
    FsearchApplication *self = (FsearchApplication *)user_data;
    g_assert(FSEARCH_IS_APPLICATION(self));

    on_database_update_finished(db, info, user_data);

    g_autoptr(FsearchDatabaseIncludeManager) db_includes = fsearch_database_info_get_include_manager(info);
    g_autoptr(FsearchDatabaseExcludeManager) db_excludes = fsearch_database_info_get_exclude_manager(info);

    const bool includes_changed = !fsearch_database_include_manager_equal(db_includes, self->config->includes);
    const bool excludes_changed = !fsearch_database_exclude_manager_equal(db_excludes, self->config->excludes);

    if (includes_changed || excludes_changed) {
        g_debug("[app] database config differs from config file, triggering rescan");
        fsearch_database_cancel_scan(self->db);
        g_autoptr(FsearchDatabaseWork) work = fsearch_database_work_new_scan(self->config->includes,
                                                                             self->config->excludes,
                                                                             config_get_index_flags(self->config));
        fsearch_database_queue_work(self->db, work);
    }
}

static void
fsearch_application_startup(GApplication *app) {
    g_assert(FSEARCH_IS_APPLICATION(app));
    G_APPLICATION_CLASS(fsearch_application_parent_class)->startup(app);

    FsearchApplication *self = FSEARCH_APPLICATION(app);

    config_make_dir();

    char data_dir[PATH_MAX] = "";
    fsearch_file_utils_init_data_dir_path(data_dir, sizeof(data_dir));
    fsearch_file_utils_create_dir(data_dir);

    self->config = calloc(1, sizeof(FsearchConfig));
    g_assert(self->config);
    if (!config_load(self->config)) {
        config_load_default(self->config);
    }

    // Before the database, which uses the run history
    fsearch_history_ui_init();
    fsearch_shortcuts_ui_init();

    g_autofree char *db_file_path = config_get_database_path(self->config);
    g_autoptr(GFile) db_file = g_file_new_for_path(db_file_path);
    self->db = fsearch_database_new(g_steal_pointer(&db_file),
                                    self->config->includes,
                                    self->config->excludes,
                                    config_get_index_flags(self->config));
    self->db_state = FSEARCH_DATABASE_STATE_IDLE;

    g_signal_connect_object(self->db, "load-started", G_CALLBACK(on_database_load_started), self, G_CONNECT_AFTER);
    g_signal_connect_object(self->db, "load-finished", G_CALLBACK(on_database_load_finished), self, G_CONNECT_AFTER);
    g_signal_connect_object(self->db, "scan-started", G_CALLBACK(on_database_scan_started), self, G_CONNECT_AFTER);
    g_signal_connect_object(self->db, "scan-finished", G_CALLBACK(on_database_update_finished), self, G_CONNECT_AFTER);

    g_autoptr(FsearchDatabaseWork) work_load = fsearch_database_work_new_load();
    fsearch_database_queue_work(self->db, work_load);

    self->file_manager_watch_id = g_bus_watch_name(G_BUS_TYPE_SESSION,
                                                   "org.freedesktop.FileManager1",
                                                   G_BUS_NAME_WATCHER_FLAGS_NONE,
                                                   on_file_manager_name_appeared,
                                                   on_file_manager_name_vanished,
                                                   NULL,
                                                   NULL);

    g_autoptr(GtkCssProvider) provider = gtk_css_provider_new();
    gtk_css_provider_load_from_resource(provider, "/io/github/cboxdoerfer/fsearch/ui/shared.css");
    gtk_style_context_add_provider_for_screen(gdk_screen_get_default(),
                                              GTK_STYLE_PROVIDER(provider),
                                              GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);

    g_object_set(gtk_settings_get_default(), "gtk-application-prefer-dark-theme", self->config->enable_dark_theme, NULL);
    fsearch_appearance_apply(self->config);

    if (!self->config->show_menubar) {
        fsearch_bookmarks_ui_init(NULL);
    }
    else {
        g_autoptr(GtkBuilder) menu_builder = gtk_builder_new_from_resource("/io/github/cboxdoerfer/fsearch/ui/"
                                                                           "menus.ui");
        GMenuModel *menu_model = G_MENU_MODEL(gtk_builder_get_object(menu_builder, "fsearch_main_menu"));
        fsearch_bookmarks_ui_init(G_MENU(gtk_builder_get_object(menu_builder, "fsearch_bookmarks_menu")));
        fsearch_menu_bar_init(menu_builder);
        if (self->config->windows_style) {
            fsearch_menu_remove_icons(G_MENU(menu_model));
        }
        gtk_application_set_menubar(GTK_APPLICATION(app), menu_model);
        fsearch_menu_bar_update(self->config);
    }

    if (!self->config->show_menubar) {
        // When the menubar is shown, F10 is already set to open the first menu in the menubar.
        // So we only want to override the F10 action when the menu bar is hidden.
        set_accel_for_action(app, "win.toggle_app_menu", "F10");
    }
    fsearch_shortcuts_ui_apply(GTK_APPLICATION(app), self->config->exit_on_escape);
}

static GActionEntry fsearch_app_entries[] = {
    {"new_window", action_new_window_activated, "b", NULL, NULL},
    {"about", action_about_activated, NULL, NULL, NULL},
    {"online_help", action_online_help_activated, NULL, NULL, NULL},
    {"help", action_help_activated, NULL, NULL, NULL},
    {"search_syntax_help", action_search_syntax_help_activated, NULL, NULL, NULL},
    {"regex_help", action_regex_help_activated, NULL, NULL, NULL},
    {"website", action_website_activated, NULL, NULL, NULL},
    {"donate_paypal", action_donate_paypal_activated, NULL, NULL, NULL},
    {"donate_github", action_donate_github_activated, NULL, NULL, NULL},
    {"bug_report", action_bug_report_activated, NULL, NULL, NULL},
    {"forum", action_forum_activated, NULL, NULL, NULL},
    {"update_database", action_update_database_activated, NULL, NULL, NULL},
    {"cancel_update_database", action_cancel_update_database_activated, NULL, NULL, NULL},
    {"preferences", action_preferences_activated, "u", NULL, NULL},
    {"quit", action_quit_activated, NULL, NULL, NULL}};

static void
fsearch_application_init(FsearchApplication *app) {
    g_action_map_add_action_entries(G_ACTION_MAP(app), fsearch_app_entries, G_N_ELEMENTS(fsearch_app_entries), app);
}

// NOTE: Bump whenever we want to display a new welcome dialog
// Make sure to also update the content of the welcome dialog
// The current content describes FSearch 0.3, so LSearch doesn't show it
#define FSEARCH_WELCOME_DIALOG_VERSION "0"

static int
version_compare(const char *a, const char *b) {
    g_auto(GStrv) version_a = g_strsplit(a ? a : "", ".", -1);
    g_auto(GStrv) version_b = g_strsplit(b ? b : "", ".", -1);
    const guint num_version_components_a = g_strv_length(version_a);
    const guint num_version_components_b = g_strv_length(version_b);

    for (guint i = 0; i < MAX(num_version_components_a, num_version_components_b); i++) {
        const long c_a = i < num_version_components_a ? strtol(version_a[i], NULL, 10) : 0;
        const long c_b = i < num_version_components_b ? strtol(version_b[i], NULL, 10) : 0;
        if (c_a != c_b) {
            return c_a < c_b ? -1 : 1;
        }
    }
    return 0;
}

static bool
should_show_welcome_dialog(void) {
    g_autofree gchar *state_dir = fsearch_file_utils_get_app_user_state_dir();

    // Ensure the state directory exists
    g_mkdir_with_parents(state_dir, 0700);

    g_autofree gchar *state_file = g_build_filename(state_dir, APP_DIR_NAME ".ini", NULL);

    g_autoptr(GKeyFile) key_file = g_key_file_new();
    bool should_show = false;

    // Try to load the existing INI file. If it fails, it's the first run and there's nothing new to show.
    if (g_key_file_load_from_file(key_file, state_file, G_KEY_FILE_NONE, NULL)) {
        g_autofree gchar *last_version = g_key_file_get_string(key_file, "State", "last_seen_version", NULL);

        // Only show if the user hasn't yet seen a version with this (or newer) welcome content.
        if (version_compare(last_version, FSEARCH_WELCOME_DIALOG_VERSION) < 0) {
            should_show = true;
        }
    }

    if (should_show) {
        g_key_file_set_string(key_file, "State", "last_seen_version", PACKAGE_VERSION);

        g_autoptr(GError) error = NULL;
        if (!g_key_file_save_to_file(key_file, state_file, &error)) {
            g_warning("[app] Failed to write welcome state to INI: %s", error->message);
        }
    }

    return should_show;
}

static void
fsearch_welcome_dialog_show(GtkWindow *parent) {
    g_return_if_fail(parent != NULL);

    g_autoptr(GtkBuilder) builder = gtk_builder_new_from_resource("/io/github/cboxdoerfer/fsearch/ui/"
                                                                  "fsearch_welcome_dialog.ui");

    GtkWidget *dialog = GTK_WIDGET(gtk_builder_get_object(builder, "welcome_dialog"));

    if (!dialog) {
        g_warning("[app] Failed to load the welcome dialog from the UI resource.");
        return;
    }

    gtk_window_set_transient_for(GTK_WINDOW(dialog), parent);
    gtk_window_set_modal(GTK_WINDOW(dialog), TRUE);

    g_signal_connect_swapped(dialog, "response", G_CALLBACK(gtk_widget_destroy), dialog);
    gtk_widget_show(dialog);
}

static void
fsearch_application_activate(GApplication *app) {
    g_assert(FSEARCH_IS_APPLICATION(app));

    FsearchApplication *self = FSEARCH_APPLICATION(app);

    if (!self->new_window) {
        // If there's already a window make it visible
        FsearchApplicationWindow *window = get_first_application_window(FSEARCH_APPLICATION(app));
        if (window) {
            show_app_window(self, window, self->minimized);
            return;
        }
    }

    g_action_group_activate_action(G_ACTION_GROUP(self), "new_window", g_variant_new_boolean(self->minimized));
    if (should_show_welcome_dialog()) {
        FsearchApplicationWindow *window = get_first_application_window(self);
        if (window) {
            g_debug("[app] Triggering welcome dialog for version %s", PACKAGE_VERSION);
            fsearch_welcome_dialog_show(GTK_WINDOW(window));
        }
    }
}

static gint
fsearch_application_command_line(GApplication *app, GApplicationCommandLine *cmdline) {
    FsearchApplication *self = FSEARCH_APPLICATION(app);
    g_assert(FSEARCH_IS_APPLICATION(self));
    g_assert(G_IS_APPLICATION_COMMAND_LINE(cmdline));

    GVariantDict *dict = g_application_command_line_get_options_dict(cmdline);

    if (g_variant_dict_contains(dict, "new-window")) {
        self->new_window = true;
    }

    if (g_variant_dict_contains(dict, "minimized")) {
        self->minimized = true;
    }

    if (g_variant_dict_contains(dict, "preferences")) {
        if (!get_first_application_window(self)) {
            // The dialog belongs to a window
            g_application_activate(app);
        }
        g_action_group_activate_action(G_ACTION_GROUP(self), "preferences", g_variant_new_uint32(0));
        return 0;
    }

    if (g_variant_dict_contains(dict, "update-database")) {
        g_action_group_activate_action(G_ACTION_GROUP(self), "update_database", NULL);
        return 0;
    }

    const gchar *search_term = NULL;
    if (g_variant_dict_lookup(dict, "search", "&s", &search_term)) {
        g_clear_pointer(&self->option_search_term, g_free);
        self->option_search_term = g_strdup(search_term);
    }

    g_application_activate(G_APPLICATION(self));
    self->new_window = false;
    self->minimized = false;

    // The one of the parent class only returns a failure
    return 0;
}

typedef struct {
    GMainLoop *loop;
    bool update_called_on_primary;
} FsearchApplicationDatabaseWorker;

static void
on_action_group_changed(GDBusConnection *connection,
                        const gchar *sender_name,
                        const gchar *object_path,
                        const gchar *interface_name,
                        const gchar *signal_name,
                        GVariant *parameters,
                        gpointer user_data) {
    return;
}

static void
on_name_acquired(GDBusConnection *connection, const gchar *name, gpointer user_data) {
    FsearchApplicationDatabaseWorker *worker_ctx = user_data;

    g_autofree char *fsearch_bus_name = fsearch_instance_get_bus_name(APP_ID);
    g_autofree char *fsearch_object_path = fsearch_instance_get_object_path(fsearch_bus_name);
    g_autoptr(GDBusActionGroup) dbus_group = g_dbus_action_group_get(connection, fsearch_bus_name, fsearch_object_path);

    const guint signal_id = g_dbus_connection_signal_subscribe(connection,
                                                               fsearch_bus_name,
                                                               "org.gtk.Actions",
                                                               "Changed",
                                                               fsearch_object_path,
                                                               NULL,
                                                               G_DBUS_SIGNAL_FLAGS_NONE,
                                                               on_action_group_changed,
                                                               NULL,
                                                               NULL);

    g_autoptr(GVariant) reply = g_dbus_connection_call_sync(connection,
                                                            fsearch_bus_name,
                                                            fsearch_object_path,
                                                            "org.gtk.Actions",
                                                            "DescribeAll",
                                                            NULL,
                                                            G_VARIANT_TYPE("(a{s(bgav)})"),
                                                            G_DBUS_CALL_FLAGS_NO_AUTO_START,
                                                            -1,
                                                            NULL,
                                                            NULL);
    g_dbus_connection_signal_unsubscribe(connection, signal_id);

    if (dbus_group && reply && worker_ctx) {
        g_debug("[app] trigger database update in primary instance");
        g_action_group_activate_action(G_ACTION_GROUP(dbus_group), "update_database", NULL);

        worker_ctx->update_called_on_primary = true;
    }
    if (worker_ctx) {
        g_main_loop_quit(worker_ctx->loop);
    }
}

static void
on_name_lost(GDBusConnection *connection, const gchar *name, gpointer user_data) {
    FsearchApplicationDatabaseWorker *worker_ctx = user_data;
    if (worker_ctx) {
        g_main_loop_quit(worker_ctx->loop);
    }
}

static int
database_scan_in_local_instance() {
    g_autoptr(GTimer) timer = g_timer_new();

    g_autofree FsearchConfig *config = calloc(1, sizeof(FsearchConfig));
    g_return_val_if_fail(config, EXIT_FAILURE);

    // There's no config when the app has never been started
    if (!config_load(config)) {
        config_load_default(config);
    }

    // Without this folder the index can't be saved. It's missing when the app has never been started.
    char data_dir[PATH_MAX] = "";
    fsearch_file_utils_init_data_dir_path(data_dir, sizeof(data_dir));
    fsearch_file_utils_create_dir(data_dir);

    g_autofree char *db_file_path = config_get_database_path(config);
    g_autoptr(GFile) db_file = g_file_new_for_path(db_file_path);
    // Every new index is a new file
    struct stat old_file = {};
    stat(db_file_path, &old_file);
    g_autoptr(FsearchDatabase) db = fsearch_database_new(g_steal_pointer(&db_file),
                                                         config->includes,
                                                         config->excludes,
                                                         config_get_index_flags(config));
    const FsearchResult result = fsearch_database_rescan_blocking(db);
    g_clear_object(&db); // blocks until the index is saved
    struct stat new_file = {};
    const bool is_saved = stat(db_file_path, &new_file) == 0 && new_file.st_ino != old_file.st_ino;

    g_timer_stop(timer);
    const double seconds = g_timer_elapsed(timer, NULL);

    const bool is_successful = result == FSEARCH_RESULT_SUCCESS && is_saved;
    if (is_successful) {
        g_print("[lsearch] database update finished successfully in %.2f seconds\n", seconds);
    }
    else {
        g_printerr("[lsearch] database update failed: can't write %s\n", db_file_path);
    }
    g_clear_pointer(&config, config_free);

    return is_successful ? EXIT_SUCCESS : EXIT_FAILURE;
}

static int
fsearch_application_local_database_scan() {
    // First detect if the another instance of fsearch is already registered
    // If yes, trigger update there, so the UI is aware of the update and can display its progress
    FsearchApplicationDatabaseWorker worker_ctx = {};
    worker_ctx.loop = g_main_loop_new(NULL, FALSE);
    g_autofree char *fsearch_db_worker_bus_name = fsearch_instance_get_bus_name(APP_ID "DatabaseWorker");
    const guint owner_id = g_bus_own_name(G_BUS_TYPE_SESSION,
                                          fsearch_db_worker_bus_name,
                                          G_BUS_NAME_OWNER_FLAGS_NONE,
                                          NULL,
                                          on_name_acquired,
                                          on_name_lost,
                                          &worker_ctx,
                                          NULL);
    g_main_loop_run(worker_ctx.loop);
    g_bus_unown_name(owner_id);
    g_clear_pointer(&worker_ctx.loop, g_main_loop_unref);

    if (worker_ctx.update_called_on_primary) {
        // triggered update in primary instance, we're done here
        return 0;
    }
    else {
        // no primary instance found, perform update
        return database_scan_in_local_instance();
    }
}

static gint
fsearch_application_handle_local_options(GApplication *application, GVariantDict *options) {
    if (g_variant_dict_contains(options, "update-database")) {
        return fsearch_application_local_database_scan();
    }
    if (g_variant_dict_contains(options, "version")) {
        g_autoptr(GString) version = get_application_version();
        g_print(PACKAGE_NAME " %s\n", version->str);
        return 0;
    }

    return -1;
}

static void
fsearch_application_add_option_entries(FsearchApplication *self) {
    static const GOptionEntry main_entries[] = {
        {"new-window", 0, 0, G_OPTION_ARG_NONE, NULL, N_("Open a new application window")},
        // Handled by fsearch_instance_init()
        {"instance", 0, 0, G_OPTION_ARG_STRING, NULL, N_("Use separate settings and a separate index"), N_("NAME")},
        {"minimized", 0, 0, G_OPTION_ARG_NONE, NULL, N_("Minimize the application window")},
        {"preferences", 0, 0, G_OPTION_ARG_NONE, NULL, N_("Show the application preferences")},
        {"search", 's', 0, G_OPTION_ARG_STRING, NULL, N_("Set the search pattern"), "PATTERN"},
        {"update-database", 'u', 0, G_OPTION_ARG_NONE, NULL, N_("Update the database and exit")},
        {"version", 'v', 0, G_OPTION_ARG_NONE, NULL, N_("Print version information and exit")},
        {NULL}};

    g_assert(FSEARCH_IS_APPLICATION(self));

    g_application_add_main_option_entries(G_APPLICATION(self), main_entries);
}

static gboolean
fsearch_application_dbus_register(GApplication *app, GDBusConnection *connection, const char *object_path, GError **error) {
    if (!G_APPLICATION_CLASS(fsearch_application_parent_class)->dbus_register(app, connection, object_path, error)) {
        return FALSE;
    }
    FsearchApplication *self = FSEARCH_APPLICATION(app);
    g_autoptr(GError) service_error = NULL;
    self->dbus_service = fsearch_dbus_service_new(connection, object_path, &service_error);
    if (!self->dbus_service) {
        // Nothing else depends on it
        g_warning("[app] can't offer the search to other programs: %s", service_error->message);
    }
    return TRUE;
}

static void
fsearch_application_dbus_unregister(GApplication *app, GDBusConnection *connection, const char *object_path) {
    FsearchApplication *self = FSEARCH_APPLICATION(app);
    g_clear_pointer(&self->dbus_service, fsearch_dbus_service_free);
    G_APPLICATION_CLASS(fsearch_application_parent_class)->dbus_unregister(app, connection, object_path);
}

static void
fsearch_application_win_added(GtkApplication *app, GtkWindow *win) {
    GTK_APPLICATION_CLASS(fsearch_application_parent_class)->window_added(app, win);
    fsearch_application_window_added(FSEARCH_APPLICATION_WINDOW(win), FSEARCH_APPLICATION(app));
}

static void
fsearch_application_class_init(FsearchApplicationClass *klass) {
    GObjectClass *object_class = G_OBJECT_CLASS(klass);
    GApplicationClass *g_app_class = G_APPLICATION_CLASS(klass);
    GtkApplicationClass *gtk_app_class = GTK_APPLICATION_CLASS(klass);

    object_class->finalize = fsearch_application_finalize;

    g_app_class->activate = fsearch_application_activate;
    g_app_class->startup = fsearch_application_startup;
    g_app_class->shutdown = fsearch_application_shutdown;
    g_app_class->dbus_register = fsearch_application_dbus_register;
    g_app_class->dbus_unregister = fsearch_application_dbus_unregister;
    g_app_class->command_line = fsearch_application_command_line;
    g_app_class->handle_local_options = fsearch_application_handle_local_options;

    gtk_app_class->window_added = fsearch_application_win_added;
}

// Public functions

FsearchDatabaseState
fsearch_application_get_db_state(FsearchApplication *self) {
    g_assert(FSEARCH_IS_APPLICATION(self));
    return self->db_state;
}

bool
fsearch_application_has_index(FsearchApplication *self) {
    g_assert(FSEARCH_IS_APPLICATION(self));
    return self->has_index;
}

uint32_t
fsearch_application_get_num_db_files(FsearchApplication *self) {
    g_assert(FSEARCH_IS_APPLICATION(self));
    return self->num_files;
}

uint32_t
fsearch_application_get_num_db_folders(FsearchApplication *self) {
    g_assert(FSEARCH_IS_APPLICATION(self));
    return self->num_folders;
}

uint32_t
fsearch_application_get_num_db_entries(FsearchApplication *self) {
    g_assert(FSEARCH_IS_APPLICATION(self));
    return self->num_files + self->num_folders;
}

FsearchDatabase *
fsearch_application_get_db(FsearchApplication *self) {
    g_assert(FSEARCH_IS_APPLICATION(self));
    return g_object_ref(self->db);
}

FsearchConfig *
fsearch_application_get_config(FsearchApplication *self) {
    g_assert(FSEARCH_IS_APPLICATION(self));
    return self->config;
}

gboolean
fsearch_application_has_file_manager_on_bus(FsearchApplication *self) {
    g_assert(FSEARCH_IS_APPLICATION(self));
    return self->has_file_manager_on_bus;
}

FsearchApplication *
fsearch_application_new(void) {
    g_autofree char *fsearch_bus_name = fsearch_instance_get_bus_name(APP_ID);
    FsearchApplication *self = g_object_new(FSEARCH_APPLICATION_TYPE,
                                            "application-id",
                                            fsearch_bus_name,
                                            "flags",
                                            G_APPLICATION_HANDLES_COMMAND_LINE,
                                            NULL);
    fsearch_application_add_option_entries(self);
    return self;
}