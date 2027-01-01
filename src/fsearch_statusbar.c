#define G_LOG_DOMAIN "fsearch-window"

#include "fsearch_statusbar.h"
#include "fsearch.h"
#include "fsearch_database_info.h"

#include <glib/gi18n.h>

struct _FsearchStatusbar {
    GtkRevealer parent_instance;

    GtkWidget *statusbar_database_stack;
    GtkWidget *statusbar_database_status_box;
    GtkWidget *statusbar_database_status_label;
    GtkWidget *statusbar_database_updating_box;
    GtkWidget *statusbar_database_updating_label;
    GtkWidget *statusbar_database_updating_spinner;
    GtkWidget *statusbar_match_case_revealer;
    GtkWidget *statusbar_match_diacritics_revealer;
    GtkWidget *statusbar_whole_word_revealer;
    GtkWidget *statusbar_partial_results_revealer;
    GtkWidget *statusbar_scan_label;
    GtkWidget *statusbar_scan_status_label;
    GtkWidget *statusbar_search_stack;
    GtkWidget *statusbar_search_status_box;
    GtkWidget *statusbar_search_task_box;
    GtkWidget *statusbar_search_task_spinner;
    GtkWidget *statusbar_search_task_label;
    GtkWidget *statusbar_search_filter_revealer;
    GtkWidget *statusbar_search_in_path_revealer;
    GtkWidget *statusbar_search_filter_label;
    GtkWidget *statusbar_search_label;
    GtkWidget *statusbar_search_mode_revealer;
    GtkWidget *statusbar_selection_num_files_label;
    GtkWidget *statusbar_selection_size_label;
    GtkWidget *statusbar_search_size_label;
    GtkWidget *statusbar_selection_num_folders_label;
    GtkWidget *statusbar_selection_revealer;
    GtkWidget *statusbar_smart_case_revealer;
    GtkWidget *statusbar_smart_path_revealer;

    GtkWidget *statusbar;
    GtkWidget *statusbar_search_icon;
    GtkWidget *statusbar_database_box;
    GtkWidget *statusbar_scan_status_box;

    // Only used by the Windows style, which shows text instead of icons
    GtkWidget *text_label;
    GtkWidget *size_box;
    GtkWidget *size_label;
    bool windows_style;
    bool show_result_count;
    bool is_database_busy;
    uint32_t num_selected;
    char *selected_item_text;
    // See fsearch_statusbar_set_jump_text()
    char *jump_text;
    char *results_size;
    char *selection_size;

    guint statusbar_timeout_id;

    uint32_t num_results;
    // See fsearch_statusbar_set_search_progress()
    uint32_t num_files_read;
    uint32_t num_files_to_read;
};

G_DEFINE_TYPE(FsearchStatusbar, fsearch_statusbar, GTK_TYPE_REVEALER)

static void
update_style(FsearchStatusbar *sb) {
    const bool windows_style = sb->windows_style;
    gtk_widget_set_visible(sb->statusbar_search_icon, !windows_style);
    gtk_widget_set_visible(sb->statusbar_search_label, !windows_style);
    gtk_widget_set_visible(sb->statusbar_search_size_label, !windows_style && sb->results_size);
    gtk_widget_set_visible(sb->statusbar_selection_revealer, !windows_style);
    // The number of indexed files is only of interest while it changes
    gtk_widget_set_visible(sb->statusbar_database_box, !windows_style || sb->is_database_busy);
    gtk_widget_set_visible(sb->statusbar_scan_status_box, !windows_style || sb->is_database_busy);
    gtk_widget_set_visible(sb->text_label, windows_style);

    const char *size = sb->num_selected > 0 ? sb->selection_size : sb->results_size;
    gtk_label_set_text(GTK_LABEL(sb->size_label), size ? size : "");
    gtk_widget_set_visible(sb->size_box, windows_style && size);

    if (!windows_style) {
        return;
    }
    g_autofree char *text = NULL;
    if (sb->jump_text) {
        // Translators: %s is the beginning of the name that was typed while the results had the focus
        text = g_strdup_printf(_("Jump to: %s"), sb->jump_text);
    }
    else if (sb->num_selected == 1 && sb->selected_item_text) {
        text = g_strdup(sb->selected_item_text);
    }
    else if (sb->num_selected > 0 && sb->show_result_count) {
        text = g_strdup_printf(ngettext("%'u of %'u item selected", "%'u of %'u items selected", sb->num_results),
                               sb->num_selected,
                               sb->num_results);
    }
    else if (sb->num_selected > 0) {
        text = g_strdup_printf(ngettext("%'u item selected", "%'u items selected", sb->num_selected), sb->num_selected);
    }
    else {
        text = g_strdup_printf(ngettext("%'u item", "%'u items", sb->num_results), sb->num_results);
    }
    gtk_label_set_text(GTK_LABEL(sb->text_label), text);
}

