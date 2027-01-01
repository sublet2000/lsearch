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

#include "test_ui_utils.h"

#include "fsearch_list_view.h"

#include <glib/gstdio.h>
#include <locale.h>
#include <string.h>

#define DOUBLE_CLICK_TIME_MS 100

static char *home = NULL;
static char *root = NULL;
static char *opened_path = NULL;
static int test_result = 1;

// region Running the app

void
ui_iterate(void) {
    if (!g_main_context_iteration(NULL, FALSE)) {
        g_usleep(1000);
    }
}

static void
iterate_until_idle(gint64 min_ms) {
    const gint64 min_end = g_get_monotonic_time() + min_ms * 1000;
    const gint64 max_end = g_get_monotonic_time() + 2 * G_USEC_PER_SEC;
    gint64 idle_since = g_get_monotonic_time();
    while (g_get_monotonic_time() < max_end) {
        if (g_main_context_iteration(NULL, FALSE)) {
            idle_since = g_get_monotonic_time();
        }
        else {
            g_usleep(1000);
        }
        if (g_get_monotonic_time() > min_end && g_get_monotonic_time() - idle_since > 20 * 1000) {
            break;
        }
    }
}

// No window has this id, so nobody else is interested in the answer
#define BARRIER_VIEW_ID G_MAXUINT

static guint last_barrier = 0;

static void
on_item_info_ready(FsearchDatabase *db, guint view_id, guint idx, gpointer info, gpointer user_data) {
    if (view_id == BARRIER_VIEW_ID) {
        last_barrier = idx;
    }
}

// The database answers in the order of the questions, so after this one all searches from before are done
static void
wait_for_database(void) {
    static guint num_barriers = 0;
    static FsearchDatabase *connected_db = NULL;
    g_autoptr(FsearchDatabase) db = fsearch_application_get_db(FSEARCH_APPLICATION_DEFAULT);
    if (!db) {
        return;
    }
    if (db != connected_db) {
        g_signal_connect(db, "item-info-ready", G_CALLBACK(on_item_info_ready), NULL);
        connected_db = db;
    }
    ++num_barriers;
    g_autoptr(FsearchDatabaseWork) work = fsearch_database_work_new_get_item_info(BARRIER_VIEW_ID, num_barriers, 0);
    fsearch_database_queue_work(db, work);
    const gint64 end = g_get_monotonic_time() + 2 * G_USEC_PER_SEC;
    while (last_barrier != num_barriers && g_get_monotonic_time() < end) {
        ui_iterate();
    }
}

void
ui_settle(void) {
    // What was typed is only searched after a short break
    iterate_until_idle(50);
    wait_for_database();
    iterate_until_idle(0);
}

static void
get_text_of(GtkWidget *widget, GString *text) {
    if (GTK_IS_LABEL(widget)) {
        g_string_append(text, gtk_label_get_text(GTK_LABEL(widget)));
    }
    else if (GTK_IS_CONTAINER(widget)) {
        GList *children = gtk_container_get_children(GTK_CONTAINER(widget));
        for (GList *c = children; c; c = c->next) {
            get_text_of(c->data, text);
        }
        g_list_free(children);
    }
}

static void
get_all_children(GtkWidget *widget, gpointer user_data) {
    *(GList **)user_data = g_list_append(*(GList **)user_data, widget);
}

static void
dump(GtkWidget *widget, int depth) {
    if (!gtk_widget_get_visible(widget)) {
        return;
    }
    g_autoptr(GString) line = g_string_new(NULL);
    g_string_append_printf(line, "%*s%s", depth * 2, "", G_OBJECT_TYPE_NAME(widget));
    if (GTK_IS_LABEL(widget)) {
        g_string_append_printf(line, " \"%s\"", gtk_label_get_text(GTK_LABEL(widget)));
    }
    if (GTK_IS_ENTRY(widget)) {
        g_string_append_printf(line, " \"%s\"", gtk_entry_get_text(GTK_ENTRY(widget)));
    }
    if (GTK_IS_TOGGLE_BUTTON(widget)) {
        g_string_append_printf(line, " active=%d", gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(widget)));
    }
    if (GTK_IS_DIALOG(widget)) {
        g_string_append_printf(line, " title \"%s\"", gtk_window_get_title(GTK_WINDOW(widget)));
    }
    if (!gtk_widget_is_sensitive(widget)) {
        g_string_append(line, " insensitive");
    }
    g_printerr("%s\n", line->str);
    if (GTK_IS_CONTAINER(widget)) {
        g_autoptr(GList) children = NULL;
        gtk_container_forall(GTK_CONTAINER(widget), get_all_children, &children);
        for (GList *c = children; c; c = c->next) {
            dump(c->data, depth + 1);
        }
    }
}

void
ui_dump(GtkWidget *widget) {
    dump(widget, 0);
}

void
ui_print_state(void) {
    g_autoptr(GList) windows = gtk_window_list_toplevels();
    for (GList *w = windows; w; w = w->next) {
        if (gtk_widget_get_visible(w->data) && !FSEARCH_IS_APPLICATION_WINDOW(w->data)) {
            ui_dump(w->data);
        }
    }
    if (ui_window()) {
        g_autofree char *results = ui_get_results();
        g_printerr("search: \"%s\", results: %s\n",
                   gtk_entry_get_text(fsearch_application_window_get_search_entry(ui_window())),
                   results);
    }
}

