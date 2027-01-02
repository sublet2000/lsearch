#define G_LOG_DOMAIN "fsearch-result-view"

#include "fsearch_result_view.h"

#include "fsearch.h"
#include "fsearch_column.h"
#include "fsearch_config.h"
#include "fsearch_database_entry_info.h"
#include "fsearch_file_utils.h"

#include <glib/gi18n.h>
#include <gtk/gtk.h>
#include <math.h>
#include <stdint.h>
#include <sys/stat.h>

// Around the selected name
#define LABEL_PADDING_X 3

static int32_t
get_icon_size_for_height(int32_t height) {
    if (height < 24) {
        return 16;
    }
    if (height < 32) {
        return 24;
    }
    if (height < 48) {
        return 32;
    }
    return 48;
}

static GdkPixbuf *
get_pixbuf_from_gicon(FsearchResultView *result_view, GIcon *icon, int32_t icon_size, int32_t scale_factor) {
    GdkPixbuf *pixbuf = g_hash_table_lookup(result_view->pixbuf_cache, icon);
    if (pixbuf) {
        return pixbuf;
    }

    GtkIconTheme *icon_theme = gtk_icon_theme_get_default();
    g_return_val_if_fail(icon_theme, NULL);

    if (G_IS_THEMED_ICON(icon)) {
        const char *const *names = g_themed_icon_get_names(G_THEMED_ICON(icon));
        if (!names) {
            return NULL;
        }

        g_autoptr(GtkIconInfo) icon_info = gtk_icon_theme_choose_icon_for_scale(icon_theme,
                                                                                (const char **)names,
                                                                                icon_size,
                                                                                scale_factor,
                                                                                GTK_ICON_LOOKUP_FORCE_SIZE);
        if (!icon_info) {
            return NULL;
        }

        pixbuf = gtk_icon_info_load_icon(icon_info, NULL);
    }
    else if (G_IS_LOADABLE_ICON(icon)) {
        g_autoptr(GInputStream) stream = g_loadable_icon_load(G_LOADABLE_ICON(icon), icon_size, NULL, NULL, NULL);
        if (stream) {
            pixbuf = gdk_pixbuf_new_from_stream_at_scale(stream, icon_size, icon_size, TRUE, NULL, NULL);
        }
    }

    if (pixbuf) {
        g_hash_table_insert(result_view->pixbuf_cache, g_object_ref(icon), pixbuf);
    }
    return pixbuf;
}

static gpointer
get_key_from_row_idx(uint32_t idx) {
    return GUINT_TO_POINTER(idx + 1);
}

static gboolean
try_get_entry_info(FsearchResultView *result_view, uint32_t row, FsearchDatabaseEntryInfo **info) {
    gpointer key = get_key_from_row_idx(row);
    if (g_hash_table_lookup_extended(result_view->item_info_cache, key, NULL, (gpointer *)info)) {
        return TRUE;
    }
    if (fsearch_database_try_get_item_info(result_view->db,
                                           result_view->view_id,
                                           row,
                                           FSEARCH_DATABASE_ENTRY_INFO_FLAG_ALL,
                                           info)
        == FSEARCH_RESULT_SUCCESS) {
        g_hash_table_insert(result_view->item_info_cache, key, *info);
        return TRUE;
    }
    g_autoptr(FsearchDatabaseWork) work = fsearch_database_work_new_get_item_info(result_view->view_id,
                                                                                  row,
                                                                                  FSEARCH_DATABASE_ENTRY_INFO_FLAG_ALL);
    fsearch_database_queue_work(result_view->db, work);
    g_hash_table_insert(result_view->item_info_cache, key, NULL);
    return FALSE;
}