void
fsearch_statusbar_set_windows_style(FsearchStatusbar *sb, gboolean windows_style) {
    sb->windows_style = windows_style;
    update_style(sb);
}

void
fsearch_statusbar_set_show_result_count(FsearchStatusbar *sb, gboolean show) {
    sb->show_result_count = show;
    update_style(sb);
}

void
fsearch_statusbar_set_selected_item_text(FsearchStatusbar *sb, const char *text) {
    g_free(sb->selected_item_text);
    sb->selected_item_text = g_strdup(text);
    update_style(sb);
}

void
fsearch_statusbar_set_jump_text(FsearchStatusbar *sb, const char *text) {
    g_free(sb->jump_text);
    sb->jump_text = g_strdup(text);
    update_style(sb);
}

static void
statusbar_remove_status_update_timeout(FsearchStatusbar *sb) {
    if (sb->statusbar_timeout_id) {
        g_source_remove(sb->statusbar_timeout_id);
        sb->statusbar_timeout_id = 0;
    }
}

static void
set_task_status(FsearchStatusbar *sb, const char *label);

void
fsearch_statusbar_set_num_search_results(FsearchStatusbar *sb, uint32_t num_results) {
    statusbar_remove_status_update_timeout(sb);
    sb->num_results = num_results;
    if (sb->num_files_to_read > 0) {
        g_autofree char *items = g_strdup_printf(num_results == 1 ? _("%'d Item") : _("%'d Items"), num_results);
        // Translators: %s is the number of results so far, e.g. "3 Items"
        g_autofree char *text = g_strdup_printf(_("%s, %'d of %'d files read"),
                                                items,
                                                sb->num_files_read,
                                                sb->num_files_to_read);
        set_task_status(sb, text);
        return;
    }
    gtk_stack_set_visible_child(GTK_STACK(sb->statusbar_search_stack), sb->statusbar_search_status_box);
    gtk_spinner_stop(GTK_SPINNER(sb->statusbar_search_task_spinner));

    gchar sb_text[100] = "";
    snprintf(sb_text, sizeof(sb_text), num_results == 1 ? _("%'d Item") : _("%'d Items"), num_results);
    gtk_label_set_text(GTK_LABEL(sb->statusbar_search_label), sb_text);
    update_style(sb);
}

static void
set_task_status(FsearchStatusbar *sb, const char *label) {
    gtk_label_set_text(GTK_LABEL(sb->statusbar_search_task_label), label);
    gtk_spinner_start(GTK_SPINNER(sb->statusbar_search_task_spinner));
    gtk_stack_set_visible_child(GTK_STACK(sb->statusbar_search_stack), sb->statusbar_search_task_box);
    sb->statusbar_timeout_id = 0;
}

static gboolean
on_statusbar_set_sort_status(gpointer user_data) {
    FsearchStatusbar *sb = user_data;
    set_task_status(sb, _("Sorting…"));
    return G_SOURCE_REMOVE;
}

static gboolean
on_statusbar_set_query_status(gpointer user_data) {
    FsearchStatusbar *sb = user_data;
    set_task_status(sb, _("Querying…"));
    return G_SOURCE_REMOVE;
}