// endregion
// region Files

const char *
ui_get_home(void) {
    return home;
}

const char *
ui_path(const char *relative_path) {
    if (!relative_path) {
        return root;
    }
    g_autofree char *path = g_build_filename(root, relative_path, NULL);
    return g_intern_string(path);
}

void
ui_write_file(const char *relative_path, const char *contents) {
    const char *path = ui_path(relative_path);
    g_autofree char *folder = g_path_get_dirname(path);
    g_assert_cmpint(g_mkdir_with_parents(folder, 0700), ==, 0);
    // Not g_file_set_contents(): it writes to a temporary file first
    FILE *file = g_fopen(path, "w");
    g_assert_nonnull(file);
    g_assert_cmpint(fputs(contents, file), >=, 0);
    fclose(file);
}

bool
ui_exists(const char *relative_path) {
    return g_file_test(ui_path(relative_path), G_FILE_TEST_EXISTS) || g_file_test(ui_path(relative_path), G_FILE_TEST_IS_SYMLINK);
}

static void
remove_recursively(const char *path) {
    if (g_file_test(path, G_FILE_TEST_IS_DIR) && !g_file_test(path, G_FILE_TEST_IS_SYMLINK)) {
        g_autoptr(GDir) dir = g_dir_open(path, 0, NULL);
        const char *name = NULL;
        while (dir && (name = g_dir_read_name(dir))) {
            g_autofree char *child = g_build_filename(path, name, NULL);
            remove_recursively(child);
        }
    }
    g_remove(path);
}

// endregion
// region The main window

FsearchApplicationWindow *
ui_window(void) {
    for (GList *w = gtk_application_get_windows(GTK_APPLICATION(FSEARCH_APPLICATION_DEFAULT)); w; w = w->next) {
        if (FSEARCH_IS_APPLICATION_WINDOW(w->data)) {
            return w->data;
        }
    }
    return NULL;
}

FsearchConfig *
ui_config(void) {
    return fsearch_application_get_config(FSEARCH_APPLICATION_DEFAULT);
}

// A folder from the options is shown with its whole path
static const char *
get_short_name(const char *name) {
    return strcmp(name, root) == 0 ? "ROOT" : name;
}

char *
ui_get_results(void) {
    FsearchApplicationWindow *window = ui_window();
    g_autoptr(GString) names = g_string_new(NULL);
    const uint32_t num_rows = fsearch_application_window_get_num_rows(window);
    for (uint32_t i = 0; i < num_rows; ++i) {
        FsearchDatabaseEntryInfo *info = fsearch_application_window_get_entry_info_for_row(window, i);
        if (i > 0) {
            g_string_append_c(names, '|');
        }
        g_string_append(names, info ? get_short_name(fsearch_database_entry_info_get_name(info)->str) : "?");
        g_clear_pointer(&info, fsearch_database_entry_info_unref);
    }
    return g_string_free(g_steal_pointer(&names), FALSE);
}

static void
append_name(FsearchDatabaseEntry *entry, gpointer user_data) {
    g_ptr_array_add(user_data, g_strdup(get_short_name(db_entry_get_name_raw_for_display(entry))));
}

static int
cmp_names(gconstpointer a, gconstpointer b) {
    return strcmp(*(char *const *)a, *(char *const *)b);
}

// Sorted, because the selection has no order
static char *
get_selection(void) {
    g_autoptr(GPtrArray) names = g_ptr_array_new_with_free_func(g_free);
    if (fsearch_application_window_get_num_selected(ui_window()) > 0) {
        fsearch_application_window_selection_for_each(ui_window(), append_name, names);
    }
    g_ptr_array_sort(names, cmp_names);
    g_ptr_array_add(names, NULL);
    return g_strjoinv("|", (char **)names->pdata);
}

static void
wait_for_text(char *(*get_text)(void), const char *what, const char *expected, const char *file, int line) {
    const gint64 end = g_get_monotonic_time() + UI_TIMEOUT_SECONDS * G_USEC_PER_SEC;
    g_autofree char *text = get_text();
    while (strcmp(text, expected) != 0) {
        if (g_get_monotonic_time() > end) {
            ui_print_state();
            g_error("%s:%d: wrong %s:\n    expected %s\n    got      %s", file, line, what, expected, text);
        }
        ui_iterate();
        g_free(text);
        text = get_text();
    }
}

void
ui_wait_for_results(const char *expected, const char *file, int line) {
    wait_for_text(ui_get_results, "results", expected, file, line);
}

void
ui_wait_for_selection(const char *expected, const char *file, int line) {
    wait_for_text(get_selection, "selection", expected, file, line);
}

void
ui_search(const char *term) {
    gtk_entry_set_text(fsearch_application_window_get_search_entry(ui_window()), term);
    ui_settle();
}