static void
set_pango_layout_attributes(PangoLayout *layout, FsearchDatabaseEntryInfo *info, FsearchDatabaseIndexProperty idx) {
    if (!info) {
        return;
    }

    g_assert(idx >= 0 && idx < NUM_DATABASE_INDEX_PROPERTIES);
    FsearchQueryHighlights *highlights = fsearch_database_entry_info_get_highlights(info);
    if (!highlights) {
        return;
    }
    uint32_t n_ranges = 0;
    const FsearchQueryHighlightRange *ranges = fsearch_query_highlights_get(highlights, idx, &n_ranges);
    if (!ranges) {
        return;
    }

    g_autoptr(PangoAttrList) attrs = pango_attr_list_new();
    for (uint32_t i = 0; i < n_ranges; i++) {
        PangoAttribute *attr = pango_attr_weight_new(PANGO_WEIGHT_BOLD);
        attr->start_index = ranges[i].start;
        attr->end_index =
            ranges[i].end == FSEARCH_QUERY_HIGHLIGHT_END ? PANGO_ATTR_INDEX_TO_TEXT_END : ranges[i].end;
        pango_attr_list_insert(attrs, attr);
    }
    pango_layout_set_attributes(layout, attrs);
}

FsearchDatabaseEntryInfo *
fsearch_result_view_get_entry_info(FsearchResultView *view, uint32_t row) {
    FsearchDatabaseEntryInfo *info = NULL;
    if (!try_get_entry_info(view, row, &info) || !info) {
        return NULL;
    }
    return fsearch_database_entry_info_ref(info);
}

char *
fsearch_result_view_query_tooltip(FsearchResultView *view,
                                  uint32_t row,
                                  FsearchListViewColumn *col,
                                  PangoLayout *layout,
                                  uint32_t row_height) {
    FsearchConfig *config = fsearch_application_get_config(FSEARCH_APPLICATION_DEFAULT);

    FsearchDatabaseEntryInfo *info = NULL;
    if (try_get_entry_info(view, row, &info)) {
        if (!info) {
            // TODO: handle async case when info isn't ready yet
            return NULL;
        }
    }
    else {
        return NULL;
    }

    if (!col) {
        // An item in the grid, which only shows the name
        GString *name = fsearch_database_entry_info_get_name(info);
        GString *path = fsearch_database_entry_info_get_path(info);
        g_autofree char *size = fsearch_column_get_text(DATABASE_INDEX_PROPERTY_SIZE,
                                                        info,
                                                        config_get_size_format(config),
                                                        config->date_format);
        return g_strdup_printf("%s\n%s\n%s", name->str, path->str, size ? size : "");
    }

    int32_t width = col->effective_width - 2 * ROW_PADDING_X;
    if (col->type == DATABASE_INDEX_PROPERTY_NAME && config->show_listview_icons) {
        width -= 2 * ROW_PADDING_X + get_icon_size_for_height((int32_t)row_height - ROW_PADDING_X);
    }
    g_autofree char *text = fsearch_column_get_text(col->type, info, config_get_size_format(config), config->date_format);
    g_return_val_if_fail(text, NULL);

    pango_layout_set_text(layout, text, -1);

    int32_t layout_width = 0;
    pango_layout_get_pixel_size(layout, &layout_width, NULL);
    width -= layout_width;

    if (width < 0) {
        return g_steal_pointer(&text);
    }
    return NULL;
}

int32_t
fsearch_result_view_get_column_width(FsearchResultView *view,
                                     uint32_t row,
                                     FsearchListViewColumn *col,
                                     PangoLayout *layout,
                                     uint32_t row_height) {
    FsearchDatabaseEntryInfo *info = NULL;
    if (!try_get_entry_info(view, row, &info) || !info) {
        return 0;
    }
    FsearchConfig *config = fsearch_application_get_config(FSEARCH_APPLICATION_DEFAULT);

    g_autofree char *text = fsearch_column_get_text(col->type, info, config_get_size_format(config), config->date_format);
    pango_layout_set_attributes(layout, NULL);
    if (config->highlight_search_terms) {
        // Bold text needs more space
        set_pango_layout_attributes(layout, info, col->type);
    }
    pango_layout_set_text(layout, text, -1);

    int32_t width = 0;
    pango_layout_get_pixel_size(layout, &width, NULL);
    width += 2 * ROW_PADDING_X;
    if (col->type == DATABASE_INDEX_PROPERTY_NAME && config->show_listview_icons) {
        width += 2 * ROW_PADDING_X + get_icon_size_for_height((int32_t)row_height - ROW_PADDING_X);
    }
    return width;
}