void
fsearch_statusbar_set_search_progress(FsearchStatusbar *sb, uint32_t num_read, uint32_t num_files) {
    if (num_files == 0 && sb->num_files_to_read == 0) {
        return;
    }
    sb->num_files_read = num_read;
    sb->num_files_to_read = num_files;
    fsearch_statusbar_set_num_search_results(sb, sb->num_results);
}

void
fsearch_statusbar_set_sort_status_delayed(FsearchStatusbar *sb) {
    statusbar_remove_status_update_timeout(sb);
    sb->statusbar_timeout_id = g_timeout_add(100, on_statusbar_set_sort_status, sb);
}

void
fsearch_statusbar_set_query_status_delayed(FsearchStatusbar *sb) {
    statusbar_remove_status_update_timeout(sb);
    sb->statusbar_timeout_id = g_timeout_add(200, on_statusbar_set_query_status, sb);
}

void
fsearch_statusbar_set_revealer_visibility(FsearchStatusbar *sb, FsearchStatusbarRevealer revealer, gboolean visible) {
    GtkRevealer *r = NULL;
    switch (revealer) {
    case FSEARCH_STATUSBAR_REVEALER_MATCH_CASE:
        r = GTK_REVEALER(sb->statusbar_match_case_revealer);
        break;
    case FSEARCH_STATUSBAR_REVEALER_MATCH_DIACRITICS:
        r = GTK_REVEALER(sb->statusbar_match_diacritics_revealer);
        break;
    case FSEARCH_STATUSBAR_REVEALER_WHOLE_WORD:
        r = GTK_REVEALER(sb->statusbar_whole_word_revealer);
        break;
    case FSEARCH_STATUSBAR_REVEALER_SMART_MATCH_CASE:
        r = GTK_REVEALER(sb->statusbar_smart_case_revealer);
        break;
    case FSEARCH_STATUSBAR_REVEALER_SEARCH_IN_PATH:
        r = GTK_REVEALER(sb->statusbar_search_in_path_revealer);
        break;
    case FSEARCH_STATUSBAR_REVEALER_SMART_SEARCH_IN_PATH:
        r = GTK_REVEALER(sb->statusbar_smart_path_revealer);
        break;
    case FSEARCH_STATUSBAR_REVEALER_REGEX:
        r = GTK_REVEALER(sb->statusbar_search_mode_revealer);
        break;
    case FSEARCH_STATUSBAR_REVEALER_PARTIAL_RESULTS:
        r = GTK_REVEALER(sb->statusbar_partial_results_revealer);
        break;
    default:
        g_debug("unknown revealer");
    }
    if (r) {
        gtk_revealer_set_reveal_child(r, visible);
    }
}

void
fsearch_statusbar_set_filter(FsearchStatusbar *sb, const char *filter_name) {
    gtk_label_set_text(GTK_LABEL(sb->statusbar_search_filter_label), filter_name);
    gtk_revealer_set_reveal_child(GTK_REVEALER(sb->statusbar_search_filter_revealer), filter_name ? TRUE : FALSE);
}

void
fsearch_statusbar_set_database_index_text(FsearchStatusbar *sb, const char *text) {
    if (!text) {
        gtk_widget_hide(sb->statusbar_scan_label);
        gtk_widget_hide(sb->statusbar_scan_status_label);
    }
    else {
        gtk_widget_show(sb->statusbar_scan_label);
        gtk_widget_show(sb->statusbar_scan_status_label);
        gtk_label_set_text(GTK_LABEL(sb->statusbar_scan_status_label), text);
    }
}

static void
set_size_label(GtkWidget *label, const char *size) {
    g_autofree char *text = size ? g_strdup_printf("(%s)", size) : NULL;
    gtk_label_set_text(GTK_LABEL(label), text ? text : "");
}

void
fsearch_statusbar_set_search_results_size(FsearchStatusbar *sb, const char *size) {
    set_size_label(sb->statusbar_search_size_label, size);
    g_free(sb->results_size);
    sb->results_size = g_strdup(size);
    update_style(sb);
}