void
ui_select(const char *names) {
    FsearchApplicationWindow *window = ui_window();
    fsearch_application_window_unselect_all(window);
    ui_settle();
    g_auto(GStrv) results = NULL;
    {
        g_autofree char *text = ui_get_results();
        results = g_strsplit(text, "|", -1);
    }
    g_auto(GStrv) parts = g_strsplit(names, "|", -1);
    for (uint32_t i = 0; parts[i]; ++i) {
        uint32_t row = 0;
        while (results[row] && strcmp(results[row], parts[i]) != 0) {
            ++row;
        }
        if (!results[row]) {
            ui_print_state();
            g_error("there's no result \"%s\"", parts[i]);
        }
        ui_click_row(row, GDK_BUTTON_PRIMARY, 1, i == 0 ? 0 : GDK_CONTROL_MASK);
        ui_wait_until(fsearch_application_window_get_num_selected(window) == i + 1);
    }
}

static GActionGroup *
get_action_group(const char *action, const char **name) {
    if (g_str_has_prefix(action, "win.")) {
        *name = action + 4;
        return G_ACTION_GROUP(ui_window());
    }
    g_assert_true(g_str_has_prefix(action, "app."));
    *name = action + 4;
    return G_ACTION_GROUP(FSEARCH_APPLICATION_DEFAULT);
}

void
ui_activate(const char *detailed_action) {
    g_autoptr(GError) error = NULL;
    g_autofree char *action = NULL;
    g_autoptr(GVariant) parameter = NULL;
    g_action_parse_detailed_name(detailed_action, &action, &parameter, &error);
    g_assert_no_error(error);
    const char *name = NULL;
    GActionGroup *group = get_action_group(action, &name);
    if (!g_action_group_has_action(group, name)) {
        g_error("there's no action %s", action);
    }
    if (!g_action_group_get_action_enabled(group, name)) {
        g_error("the action %s is disabled", action);
    }
    g_action_group_activate_action(group, name, parameter);
    ui_settle();
}

bool
ui_is_enabled(const char *action) {
    const char *name = NULL;
    GActionGroup *group = get_action_group(action, &name);
    g_assert_true(g_action_group_has_action(group, name));
    return g_action_group_get_action_enabled(group, name);
}

// endregion
// region Keyboard and mouse

// Popups and tooltips, which the mouse pointer can open by chance, don't count
static bool
is_dialog(GtkWidget *widget) {
    return gtk_widget_get_visible(widget) && !FSEARCH_IS_APPLICATION_WINDOW(widget)
        && gtk_window_get_window_type(GTK_WINDOW(widget)) == GTK_WINDOW_TOPLEVEL;
}

static GtkWidget *
find_dialog(void) {
    g_autoptr(GList) windows = gtk_window_list_toplevels();
    GtkWidget *res = NULL;
    for (GList *w = windows; w; w = w->next) {
        GtkWidget *widget = w->data;
        if (!is_dialog(widget)) {
            continue;
        }
        // The one which doesn't have another one on top of it
        bool has_child = false;
        for (GList *o = windows; o; o = o->next) {
            has_child |= is_dialog(o->data) && gtk_window_get_transient_for(o->data) == GTK_WINDOW(widget);
        }
        if (!has_child) {
            res = widget;
        }
    }
    return res;
}

GtkWidget *
ui_dialog(void) {
    ui_wait_until(find_dialog() != NULL);
    ui_settle();
    return find_dialog();
}

uint32_t
ui_get_num_dialogs(void) {
    g_autoptr(GList) windows = gtk_window_list_toplevels();
    uint32_t num = 0;
    for (GList *w = windows; w; w = w->next) {
        num += is_dialog(w->data);
    }
    return num;
}

void
ui_respond(GtkWidget *dialog, int response) {
    g_assert_true(GTK_IS_DIALOG(dialog));
    gtk_dialog_response(GTK_DIALOG(dialog), response);
    ui_settle();
}

static void
send_key(GtkWidget *window, guint keyval, GdkModifierType state, GdkEventType type) {
    GdkDisplay *display = gtk_widget_get_display(window);
    GdkEvent *event = gdk_event_new(type);
    event->key.window = g_object_ref(gtk_widget_get_window(window));
    event->key.send_event = TRUE;
    event->key.time = GDK_CURRENT_TIME;
    event->key.state = state;
    event->key.keyval = keyval;
    g_autofree GdkKeymapKey *keys = NULL;
    gint num_keys = 0;
    if (gdk_keymap_get_entries_for_keyval(gdk_keymap_get_for_display(display), keyval, &keys, &num_keys)) {
        event->key.hardware_keycode = keys[0].keycode;
        event->key.group = keys[0].group;
    }
    gdk_event_set_device(event, gdk_seat_get_keyboard(gdk_display_get_default_seat(display)));
    gtk_main_do_event(event);
    gdk_event_free(event);
}

static void
press_key(guint keyval, GdkModifierType state) {
    GtkWidget *dialog = find_dialog();
    GtkWidget *window = dialog ? dialog : GTK_WIDGET(ui_window());
    gtk_widget_realize(window);
    g_object_ref(window);
    send_key(window, keyval, state, GDK_KEY_PRESS);
    if (gtk_widget_get_realized(window)) {
        send_key(window, keyval, state, GDK_KEY_RELEASE);
    }
    g_object_unref(window);
    ui_settle();
}

void
ui_press(const char *accel) {
    guint keyval = 0;
    GdkModifierType state = 0;
    gtk_accelerator_parse(accel, &keyval, &state);
    if (keyval == 0) {
        g_error("unknown key %s", accel);
    }
    press_key(keyval, state);
}