static cairo_surface_t *
get_cairo_surface_for_gicon(FsearchResultView *result_view,
                            GdkWindow *win,
                            GIcon *icon,
                            int32_t icon_size,
                            int32_t scale_factor) {
    GdkPixbuf *pixbuf = get_pixbuf_from_gicon(result_view, icon, icon_size, scale_factor);
    if (!pixbuf) {
        return NULL;
    }
    return gdk_cairo_surface_create_from_pixbuf(pixbuf, scale_factor, win);
}

typedef struct {
    FsearchResultView *view;
    char *path;
    GCancellable *cancellable;
    uint32_t idx;
} ResultViewIconLoadCtx;

static void
icon_load_free(ResultViewIconLoadCtx *icon_load_ctx) {
    icon_load_ctx->view = NULL;
    g_clear_object(&icon_load_ctx->cancellable);
    g_clear_pointer(&icon_load_ctx->path, g_free);
    g_free(icon_load_ctx);
}

static GIcon *
get_placeholder_icon(const char *name, gboolean is_dir) {
    if (is_dir) {
        return g_themed_icon_new("folder");
    }
    // Try to guess an icon from the name only first
    g_autofree char *content_type = g_content_type_guess(name, NULL, 0, NULL);
    if (!content_type) {
        // Use a blank file icon
        return g_themed_icon_new("application-octet-stream");
    }
    GIcon *icon = g_content_type_get_icon(content_type);
    return icon ? icon : g_themed_icon_new("application-octet-stream");
}

static void
on_icon_ready(GObject *source, GAsyncResult *res, gpointer user_data) {
    ResultViewIconLoadCtx *icon_load_ctx = user_data;

    if (!icon_load_ctx->view) {
        // Request was cancelled, free icon load context
        g_clear_pointer(&icon_load_ctx, icon_load_free);
        return;
    }

    g_autoptr(GError) error = NULL;
    g_autoptr(GFileInfo) file_info = g_file_query_info_finish(G_FILE(source), res, &error);

    FsearchResultView *view = icon_load_ctx->view;
    g_hash_table_remove(view->icon_loads, icon_load_ctx->path);

    // If the async call failed to load an icon we can probably assume that the entry doesn't exist anymore,
    // hence we cache an edit-delete icon instead
    GIcon *icon = file_info ? g_file_info_get_icon(file_info) : NULL;
    g_hash_table_insert(view->icon_cache,
                        g_strdup(icon_load_ctx->path),
                        icon ? g_object_ref(icon) : g_themed_icon_new("edit-delete"));
    fsearch_list_view_redraw_row(view->list_view, icon_load_ctx->idx);

    g_clear_pointer(&icon_load_ctx, icon_load_free);
}

static void
queue_icon_load(FsearchResultView *view, const char *path, uint32_t idx) {
    if (g_hash_table_contains(view->icon_loads, path)) {
        // Icon is already cached, no need to load again
        return;
    }

    ResultViewIconLoadCtx *icon_load_ctx = g_new0(ResultViewIconLoadCtx, 1);
    icon_load_ctx->view = view;
    icon_load_ctx->path = g_strdup(path);
    icon_load_ctx->idx = idx;
    icon_load_ctx->cancellable = g_cancellable_new();

    // Add IconLoadCtx to the hash table of loading icons
    g_hash_table_insert(view->icon_loads, g_strdup(path), icon_load_ctx);

    // Fire of async request to fetch the icon
    g_autoptr(GFile) file = g_file_new_for_path(path);
    g_file_query_info_async(file,
                            "standard::icon",
                            G_FILE_QUERY_INFO_NONE,
                            G_PRIORITY_DEFAULT,
                            icon_load_ctx->cancellable,
                            on_icon_ready,
                            icon_load_ctx);
}