void
fsearch_statusbar_set_selection_size(FsearchStatusbar *sb, const char *size) {
    set_size_label(sb->statusbar_selection_size_label, size);
    gtk_widget_set_visible(sb->statusbar_selection_size_label, size != NULL);
    g_free(sb->selection_size);
    sb->selection_size = g_strdup(size);
    update_style(sb);
}

void
fsearch_statusbar_set_selection(FsearchStatusbar *sb,
                                uint32_t num_files_selected,
                                uint32_t num_folders_selected,
                                uint32_t num_files,
                                uint32_t num_folders) {
    sb->num_selected = num_files_selected + num_folders_selected;
    update_style(sb);
    if (!num_folders_selected && !num_files_selected) {
        gtk_revealer_set_reveal_child(GTK_REVEALER(sb->statusbar_selection_revealer), FALSE);
    }
    else {
        gtk_revealer_set_reveal_child(GTK_REVEALER(sb->statusbar_selection_revealer), TRUE);
        char text[100] = "";
        snprintf(text, sizeof(text), "%'d/%'d", num_folders_selected, num_folders);
        gtk_label_set_text(GTK_LABEL(sb->statusbar_selection_num_folders_label), text);
        snprintf(text, sizeof(text), "%'d/%'d", num_files_selected, num_files);
        gtk_label_set_text(GTK_LABEL(sb->statusbar_selection_num_files_label), text);
    }
}

static void
fsearch_statusbar_set_database_updating(FsearchStatusbar *sb, const char *text) {
    sb->is_database_busy = true;
    update_style(sb);
    gtk_stack_set_visible_child(GTK_STACK(sb->statusbar_database_stack), sb->statusbar_database_updating_box);
    gtk_spinner_start(GTK_SPINNER(sb->statusbar_database_updating_spinner));
    gchar db_text[100] = "";
    snprintf(db_text, sizeof(db_text), "%s", text);
    gtk_label_set_text(GTK_LABEL(sb->statusbar_database_updating_label), db_text);
}

static void
fsearch_statusbar_set_database_loading(FsearchStatusbar *sb) {
    fsearch_statusbar_set_database_updating(sb, _("Loading…"));
}

static void
fsearch_statusbar_set_database_scanning(FsearchStatusbar *sb) {
    fsearch_statusbar_set_database_updating(sb, _("Scanning…"));
}

static void
fsearch_statusbar_set_num_db_entries(FsearchStatusbar *sb, uint32_t num_entries) {
    gchar db_text[100] = "";
    snprintf(db_text, sizeof(db_text), _("%'d Items"), num_entries);
    gtk_label_set_text(GTK_LABEL(sb->statusbar_database_status_label), db_text);
}

static void
fsearch_statusbar_set_database_idle(FsearchStatusbar *sb, uint32_t num_entries) {
    sb->is_database_busy = false;
    fsearch_statusbar_set_num_search_results(sb, 0);

    gtk_spinner_stop(GTK_SPINNER(sb->statusbar_database_updating_spinner));
    gtk_widget_hide(sb->statusbar_scan_label);
    gtk_widget_hide(sb->statusbar_scan_status_label);

    gtk_stack_set_visible_child(GTK_STACK(sb->statusbar_database_stack), sb->statusbar_database_status_box);

    fsearch_statusbar_set_num_db_entries(sb, num_entries);
}

static void
on_database_scan_started(FsearchDatabase *db, gpointer user_data) {
    FsearchStatusbar *statusbar = FSEARCH_STATUSBAR(user_data);
    FsearchApplication *app = FSEARCH_APPLICATION_DEFAULT;
    FsearchConfig *config = fsearch_application_get_config(app);

    if (config->show_indexing_status) {
        gtk_widget_show(statusbar->statusbar_scan_label);
        gtk_widget_show(statusbar->statusbar_scan_status_label);
    }
    fsearch_statusbar_set_database_scanning(statusbar);
}