void
ui_type(const char *text) {
    for (const char *t = text; *t; t = g_utf8_next_char(t)) {
        press_key(gdk_unicode_to_keyval(g_utf8_get_char(t)), 0);
    }
}

// Like the X server: the event belongs to the innermost window at this position
static GdkWindow *
find_gdk_window(GdkWindow *window, double *x, double *y) {
    g_autoptr(GList) children = gdk_window_get_children(window);
    for (GList *c = children; c; c = c->next) {
        GdkWindow *child = c->data;
        if (!gdk_window_is_visible(child) || gdk_window_get_window_type(child) == GDK_WINDOW_TEMP) {
            continue;
        }
        double child_x = 0;
        double child_y = 0;
        gdk_window_coords_from_parent(child, *x, *y, &child_x, &child_y);
        if (child_x >= 0 && child_y >= 0 && child_x < gdk_window_get_width(child) && child_y < gdk_window_get_height(child)) {
            *x = child_x;
            *y = child_y;
            return find_gdk_window(child, x, y);
        }
    }
    return window;
}

static GdkEvent *
new_pointer_event(GtkWidget *widget, double x, double y, GdkEventType type) {
    GtkWidget *toplevel = gtk_widget_get_toplevel(widget);
    gint window_x = 0;
    gint window_y = 0;
    g_assert_true(gtk_widget_translate_coordinates(widget, toplevel, (gint)x, (gint)y, &window_x, &window_y));
    double event_x = window_x;
    double event_y = window_y;
    gint origin_x = 0;
    gint origin_y = 0;
    gdk_window_get_origin(gtk_widget_get_window(toplevel), &origin_x, &origin_y);
    GdkWindow *window = find_gdk_window(gtk_widget_get_window(toplevel), &event_x, &event_y);

    GdkEvent *event = gdk_event_new(type);
    event->any.window = g_object_ref(window);
    event->any.send_event = TRUE;
    gdk_event_set_device(event, gdk_seat_get_pointer(gdk_display_get_default_seat(gtk_widget_get_display(widget))));
    if (type == GDK_MOTION_NOTIFY) {
        event->motion.time = g_get_monotonic_time() / 1000;
        event->motion.x = event_x;
        event->motion.y = event_y;
        event->motion.x_root = origin_x + window_x;
        event->motion.y_root = origin_y + window_y;
    }
    else {
        event->button.time = g_get_monotonic_time() / 1000;
        event->button.x = event_x;
        event->button.y = event_y;
        event->button.x_root = origin_x + window_x;
        event->button.y_root = origin_y + window_y;
    }
    return event;
}

static void
send_pointer_event(GtkWidget *widget, double x, double y, GdkEventType type, guint button, GdkModifierType state) {
    if (!gtk_widget_get_mapped(widget)) {
        return;
    }
    GdkEvent *event = new_pointer_event(widget, x, y, type);
    if (type == GDK_MOTION_NOTIFY) {
        event->motion.state = state;
    }
    else {
        event->button.button = button;
        event->button.state = state;
    }
    gtk_main_do_event(event);
    gdk_event_free(event);
}

void
ui_click_at(GtkWidget *widget, double x, double y, guint button, guint num_clicks, GdkModifierType state) {
    // Otherwise GTK would take them for more clicks of the last double click
    static gint64 last_click_time = 0;
    while (g_get_monotonic_time() < last_click_time + (DOUBLE_CLICK_TIME_MS + 20) * G_TIME_SPAN_MILLISECOND) {
        ui_iterate();
    }
    g_object_ref(widget);
    const GdkModifierType button_mask = GDK_BUTTON1_MASK << (button - 1);
    for (guint i = 0; i < num_clicks; ++i) {
        send_pointer_event(widget, x, y, GDK_BUTTON_PRESS, button, state);
        send_pointer_event(widget, x, y, GDK_BUTTON_RELEASE, button, state | button_mask);
    }
    g_object_unref(widget);
    last_click_time = g_get_monotonic_time();
    ui_settle();
}

void
ui_drag(GtkWidget *widget, double x1, double y1, double x2, double y2) {
    send_pointer_event(widget, x1, y1, GDK_BUTTON_PRESS, GDK_BUTTON_PRIMARY, 0);
    for (int i = 1; i <= 10; ++i) {
        const double x = x1 + (x2 - x1) * i / 10;
        const double y = y1 + (y2 - y1) * i / 10;
        send_pointer_event(widget, x, y, GDK_MOTION_NOTIFY, 0, GDK_BUTTON1_MASK);
        ui_settle();
    }
    send_pointer_event(widget, x2, y2, GDK_BUTTON_RELEASE, GDK_BUTTON_PRIMARY, GDK_BUTTON1_MASK);
    ui_settle();
}

void
ui_get_row_position(uint32_t row, double *x, double *y) {
    FsearchListView *view = fsearch_application_window_get_listview(ui_window());
    FsearchListViewColumn *column = view ? fsearch_list_view_get_columns(view)->data : NULL;
    g_assert_nonnull(column);
    const int num_rows = (int)fsearch_list_view_get_num_rows(view);
    g_assert_cmpint(row, <, num_rows);
    int width = 0;
    int height = 0;
    fsearch_list_view_get_full_size(view, &width, &height);
    const int header_height = gtk_widget_get_allocated_height(column->button);
    const int row_height = (height - header_height) / num_rows;
    // The name starts behind the icon
    *x = 30;
    *y = header_height + row_height * (row + 0.5);
}