static void
cancel_icon_loads(FsearchResultView *view) {
    GHashTableIter iter;
    gpointer value;
    g_hash_table_iter_init(&iter, view->icon_loads);
    while (g_hash_table_iter_next(&iter, NULL, &value)) {
        ResultViewIconLoadCtx *icon_load_ctx = value;
        icon_load_ctx->view = NULL;
        g_cancellable_cancel(icon_load_ctx->cancellable);
    }
    g_hash_table_remove_all(view->icon_loads);
}

static cairo_surface_t *
get_icon_surface(FsearchResultView *view,
                 FsearchDatabaseEntryInfo *info,
                 uint32_t row,
                 GdkWindow *bin_window,
                 int32_t icon_size,
                 int32_t scale_factor) {
    GString *path_full = fsearch_database_entry_info_get_path_full(info);
    GIcon *icon = g_hash_table_lookup(view->icon_cache, path_full->str);
    g_autoptr(GIcon) placeholder = NULL;
    if (!icon) {
        if (!fsearch_database_entry_info_is_in_file_list(info)) {
            queue_icon_load(view, path_full->str, row);
        }
        placeholder = get_placeholder_icon(fsearch_database_entry_info_get_name(info)->str,
                                           fsearch_database_entry_info_get_entry_type(info) == DATABASE_ENTRY_TYPE_FOLDER);
        icon = placeholder;
    }
    return icon ? get_cairo_surface_for_gicon(view, bin_window, icon, icon_size, scale_factor) : NULL;
}

static void
draw_row_background(cairo_t *cr,
                    GtkStyleContext *context,
                    const cairo_rectangle_int_t *rect,
                    GtkStateFlags flags,
                    gboolean row_hovered,
                    bool is_alternate,
                    bool windows_style) {
    if (is_alternate && !windows_style) {
        gtk_render_background(context, cr, rect->x, rect->y, rect->width, rect->height);
    }
    if (is_alternate && !(flags & GTK_STATE_FLAG_SELECTED)) {
        GdkRGBA color = {};
        gtk_style_context_get_color(context, flags, &color);
        color.alpha = 0.04;
        gdk_cairo_set_source_rgba(cr, &color);
        cairo_rectangle(cr, rect->x, rect->y, rect->width, rect->height);
        cairo_fill(cr);
    }
    if (windows_style) {
        // Otherwise it's transparent, for the color of the sorted column
        if (flags & GTK_STATE_FLAG_SELECTED) {
            gtk_render_background(context, cr, rect->x, rect->y, rect->width, rect->height);
        }
        else if (row_hovered) {
            GdkRGBA color = {};
            if (gtk_style_context_lookup_color(context, "win_hover", &color)) {
                gdk_cairo_set_source_rgba(cr, &color);
                cairo_rectangle(cr, rect->x, rect->y, rect->width, rect->height);
                cairo_fill(cr);
            }
        }
        return;
    }
    if (!is_alternate) {
        gtk_render_background(context, cr, rect->x, rect->y, rect->width, rect->height);
    }
    if (row_hovered) {
        GdkRGBA color = {};
        gtk_style_context_get_color(context, flags, &color);
        color.alpha = 0.05;

        cairo_save(cr);
        gdk_cairo_set_source_rgba(cr, &color);
        cairo_rectangle(cr, rect->x, rect->y, rect->width, rect->height);
        cairo_fill(cr);
        cairo_restore(cr);
    }
}