static void
on_database_load_started(FsearchDatabase *db, gpointer user_data) {
    FsearchStatusbar *statusbar = FSEARCH_STATUSBAR(user_data);
    FsearchApplication *app = FSEARCH_APPLICATION_DEFAULT;
    FsearchConfig *config = fsearch_application_get_config(app);
    if (config->show_indexing_status) {
        gtk_widget_show(statusbar->statusbar_scan_label);
        gtk_widget_show(statusbar->statusbar_scan_status_label);
    }
    fsearch_statusbar_set_database_loading(statusbar);
}

static void
on_database_update_finished(FsearchDatabase *db, FsearchDatabaseInfo *info, gpointer user_data) {
    FsearchStatusbar *statusbar = FSEARCH_STATUSBAR(user_data);
    fsearch_statusbar_set_database_idle(statusbar, fsearch_database_info_get_num_entries(info));
}

static void
on_database_progress(FsearchDatabase *db, char *text, gpointer user_data) {
    FsearchStatusbar *statusbar = FSEARCH_STATUSBAR(user_data);
    fsearch_statusbar_set_database_index_text(statusbar, text);
}

static void
on_database_changed(FsearchDatabase *db, FsearchDatabaseInfo *info, gpointer user_data) {
    FsearchStatusbar *statusbar = FSEARCH_STATUSBAR(user_data);
    fsearch_statusbar_set_num_db_entries(statusbar, fsearch_database_info_get_num_entries(info));
}

static gboolean
toggle_action_on_2button_press(GdkEvent *event, const char *action, gpointer user_data) {
    guint button;
    gdk_event_get_button(event, &button);
    GdkEventType type = gdk_event_get_event_type(event);
    if (button != GDK_BUTTON_PRIMARY || type != GDK_2BUTTON_PRESS) {
        return FALSE;
    }
    GtkWidget *widget = GTK_WIDGET(user_data);
    GActionGroup *group = gtk_widget_get_action_group(widget, "win");
    if (!group) {
        return FALSE;
    }
    GVariant *state = g_action_group_get_action_state(group, action);
    g_action_group_change_action_state(group, action, g_variant_new_boolean(!g_variant_get_boolean(state)));
    g_clear_pointer(&state, g_variant_unref);
    return TRUE;
}

static gboolean
on_search_filter_label_button_press_event(GtkWidget *widget, GdkEvent *event, gpointer user_data) {
    guint button;
    gdk_event_get_button(event, &button);
    GdkEventType type = gdk_event_get_event_type(event);
    if (button != GDK_BUTTON_PRIMARY || type != GDK_2BUTTON_PRESS) {
        return FALSE;
    }
    GActionGroup *group = gtk_widget_get_action_group(widget, "win");
    if (!group) {
        return FALSE;
    }
    GVariant *state = g_action_group_get_action_state(group, "filter");
    g_action_group_change_action_state(group, "filter", g_variant_new_int32(0));
    g_clear_pointer(&state, g_variant_unref);
    return TRUE;
}

static gboolean
on_search_mode_label_button_press_event(GtkWidget *widget, GdkEvent *event, gpointer user_data) {
    return toggle_action_on_2button_press(event, "search_mode", widget);
}

static gboolean
on_search_in_path_label_button_press_event(GtkWidget *widget, GdkEvent *event, gpointer user_data) {
    return toggle_action_on_2button_press(event, "search_in_path", widget);
}

static gboolean
on_match_case_label_button_press_event(GtkWidget *widget, GdkEvent *event, gpointer user_data) {
    return toggle_action_on_2button_press(event, "match_case", widget);
}

static gboolean
on_match_diacritics_label_button_press_event(GtkWidget *widget, GdkEvent *event, gpointer user_data) {
    return toggle_action_on_2button_press(event, "match_diacritics", widget);
}

static gboolean
on_whole_word_label_button_press_event(GtkWidget *widget, GdkEvent *event, gpointer user_data) {
    return toggle_action_on_2button_press(event, "match_whole_word", widget);
}