void
ui_click_row(uint32_t row, guint button, guint num_clicks, GdkModifierType state) {
    double x = 0;
    double y = 0;
    ui_get_row_position(row, &x, &y);
    GtkWidget *view = GTK_WIDGET(fsearch_application_window_get_listview(ui_window()));
    ui_click_at(view, x, y, button, num_clicks, state);
}

// endregion
// region Widgets

static GtkWidget *
find_widget(GtkWidget *widget, GType type, const char *text, uint32_t *idx) {
    if (!gtk_widget_get_visible(widget)) {
        return NULL;
    }
    if (type != G_TYPE_INVALID && g_type_is_a(G_OBJECT_TYPE(widget), type) && (*idx)-- == 0) {
        return widget;
    }
    if (text && (GTK_IS_BUTTON(widget) || GTK_IS_MENU_ITEM(widget) || GTK_IS_LABEL(widget))) {
        g_autoptr(GString) widget_text = g_string_new(NULL);
        get_text_of(widget, widget_text);
        if (strcmp(widget_text->str, text) == 0) {
            return widget;
        }
    }
    if (GTK_IS_CONTAINER(widget)) {
        g_autoptr(GList) children = NULL;
        gtk_container_forall(GTK_CONTAINER(widget), get_all_children, &children);
        for (GList *c = children; c; c = c->next) {
            GtkWidget *res = find_widget(c->data, type, text, idx);
            if (res) {
                return res;
            }
        }
    }
    return NULL;
}

GtkWidget *
ui_find(GtkWidget *parent, GType type, uint32_t idx) {
    return find_widget(parent, type, NULL, &idx);
}

GtkWidget *
ui_find_text(GtkWidget *parent, const char *text) {
    GtkWidget *res = find_widget(parent, G_TYPE_INVALID, text, NULL);
    if (!res) {
        ui_dump(parent);
        g_error("there's no \"%s\"", text);
    }
    return res;
}

void
ui_wait_for_text(GtkWidget *parent, const char *text) {
    ui_wait_until(find_widget(parent, G_TYPE_INVALID, text, NULL) != NULL);
}

void
ui_click_text(GtkWidget *parent, const char *text) {
    GtkWidget *widget = ui_find_text(parent, text);
    if (!gtk_widget_is_sensitive(widget)) {
        ui_dump(parent);
        g_error("\"%s\" is insensitive", text);
    }
    if (GTK_IS_MENU_ITEM(widget)) {
        gtk_menu_item_activate(GTK_MENU_ITEM(widget));
    }
    else if (GTK_IS_BUTTON(widget)) {
        gtk_button_clicked(GTK_BUTTON(widget));
    }
    else {
        g_error("\"%s\" can't be clicked", text);
    }
    ui_settle();
}

static int
cmp_position(gconstpointer a, gconstpointer b, gpointer parent) {
    int ax = 0, ay = 0, bx = 0, by = 0;
    gtk_widget_translate_coordinates((GtkWidget *)a, parent, 0, 0, &ax, &ay);
    gtk_widget_translate_coordinates((GtkWidget *)b, parent, 0, 0, &bx, &by);
    return ax - bx;
}

static void
collect_inputs(GtkWidget *widget, gpointer user_data) {
    if (!gtk_widget_get_visible(widget)) {
        return;
    }
    if (GTK_IS_ENTRY(widget) || GTK_IS_COMBO_BOX(widget) || GTK_IS_TEXT_VIEW(widget) || GTK_IS_FONT_BUTTON(widget)) {
        *(GList **)user_data = g_list_append(*(GList **)user_data, widget);
    }
    else if (GTK_IS_CONTAINER(widget)) {
        gtk_container_forall(GTK_CONTAINER(widget), collect_inputs, user_data);
    }
}

GtkWidget *
ui_find_labeled(GtkWidget *parent, const char *text, uint32_t idx) {
    GtkWidget *label = ui_find_text(parent, text);
    // Everything in the same row
    GtkWidget *row = gtk_widget_get_parent(label);
    g_autoptr(GList) inputs = NULL;
    if (GTK_IS_GRID(row)) {
        int top = 0;
        gtk_container_child_get(GTK_CONTAINER(row), label, "top-attach", &top, NULL);
        g_autoptr(GList) children = gtk_container_get_children(GTK_CONTAINER(row));
        for (GList *c = children; c; c = c->next) {
            int child_top = 0;
            gtk_container_child_get(GTK_CONTAINER(row), c->data, "top-attach", &child_top, NULL);
            if (child_top == top) {
                collect_inputs(c->data, &inputs);
            }
        }
    }
    else {
        collect_inputs(row, &inputs);
    }
    inputs = g_list_sort_with_data(inputs, cmp_position, parent);
    GtkWidget *res = g_list_nth_data(inputs, idx);
    if (!res) {
        ui_dump(parent);
        g_error("nothing belongs to \"%s\"", text);
    }
    return res;
}