// The size of the content of a pixbuf surface, without its scale factor
static void
get_surface_size(cairo_surface_t *surface, double *width, double *height) {
    double x_scale = 1;
    double y_scale = 1;
    cairo_surface_get_device_scale(surface, &x_scale, &y_scale);
    *width = cairo_image_surface_get_width(surface) / x_scale;
    *height = cairo_image_surface_get_height(surface) / y_scale;
}

void
fsearch_result_view_draw_thumbnail(FsearchResultView *result_view,
                                   cairo_t *cr,
                                   GdkWindow *bin_window,
                                   PangoLayout *layout,
                                   GtkStyleContext *context,
                                   cairo_rectangle_int_t *rect,
                                   uint32_t row,
                                   gboolean row_selected,
                                   gboolean row_focused,
                                   gboolean row_hovered) {
    const int32_t image_size = fsearch_list_view_get_image_size(result_view->list_view);
    const int32_t scale_factor = gdk_window_get_scale_factor(bin_window);
    // Icons as large as the thumbnails would be quite dominant
    const int32_t icon_size = image_size * 3 / 4;

    if (result_view->row_height != rect->height || result_view->scale_factor != scale_factor) {
        g_hash_table_remove_all(result_view->pixbuf_cache);
        result_view->row_height = rect->height;
        result_view->scale_factor = scale_factor;
    }

    FsearchDatabaseEntryInfo *info = NULL;
    if (!try_get_entry_info(result_view, row, &info) || !info) {
        // It gets drawn again when it's available
        return;
    }

    const FsearchConfig *config = fsearch_application_get_config(FSEARCH_APPLICATION_DEFAULT);
    GtkStateFlags flags = gtk_style_context_get_state(context);
    if (fsearch_database_entry_info_get_selected(info)) {
        flags |= GTK_STATE_FLAG_SELECTED;
    }
    if (config->windows_style) {
        // The selection is gray while the focus is somewhere else
        flags &= ~GTK_STATE_FLAG_FOCUSED;
        if (gtk_widget_has_focus(GTK_WIDGET(result_view->list_view))) {
            flags |= GTK_STATE_FLAG_FOCUSED;
        }
    }
    else if (row_focused) {
        flags |= GTK_STATE_FLAG_FOCUSED;
    }
    gtk_style_context_save(context);
    gtk_style_context_set_state(context, flags);
    draw_row_background(cr, context, rect, flags, row_hovered, false, config->windows_style);

    cairo_surface_t *thumbnail = NULL;
    if (fsearch_database_entry_info_get_entry_type(info) != DATABASE_ENTRY_TYPE_FOLDER) {
        thumbnail = fsearch_thumbnails_get(result_view->thumbnails,
                                           fsearch_database_entry_info_get_path_full(info)->str,
                                           fsearch_database_entry_info_get_mtime(info),
                                           image_size,
                                           scale_factor);
    }
    cairo_surface_t *surface = thumbnail
                                 ? cairo_surface_reference(thumbnail)
                                 : get_icon_surface(result_view, info, row, bin_window, icon_size, scale_factor);
    if (surface) {
        double width = icon_size;
        double height = icon_size;
        if (thumbnail) {
            get_surface_size(thumbnail, &width, &height);
        }
        const double x = rect->x + floor((rect->width - width) / 2);
        const double y = rect->y + GRID_PADDING + floor((image_size - height) / 2);
        gtk_render_icon_surface(context, cr, surface, x, y);
        if (thumbnail) {
            // Otherwise pages with a white background have no visible edge
            GdkRGBA color = {};
            gtk_style_context_get_color(context, flags, &color);
            color.alpha = 0.2;
            cairo_save(cr);
            gdk_cairo_set_source_rgba(cr, &color);
            cairo_set_line_width(cr, 1);
            cairo_rectangle(cr, x - 0.5, y - 0.5, width + 1, height + 1);
            cairo_stroke(cr);
            cairo_restore(cr);
        }
        g_clear_pointer(&surface, cairo_surface_destroy);
    }

    pango_layout_set_attributes(layout, NULL);
    if (config->highlight_search_terms) {
        set_pango_layout_attributes(layout, info, DATABASE_INDEX_PROPERTY_NAME);
    }
    pango_layout_set_text(layout, fsearch_database_entry_info_get_name(info)->str, -1);
    pango_layout_set_width(layout, (rect->width - 2 * GRID_PADDING) * PANGO_SCALE);
    pango_layout_set_alignment(layout, PANGO_ALIGN_CENTER);
    pango_layout_set_wrap(layout, PANGO_WRAP_WORD_CHAR);
    // Two lines
    pango_layout_set_height(layout, -2);
    pango_layout_set_ellipsize(layout, PANGO_ELLIPSIZE_END);
    gtk_render_layout(context, cr, rect->x + GRID_PADDING, rect->y + image_size + 2 * GRID_PADDING, layout);
    gtk_style_context_restore(context);
}