static void
fsearch_statusbar_init(FsearchStatusbar *self) {
    g_assert(FSEARCH_IS_STATUSBAR(self));

    gtk_widget_init_template(GTK_WIDGET(self));

    self->text_label = gtk_label_new(NULL);
    gtk_label_set_ellipsize(GTK_LABEL(self->text_label), PANGO_ELLIPSIZE_END);
    gtk_label_set_single_line_mode(GTK_LABEL(self->text_label), TRUE);
    gtk_label_set_xalign(GTK_LABEL(self->text_label), 0);
    gtk_box_pack_start(GTK_BOX(self->statusbar_search_status_box), self->text_label, TRUE, TRUE, 0);
    gtk_container_child_set(GTK_CONTAINER(self->statusbar), self->statusbar_search_stack, "expand", TRUE, NULL);

    self->size_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    self->size_label = gtk_label_new(NULL);
    gtk_widget_set_tooltip_text(self->size_label, _("Total size of the selected files, or of all results"));
    gtk_box_pack_start(GTK_BOX(self->size_box), gtk_separator_new(GTK_ORIENTATION_VERTICAL), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(self->size_box), self->size_label, FALSE, FALSE, 0);
    gtk_widget_show_all(self->size_box);
    gtk_box_pack_start(GTK_BOX(self->statusbar), self->size_box, FALSE, FALSE, 0);
    gtk_box_reorder_child(GTK_BOX(self->statusbar), self->size_box, 1);

    FsearchApplication *app = FSEARCH_APPLICATION_DEFAULT;
    switch (fsearch_application_get_db_state(app)) {
    case FSEARCH_DATABASE_STATE_LOADING:
        fsearch_statusbar_set_database_loading(self);
        break;
    case FSEARCH_DATABASE_STATE_SCANNING:
        fsearch_statusbar_set_database_scanning(self);
        break;
    default:
        fsearch_statusbar_set_database_idle(self, 0);
        break;
    }

    fsearch_statusbar_set_selection(self, 0, 0, 0, 0);

    g_autoptr(FsearchDatabase) db = fsearch_application_get_db(app);

    g_signal_connect_object(db, "scan-started", G_CALLBACK(on_database_scan_started), self, G_CONNECT_AFTER);
    g_signal_connect_object(db, "scan-finished", G_CALLBACK(on_database_update_finished), self, G_CONNECT_AFTER);
    g_signal_connect_object(db, "load-started", G_CALLBACK(on_database_load_started), self, G_CONNECT_AFTER);
    g_signal_connect_object(db, "load-finished", G_CALLBACK(on_database_update_finished), self, G_CONNECT_AFTER);
    g_signal_connect_object(db, "database-changed", G_CALLBACK(on_database_changed), self, G_CONNECT_AFTER);
    g_signal_connect_object(db, "database-progress", G_CALLBACK(on_database_progress), self, G_CONNECT_AFTER);
}

static void
fsearch_statusbar_finalize(GObject *object) {
    FsearchStatusbar *self = FSEARCH_STATUSBAR(object);
    statusbar_remove_status_update_timeout(self);
    g_clear_pointer(&self->selected_item_text, g_free);
    g_clear_pointer(&self->jump_text, g_free);
    g_clear_pointer(&self->results_size, g_free);
    g_clear_pointer(&self->selection_size, g_free);
    G_OBJECT_CLASS(fsearch_statusbar_parent_class)->finalize(object);
}