static void
find_tooltip(GtkWidget *widget, gpointer user_data) {
    gpointer *data = user_data;
    g_autofree char *tooltip = gtk_widget_get_visible(widget) ? gtk_widget_get_tooltip_text(widget) : NULL;
    if (!data[1] && GTK_IS_BUTTON(widget) && tooltip && g_str_has_prefix(tooltip, data[0])) {
        data[1] = widget;
    }
    else if (gtk_widget_get_visible(widget) && GTK_IS_CONTAINER(widget)) {
        gtk_container_forall(GTK_CONTAINER(widget), find_tooltip, user_data);
    }
}

GtkWidget *
ui_find_tooltip(GtkWidget *parent, const char *tooltip) {
    gpointer data[2] = {(gpointer)tooltip, NULL};
    find_tooltip(parent, data);
    if (!data[1]) {
        g_error("there's no button for \"%s\"", tooltip);
    }
    return data[1];
}

void
ui_fill(GtkWidget *parent, const char *label, uint32_t idx, const char *text) {
    GtkWidget *entry = ui_find_labeled(parent, label, idx);
    g_assert_true(GTK_IS_ENTRY(entry));
    gtk_entry_set_text(GTK_ENTRY(entry), text);
    ui_settle();
}

char *
ui_get_list(GtkWidget *parent, uint32_t idx, int column) {
    GtkWidget *view = ui_find(parent, GTK_TYPE_TREE_VIEW, idx);
    g_assert_nonnull(view);
    GtkTreeModel *model = gtk_tree_view_get_model(GTK_TREE_VIEW(view));
    g_autoptr(GString) text = g_string_new(NULL);
    GtkTreeIter iter;
    for (gboolean valid = model && gtk_tree_model_get_iter_first(model, &iter); valid;
         valid = gtk_tree_model_iter_next(model, &iter)) {
        g_auto(GValue) value = G_VALUE_INIT;
        gtk_tree_model_get_value(model, &iter, column, &value);
        g_assert_true(G_VALUE_HOLDS_STRING(&value));
        g_string_append_printf(text, "%s%s", text->len ? "|" : "", g_value_get_string(&value) ? g_value_get_string(&value) : "");
    }
    return g_string_free(g_steal_pointer(&text), FALSE);
}

void
ui_select_list_row(GtkWidget *parent, uint32_t idx, int row) {
    GtkWidget *view = ui_find(parent, GTK_TYPE_TREE_VIEW, idx);
    g_assert_nonnull(view);
    g_autoptr(GtkTreePath) path = gtk_tree_path_new_from_indices(row, -1);
    gtk_tree_view_set_cursor(GTK_TREE_VIEW(view), path, NULL, FALSE);
    ui_settle();
}

static bool
is_chosen(GtkFileChooser *chooser, const char *path) {
    ui_settle();
    g_autofree char *chosen = gtk_file_chooser_get_filename(chooser);
    return g_strcmp0(chosen, path) == 0;
}

void
ui_choose_file(const char *path) {
    GtkWidget *dialog = ui_dialog();
    g_assert_true(GTK_IS_FILE_CHOOSER(dialog));
    if (gtk_file_chooser_get_action(GTK_FILE_CHOOSER(dialog)) == GTK_FILE_CHOOSER_ACTION_SAVE) {
        g_autofree char *folder = g_path_get_dirname(path);
        g_autofree char *name = g_path_get_basename(path);
        gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(dialog), folder);
        gtk_file_chooser_set_current_name(GTK_FILE_CHOOSER(dialog), name);
    }
    else {
        gtk_file_chooser_set_filename(GTK_FILE_CHOOSER(dialog), path);
    }
    // It reads the folder in the background
    ui_wait_until(is_chosen(GTK_FILE_CHOOSER(dialog), path));
    gtk_dialog_response(GTK_DIALOG(dialog), GTK_RESPONSE_ACCEPT);
    ui_settle();
}

char *
ui_get_text(GtkWidget *widget) {
    g_autoptr(GString) text = g_string_new(NULL);
    get_text_of(widget, text);
    return g_string_free(g_steal_pointer(&text), FALSE);
}

// endregion
// region Other programs

char *
ui_get_clipboard(const char *target) {
    GtkClipboard *clipboard = gtk_clipboard_get(GDK_SELECTION_CLIPBOARD);
    GtkSelectionData *data = gtk_clipboard_wait_for_contents(clipboard, gdk_atom_intern(target, FALSE));
    if (!data) {
        return NULL;
    }
    char *text = g_strndup((const char *)gtk_selection_data_get_data(data), gtk_selection_data_get_length(data));
    gtk_selection_data_free(data);
    return text;
}

static char *
remove_test_folder(const char *text) {
    g_autoptr(GString) res = g_string_new(text);
    g_string_replace(res, root, "ROOT", 0);
    g_string_replace(res, home, "HOME", 0);
    return g_string_free(g_steal_pointer(&res), FALSE);
}

char *
ui_get_opened(void) {
    ui_wait_until(g_file_test(opened_path, G_FILE_TEST_EXISTS));
    ui_settle();
    g_autofree char *text = NULL;
    g_assert_true(g_file_get_contents(opened_path, &text, NULL, NULL));
    g_remove(opened_path);
    return remove_test_folder(text);
}

// The app waits for the answer, so it has to come from another thread
static GMainLoop *file_manager_loop = NULL;
static GThread *file_manager_thread = NULL;
static gint file_manager_runs = 0;