void
fsearch_result_view_draw_row(FsearchResultView *result_view,
                             cairo_t *cr,
                             GdkWindow *bin_window,
                             PangoLayout *layout,
                             GtkStyleContext *context,
                             GList *columns,
                             cairo_rectangle_int_t *rect,
                             uint32_t row,
                             gboolean row_selected,
                             gboolean row_focused,
                             gboolean row_hovered,
                             gboolean right_to_left_text) {
    if (!columns) {
        return;
    }

    const int32_t icon_size = get_icon_size_for_height(rect->height - ROW_PADDING_X);
    const int32_t scale_factor = gdk_window_get_scale_factor(bin_window);

    if (result_view->row_height != rect->height || result_view->scale_factor != scale_factor) {
        g_hash_table_remove_all(result_view->pixbuf_cache);
        result_view->row_height = rect->height;
        result_view->scale_factor = scale_factor;
    }

    gboolean pending = FALSE;
    FsearchDatabaseEntryInfo *info = NULL;
    if (try_get_entry_info(result_view, row, &info)) {
        if (!info) {
            pending = TRUE;
        }
    }
    else {
        return;
    }

    const FsearchConfig *config = fsearch_application_get_config(FSEARCH_APPLICATION_DEFAULT);
    GtkStateFlags flags = gtk_style_context_get_state(context);
    if (!pending && info) {
        row_selected = fsearch_database_entry_info_get_selected(info);
    }
    if (row_selected) {
        flags |= GTK_STATE_FLAG_SELECTED;
    }
    if (config->windows_style) {
        // The selection is gray while the focus is somewhere else
        flags &= ~GTK_STATE_FLAG_FOCUSED;
        if (gtk_widget_has_focus(GTK_WIDGET(result_view->list_view))) {
            flags |= GTK_STATE_FLAG_FOCUSED;
        }
    }
    else if (row_focused) {
        flags |= GTK_STATE_FLAG_FOCUSED;
    }

    gtk_style_context_save(context);
    gtk_style_context_set_state(context, flags);

    // Render row background
    const bool is_only_name_selected = config_is_only_name_selectable(config);
    if (is_only_name_selected) {
        gtk_style_context_set_state(context, flags & ~GTK_STATE_FLAG_SELECTED);
    }
    draw_row_background(cr,
                        context,
                        rect,
                        is_only_name_selected ? flags & ~GTK_STATE_FLAG_SELECTED : flags,
                        row_hovered && (config->show_row_mouseover || !config->windows_style),
                        config->alternate_row_color && row % 2 == 1,
                        config->windows_style);

    // Render row foreground
    int32_t x = rect->x;
    for (GList *col = columns; col != NULL; col = col->next) {
        FsearchListViewColumn *column = col->data;
        if (!column->visible) {
            continue;
        }
        cairo_save(cr);
        cairo_rectangle(cr, x, rect->y, column->effective_width, rect->height);
        cairo_clip(cr);
        int32_t dx = 0;
        int32_t dw = 0;
        pango_layout_set_attributes(layout, NULL);

        g_autofree char *text_autofree = NULL;
        const char *text = NULL;
        int text_len = -1;

        if (pending) {
            text = "Loading...";
            text_len = strlen(text);
        }
        else {
            switch (column->type) {
            case DATABASE_INDEX_PROPERTY_NAME: {
                text = fsearch_database_entry_info_get_name(info)->str;

                if (config->show_listview_icons) {
                    cairo_surface_t *icon_surface =
                        get_icon_surface(result_view, info, row, bin_window, icon_size, scale_factor);
                    if (icon_surface) {
                        int32_t x_icon = x;
                        if (right_to_left_text) {
                            x_icon += column->effective_width - icon_size - ROW_PADDING_X;
                        }
                        else {
                            x_icon += ROW_PADDING_X;
                            dx += icon_size + 2 * ROW_PADDING_X;
                        }
                        dw += icon_size + 2 * ROW_PADDING_X;
                        gtk_render_icon_surface(context,
                                                cr,
                                                icon_surface,
                                                x_icon,
                                                rect->y + floor((rect->height - icon_size) / 2.0));
                        g_clear_pointer(&icon_surface, cairo_surface_destroy);
                    }
                }
                break;
            }
            case DATABASE_INDEX_PROPERTY_PATH: {
                GString *path = fsearch_database_entry_info_get_path(info);
                text = path->str;
                text_len = path->len;
                break;
            }
            case DATABASE_INDEX_PROPERTY_EXTENSION: {
                text = fsearch_database_entry_info_get_extension(info)->str;
                break;
            }
            default:
                text_autofree = fsearch_column_get_text(column->type, info, config_get_size_format(config), config->date_format);
                text = text_autofree;
            }
        }

        if (config->highlight_search_terms) {
            set_pango_layout_attributes(layout, info, column->type);
        }

        if (!right_to_left_text) {
            pango_layout_set_alignment(layout, PANGO_ALIGN_LEFT);
            pango_layout_set_auto_dir(layout, FALSE);
        }

        pango_layout_set_text(layout, text ? text : _("Invalid row data"), text_len);

        pango_layout_set_width(layout, (column->effective_width - 2 * ROW_PADDING_X - dw) * PANGO_SCALE);
        pango_layout_set_alignment(layout, column->alignment);
        pango_layout_set_ellipsize(layout, column->ellipsize_mode);
        int text_height = 0;
        pango_layout_get_pixel_size(layout, NULL, &text_height);
        const int32_t x_text = x + ROW_PADDING_X + dx;
        const bool is_name = is_only_name_selected && column->type == DATABASE_INDEX_PROPERTY_NAME;
        if (is_name) {
            PangoRectangle text_rect = {};
            pango_layout_get_pixel_extents(layout, NULL, &text_rect);
            const int32_t x_label = x_text + text_rect.x - LABEL_PADDING_X;
            const int32_t label_width = text_rect.width + 2 * LABEL_PADDING_X;
            gtk_style_context_set_state(context, flags);
            if (row_selected) {
                gtk_render_background(context, cr, x_label, rect->y, label_width, rect->height);
            }
            if (row_focused) {
                gtk_render_focus(context, cr, x_label, rect->y, label_width, rect->height);
            }
        }
        gtk_render_layout(context, cr, x_text, rect->y + (rect->height - text_height) / 2, layout);
        if (is_name) {
            gtk_style_context_set_state(context, flags & ~GTK_STATE_FLAG_SELECTED);
        }
        x += column->effective_width;
        cairo_restore(cr);
    }
    gtk_style_context_restore(context);
}