static void
fsearch_statusbar_class_init(FsearchStatusbarClass *klass) {
    GtkWidgetClass *widget_class = GTK_WIDGET_CLASS(klass);
    G_OBJECT_CLASS(klass)->finalize = fsearch_statusbar_finalize;

    gtk_widget_class_set_template_from_resource(widget_class, "/io/github/cboxdoerfer/fsearch/ui/fsearch_statusbar.ui");
    gtk_widget_class_bind_template_child(widget_class, FsearchStatusbar, statusbar);
    gtk_widget_class_bind_template_child(widget_class, FsearchStatusbar, statusbar_database_box);
    gtk_widget_class_bind_template_child(widget_class, FsearchStatusbar, statusbar_database_stack);
    gtk_widget_class_bind_template_child(widget_class, FsearchStatusbar, statusbar_scan_status_box);
    gtk_widget_class_bind_template_child(widget_class, FsearchStatusbar, statusbar_search_icon);
    gtk_widget_class_bind_template_child(widget_class, FsearchStatusbar, statusbar_database_status_box);
    gtk_widget_class_bind_template_child(widget_class, FsearchStatusbar, statusbar_database_status_label);
    gtk_widget_class_bind_template_child(widget_class, FsearchStatusbar, statusbar_database_updating_box);
    gtk_widget_class_bind_template_child(widget_class, FsearchStatusbar, statusbar_database_updating_label);
    gtk_widget_class_bind_template_child(widget_class, FsearchStatusbar, statusbar_database_updating_spinner);
    gtk_widget_class_bind_template_child(widget_class, FsearchStatusbar, statusbar_match_case_revealer);
    gtk_widget_class_bind_template_child(widget_class, FsearchStatusbar, statusbar_match_diacritics_revealer);
    gtk_widget_class_bind_template_child(widget_class, FsearchStatusbar, statusbar_whole_word_revealer);
    gtk_widget_class_bind_template_child(widget_class, FsearchStatusbar, statusbar_partial_results_revealer);
    gtk_widget_class_bind_template_child(widget_class, FsearchStatusbar, statusbar_scan_label);
    gtk_widget_class_bind_template_child(widget_class, FsearchStatusbar, statusbar_scan_status_label);
    gtk_widget_class_bind_template_child(widget_class, FsearchStatusbar, statusbar_search_filter_label);
    gtk_widget_class_bind_template_child(widget_class, FsearchStatusbar, statusbar_search_filter_revealer);
    gtk_widget_class_bind_template_child(widget_class, FsearchStatusbar, statusbar_search_in_path_revealer);
    gtk_widget_class_bind_template_child(widget_class, FsearchStatusbar, statusbar_search_stack);
    gtk_widget_class_bind_template_child(widget_class, FsearchStatusbar, statusbar_search_status_box);
    gtk_widget_class_bind_template_child(widget_class, FsearchStatusbar, statusbar_search_task_box);
    gtk_widget_class_bind_template_child(widget_class, FsearchStatusbar, statusbar_search_task_spinner);
    gtk_widget_class_bind_template_child(widget_class, FsearchStatusbar, statusbar_search_task_label);
    gtk_widget_class_bind_template_child(widget_class, FsearchStatusbar, statusbar_search_label);
    gtk_widget_class_bind_template_child(widget_class, FsearchStatusbar, statusbar_search_mode_revealer);
    gtk_widget_class_bind_template_child(widget_class, FsearchStatusbar, statusbar_selection_num_files_label);
    gtk_widget_class_bind_template_child(widget_class, FsearchStatusbar, statusbar_selection_size_label);
    gtk_widget_class_bind_template_child(widget_class, FsearchStatusbar, statusbar_search_size_label);
    gtk_widget_class_bind_template_child(widget_class, FsearchStatusbar, statusbar_selection_num_folders_label);
    gtk_widget_class_bind_template_child(widget_class, FsearchStatusbar, statusbar_selection_revealer);
    gtk_widget_class_bind_template_child(widget_class, FsearchStatusbar, statusbar_smart_case_revealer);
    gtk_widget_class_bind_template_child(widget_class, FsearchStatusbar, statusbar_smart_path_revealer);

    gtk_widget_class_bind_template_callback(widget_class, on_match_case_label_button_press_event);
    gtk_widget_class_bind_template_callback(widget_class, on_match_diacritics_label_button_press_event);
    gtk_widget_class_bind_template_callback(widget_class, on_whole_word_label_button_press_event);
    gtk_widget_class_bind_template_callback(widget_class, on_search_filter_label_button_press_event);
    gtk_widget_class_bind_template_callback(widget_class, on_search_in_path_label_button_press_event);
    gtk_widget_class_bind_template_callback(widget_class, on_search_mode_label_button_press_event);
}

FsearchStatusbar *
fsearch_statusbar_new() {
    return g_object_new(FSEARCH_STATUSBAR_TYPE, NULL, NULL, NULL);
}