static void
on_file_manager_call(GDBusConnection *connection,
                     const char *sender,
                     const char *path,
                     const char *interface,
                     const char *method,
                     GVariant *parameters,
                     GDBusMethodInvocation *invocation,
                     gpointer user_data) {
    g_auto(GStrv) uris = NULL;
    g_variant_get(parameters, "(^ass)", &uris, NULL);
    g_autofree char *all_uris = g_strjoinv(" ", uris);
    g_autofree char *line = g_strdup_printf("%s %s\n", method, all_uris);
    g_file_set_contents(opened_path, line, -1, NULL);
    g_dbus_method_invocation_return_value(invocation, NULL);
}

static void
on_file_manager_name_acquired(GDBusConnection *connection, const char *name, gpointer user_data) {
    g_atomic_int_set(&file_manager_runs, 1);
}

static gpointer
run_file_manager(gpointer user_data) {
    GMainContext *context = g_main_loop_get_context(file_manager_loop);
    g_main_context_push_thread_default(context);
    g_autofree char *address = g_dbus_address_get_for_bus_sync(G_BUS_TYPE_SESSION, NULL, NULL);
    g_autoptr(GDBusConnection) connection =
        g_dbus_connection_new_for_address_sync(address,
                                               G_DBUS_CONNECTION_FLAGS_AUTHENTICATION_CLIENT
                                                   | G_DBUS_CONNECTION_FLAGS_MESSAGE_BUS_CONNECTION,
                                               NULL,
                                               NULL,
                                               NULL);
    g_assert_nonnull(connection);
    g_autoptr(GDBusNodeInfo) node =
        g_dbus_node_info_new_for_xml("<node><interface name='org.freedesktop.FileManager1'>"
                                     "<method name='ShowItems'><arg type='as' direction='in'/><arg type='s' direction='in'/></method>"
                                     "<method name='ShowItemProperties'><arg type='as' direction='in'/><arg type='s' direction='in'/></method>"
                                     "</interface></node>",
                                     NULL);
    const GDBusInterfaceVTable vtable = {.method_call = on_file_manager_call};
    const guint object_id = g_dbus_connection_register_object(connection,
                                                              "/org/freedesktop/FileManager1",
                                                              node->interfaces[0],
                                                              &vtable,
                                                              NULL,
                                                              NULL,
                                                              NULL);
    const guint name_id = g_bus_own_name_on_connection(connection,
                                                       "org.freedesktop.FileManager1",
                                                       G_BUS_NAME_OWNER_FLAGS_NONE,
                                                       on_file_manager_name_acquired,
                                                       NULL,
                                                       NULL,
                                                       NULL);
    g_main_loop_run(file_manager_loop);
    g_bus_unown_name(name_id);
    g_dbus_connection_unregister_object(connection, object_id);
    g_dbus_connection_close_sync(connection, NULL, NULL);
    g_main_context_pop_thread_default(context);
    return NULL;
}

void
ui_start_file_manager(void) {
    g_autoptr(GMainContext) context = g_main_context_new();
    file_manager_loop = g_main_loop_new(context, FALSE);
    file_manager_thread = g_thread_new("file-manager", run_file_manager, NULL);
    ui_wait_until(g_atomic_int_get(&file_manager_runs)
                  && fsearch_application_has_file_manager_on_bus(FSEARCH_APPLICATION_DEFAULT));
}

void
ui_stop_file_manager(void) {
    g_main_loop_quit(file_manager_loop);
    g_thread_join(g_steal_pointer(&file_manager_thread));
    g_clear_pointer(&file_manager_loop, g_main_loop_unref);
    g_atomic_int_set(&file_manager_runs, 0);
    ui_wait_until(!fsearch_application_has_file_manager_on_bus(FSEARCH_APPLICATION_DEFAULT));
}

static void
write_home_file(const char *relative_path, const char *contents, int mode) {
    g_autofree char *path = g_build_filename(home, relative_path, NULL);
    g_autofree char *folder = g_path_get_dirname(path);
    g_assert_cmpint(g_mkdir_with_parents(folder, 0700), ==, 0);
    g_assert_true(g_file_set_contents(path, contents, -1, NULL));
    g_assert_cmpint(g_chmod(path, mode), ==, 0);
}