void
fsearch_result_view_row_cache_reset(FsearchResultView *result_view) {
    g_return_if_fail(result_view);
    g_hash_table_remove_all(result_view->item_info_cache);
    cancel_icon_loads(result_view);
}

static void
on_item_info_ready(FsearchDatabase *db, guint view_id, guint idx, FsearchDatabaseEntryInfo *info, FsearchResultView *view) {
    if (view_id != view->view_id) {
        return;
    }
    gpointer key = get_key_from_row_idx(idx);
    if (!info) {
        // The row no longer exists in the current search view (e.g. a newer or cancelled search
        // replaced it while this request was in flight). Drop any placeholder cached for it so
        // the next time it's rendered we ask again, instead of leaving it stuck blank until the
        // whole cache happens to get reset.
        if (g_hash_table_remove(view->item_info_cache, key)) {
            fsearch_list_view_redraw_row(view->list_view, idx);
        }
        return;
    }
    if (!g_hash_table_lookup(view->item_info_cache, key)) {
        g_hash_table_insert(view->item_info_cache, key, fsearch_database_entry_info_ref(info));
        fsearch_list_view_redraw_row(view->list_view, idx);
    }
}

static void
entry_info_free(FsearchDatabaseEntryInfo *info) {
    if (!info) {
        return;
    }
    g_clear_pointer(&info, fsearch_database_entry_info_unref);
}

static void
on_icon_theme_changed(GtkIconTheme *icon_theme, gpointer user_data) {
    FsearchResultView *result_view = user_data;
    g_hash_table_remove_all(result_view->pixbuf_cache);
    g_hash_table_remove_all(result_view->icon_cache);
    if (result_view->list_view) {
        gtk_widget_queue_draw(GTK_WIDGET(result_view->list_view));
    }
}

void
fsearch_result_view_refresh(FsearchResultView *result_view) {
    g_return_if_fail(result_view);
    fsearch_result_view_row_cache_reset(result_view);
    on_icon_theme_changed(NULL, result_view);
}

static void
on_thumbnail_ready(gpointer user_data) {
    FsearchResultView *result_view = user_data;
    if (result_view->list_view) {
        gtk_widget_queue_draw(GTK_WIDGET(result_view->list_view));
    }
}

FsearchResultView *
fsearch_result_view_new(guint view_id) {
    FsearchResultView *result_view = calloc(1, sizeof(FsearchResultView));
    g_assert(result_view);

    result_view->view_id = view_id;
    result_view->item_info_cache = g_hash_table_new_full(g_direct_hash,
                                                         g_direct_equal,
                                                         NULL,
                                                         (GDestroyNotify)entry_info_free);
    result_view->db = fsearch_application_get_db(FSEARCH_APPLICATION_DEFAULT);

    result_view->scale_factor = 1;
    result_view->pixbuf_cache = g_hash_table_new_full(g_icon_hash, (GEqualFunc)g_icon_equal, g_object_unref, g_object_unref);
    result_view->icon_cache = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_object_unref);
    result_view->icon_loads = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);

    result_view->thumbnails = fsearch_thumbnails_new(on_thumbnail_ready, result_view);

    result_view->icon_theme_change_handler_id = g_signal_connect(gtk_icon_theme_get_default(),
                                                                 "changed",
                                                                 G_CALLBACK(on_icon_theme_changed),
                                                                 result_view);
    g_signal_connect(result_view->db, "item-info-ready", G_CALLBACK(on_item_info_ready), result_view);
    return result_view;
}

void
fsearch_result_view_free(FsearchResultView *result_view) {
    cancel_icon_loads(result_view);
    g_clear_pointer(&result_view->thumbnails, fsearch_thumbnails_free);
    g_clear_signal_handler(&result_view->icon_theme_change_handler_id, gtk_icon_theme_get_default());
    g_clear_pointer(&result_view->item_info_cache, g_hash_table_unref);
    g_clear_pointer(&result_view->pixbuf_cache, g_hash_table_unref);
    g_clear_pointer(&result_view->icon_cache, g_hash_table_unref);
    g_clear_pointer(&result_view->icon_loads, g_hash_table_unref);
    g_signal_handlers_disconnect_by_data(result_view->db, result_view);
    g_clear_object(&result_view->db);
    g_clear_pointer(&result_view, free);
}