static void
create_home(void) {
    home = g_dir_make_tmp("lsearch-test-ui-XXXXXX", NULL);
    g_assert_nonnull(home);
    root = g_build_filename(home, "files", NULL);
    opened_path = g_build_filename(home, "opened", NULL);

    const char *const folders[][2] = {
        {"HOME", ""},
        {"XDG_CONFIG_HOME", "config"},
        {"XDG_DATA_HOME", "data"},
        {"XDG_STATE_HOME", "state"},
        {"XDG_CACHE_HOME", "cache"},
    };
    for (uint32_t i = 0; i < G_N_ELEMENTS(folders); ++i) {
        g_autofree char *path = g_build_filename(home, folders[i][1], NULL);
        g_setenv(folders[i][0], path, TRUE);
    }
    g_setenv("GDK_BACKEND", "x11", TRUE);
    g_setenv("GSETTINGS_BACKEND", "memory", TRUE);
    g_setenv("GIO_USE_VFS", "local", TRUE);
    g_setenv("NO_AT_BRIDGE", "1", TRUE);

    // Everything is opened with this program. Writes the whole line in one go, and the file appears complete.
    g_autofree char *script = g_strdup_printf("#!/bin/sh\n"
                                              "line=\"$*\"\n"
                                              "printf '%%s\\n' \"$line\" >>'%s/opened.tmp'\n"
                                              "cat '%s/opened.tmp' >'%s/opened.new'\n"
                                              "rm '%s/opened.tmp'\n"
                                              "mv '%s/opened.new' '%s/opened'\n",
                                              home,
                                              home,
                                              home,
                                              home,
                                              home,
                                              home);
    write_home_file("opener", script, 0700);
    const char *names[] = {"viewer", "editor", "browser"};
    for (uint32_t i = 0; i < G_N_ELEMENTS(names); ++i) {
        g_autofree char *desktop = g_strdup_printf("[Desktop Entry]\nType=Application\nName=Test %s\n"
                                                   "Exec=%s/opener %s %%U\nMimeType=text/plain;%s\n",
                                                   names[i],
                                                   home,
                                                   names[i],
                                                   i == 2 ? "x-scheme-handler/https;x-scheme-handler/help;" : "");
        g_autofree char *path = g_strdup_printf("data/applications/test-%s.desktop", names[i]);
        write_home_file(path, desktop, 0600);
    }
    // Its folder is missing. GLib doesn't report when the program itself can't be run.
    g_autofree char *broken = g_strdup_printf("[Desktop Entry]\nType=Application\nName=Test broken\n"
                                              "Path=/does/not/exist\nExec=%s/opener broken %%U\n",
                                              home);
    write_home_file("data/applications/test-broken.desktop", broken, 0600);
    write_home_file("config/mimeapps.list",
                    "[Default Applications]\n"
                    "text/plain=test-viewer.desktop\n"
                    "application/x-zerosize=test-viewer.desktop\n"
                    "inode/directory=test-viewer.desktop\n"
                    "x-scheme-handler/https=test-browser.desktop\n"
                    "x-scheme-handler/help=test-browser.desktop\n"
                    "[Added Associations]\n"
                    "text/plain=test-viewer.desktop;test-editor.desktop;\n",
                    0600);
    g_autofree char *config = g_strdup_printf("[Interface]\nshow_filter=true\nstyle_version=1\n"
                                              "[Database]\n"
                                              "folder_1_active=true\nfolder_1_path=%s\nfolder_1_monitor=true\n",
                                              root);
    write_home_file("config/lsearch/lsearch.conf", config, 0600);
}

static void
create_files(void) {
    ui_write_file("docs/a.txt", "a");
    ui_write_file("docs/b.txt", "bb");
    ui_write_file("docs/c.txt", "cccc");
    ui_write_file("docs/Summer 2024.txt", "holidays");
    ui_write_file("music/song.ogg", "not really");
    ui_write_file("docs/deep/zebra.md", "stripes and stripes and stripes");
}

// endregion

void
ui_reset(void) {
    while (find_dialog()) {
        GtkWidget *dialog = find_dialog();
        gtk_widget_destroy(dialog);
        ui_settle();
    }
    while (g_list_length(gtk_application_get_windows(GTK_APPLICATION(FSEARCH_APPLICATION_DEFAULT))) > 1) {
        gtk_widget_destroy(GTK_WIDGET(ui_window()));
        ui_settle();
    }
    FsearchApplicationWindow *window = ui_window();
    const FsearchBookmark search = {.name = "", .query = "file:", .filter = "", .has_flags = true, .flags = QUERY_FLAG_IGNORE_ACCENTS, .sort_by = "name"};
    fsearch_application_window_set_search(window, &search);
    fsearch_application_window_set_active_filter(window, 0);
    fsearch_application_window_unselect_all(window);
    ui_settle();
}

static gboolean
run_tests(gpointer user_data) {
    test_result = g_test_run();
    g_application_quit(G_APPLICATION(FSEARCH_APPLICATION_DEFAULT));
    return G_SOURCE_REMOVE;
}

static void
on_activate(GApplication *app, gpointer user_data) {
    static bool is_running = false;
    if (!is_running) {
        is_running = true;
        g_idle_add(run_tests, NULL);
    }
}

int
ui_run(int argc, char *argv[]) {
    create_home();
    create_files();
    setlocale(LC_ALL, "C.UTF-8");
    gtk_test_init(&argc, &argv, NULL);
    g_object_set(gtk_settings_get_default(), "gtk-double-click-time", DOUBLE_CLICK_TIME_MS, NULL);
    // GTK itself has warnings about the desktop
    g_log_set_always_fatal(G_LOG_FATAL_MASK | G_LOG_LEVEL_CRITICAL);
    g_set_application_name("LSearch");
    g_set_prgname("io.github.sublet2000.LSearch");

    FsearchApplication *app = fsearch_application_new();
    g_signal_connect_after(app, "activate", G_CALLBACK(on_activate), NULL);
    char *arguments[] = {"lsearch", NULL};
    const int status = g_application_run(G_APPLICATION(app), 1, arguments);
    g_assert_cmpint(status, ==, 0);
    g_object_unref(app);
    remove_recursively(home);
    return test_result;
}
