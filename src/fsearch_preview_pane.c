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

#define G_LOG_DOMAIN "fsearch-preview-pane"

#include "fsearch_preview_pane.h"

#include "fsearch.h"
#include "fsearch_column.h"
#include "fsearch_content.h"
#include "fsearch_file_utils.h"
#include "fsearch_image.h"
#include "fsearch_media.h"

#include <glib/gi18n.h>
#include <glib/gstdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

// Moving through the results shouldn't load all of them
#define LOAD_DELAY_MS 100
#define MAX_IMAGE_SIZE 1200
#define MAX_TEXT_SIZE (64 * 1024)
#define ICON_SIZE 96

typedef struct {
    GtkWidget *stack;
    GtkWidget *message;
    GtkWidget *image;
    GtkWidget *icon;
    GtkWidget *text;
    GtkWidget *text_window;
    GtkWidget *name;
    GtkWidget *details;

    GdkPixbuf *pixbuf;
    char *path;
    guint timeout_id;
    GCancellable *cancellable;
} PreviewPane;

typedef struct {
    char *path;
    char *date_format;
    FsearchSizeFormat size_format;

    // The first of these which isn't NULL is shown
    GdkPixbuf *pixbuf;
    char *text;
    GIcon *icon;

    char *details;
} Preview;

static void
preview_free(Preview *preview) {
    g_clear_pointer(&preview->path, g_free);
    g_clear_pointer(&preview->date_format, g_free);
    g_clear_object(&preview->pixbuf);
    g_clear_pointer(&preview->text, g_free);
    g_clear_object(&preview->icon);
    g_clear_pointer(&preview->details, g_free);
    g_free(preview);
}

static void
add_line(GString *text, const char *line) {
    if (line && *line) {
        g_string_append_printf(text, "%s%s", text->len > 0 ? "\n" : "", line);
    }
}

static void
add_media_details(GString *details, const char *path) {
    const int fd = fsearch_content_open_file(path);
    if (fd < 0) {
        return;
    }
    FsearchMediaInfo info = {};
    fsearch_media_info_read_image(&info, fd);
    close(fd);
    fsearch_media_info_read_audio(&info, path);

    if (info.numbers[FSEARCH_MEDIA_WIDTH] > 0 && info.numbers[FSEARCH_MEDIA_HEIGHT] > 0) {
        g_autofree char *size = g_strdup_printf("%" G_GINT64_FORMAT " × %" G_GINT64_FORMAT,
                                                info.numbers[FSEARCH_MEDIA_WIDTH],
                                                info.numbers[FSEARCH_MEDIA_HEIGHT]);
        add_line(details, size);
    }
    add_line(details, info.texts[FSEARCH_MEDIA_TITLE]);
    add_line(details, info.texts[FSEARCH_MEDIA_ARTIST]);
    add_line(details, info.texts[FSEARCH_MEDIA_ALBUM]);
    const int64_t length = info.numbers[FSEARCH_MEDIA_LENGTH];
    if (length > 0) {
        g_autofree char *duration =
            length >= 3600 ? g_strdup_printf("%d:%02d:%02d", (int)(length / 3600), (int)(length / 60 % 60), (int)(length % 60))
                           : g_strdup_printf("%d:%02d", (int)(length / 60), (int)(length % 60));
        add_line(details, duration);
    }
    fsearch_media_info_clear(&info);
}

static void
load_preview(GTask *task, gpointer source, gpointer task_data, GCancellable *cancellable) {
    Preview *preview = task_data;
    const char *path = preview->path;

    g_autoptr(GString) details = g_string_new(NULL);
    GStatBuf info;
    if (g_lstat(path, &info) != 0) {
        add_line(details, _("This file does not exist anymore."));
    }
    else {
        g_autofree char *name = g_path_get_basename(path);
        g_autofree char *type = fsearch_file_utils_get_file_type(name, S_ISDIR(info.st_mode));
        add_line(details, type);
        if (S_ISREG(info.st_mode)) {
            g_autofree char *size = fsearch_file_utils_get_size_formatted(info.st_size, preview->size_format);
            add_line(details, size);
        }
        g_autofree char *time = fsearch_column_format_time(info.st_mtime, preview->date_format);
        add_line(details, time);
        add_media_details(details, path);

        preview->pixbuf = fsearch_image_load(path, MAX_IMAGE_SIZE, cancellable);
        if (!preview->pixbuf && !g_cancellable_is_cancelled(cancellable)) {
            preview->text = fsearch_content_read_text(path, MAX_TEXT_SIZE, cancellable);
        }
        preview->icon = fsearch_file_utils_guess_icon(name, path, S_ISDIR(info.st_mode));
    }
    preview->details = g_string_free(g_steal_pointer(&details), FALSE);
    g_task_return_boolean(task, TRUE);
}

static PreviewPane *
get_data(GtkWidget *pane) {
    return g_object_get_data(G_OBJECT(pane), "fsearch-preview-pane");
}

static void
show_preview(GtkWidget *pane, Preview *preview) {
    PreviewPane *self = get_data(pane);

    g_autofree char *name = g_filename_display_basename(preview->path);
    gtk_label_set_text(GTK_LABEL(self->name), name);
    gtk_label_set_text(GTK_LABEL(self->details), preview->details);

    g_clear_object(&self->pixbuf);
    gtk_text_buffer_set_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(self->text)), preview->text ? preview->text : "", -1);
    if (preview->pixbuf) {
        self->pixbuf = g_object_ref(preview->pixbuf);
        gtk_stack_set_visible_child(GTK_STACK(self->stack), self->image);
        gtk_widget_queue_draw(self->image);
    }
    else if (preview->text) {
        GtkTextIter start;
        GtkTextBuffer *buffer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(self->text));
        gtk_text_buffer_get_start_iter(buffer, &start);
        gtk_text_buffer_place_cursor(buffer, &start);
        gtk_adjustment_set_value(gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(self->text_window)), 0);
        gtk_stack_set_visible_child(GTK_STACK(self->stack), self->text_window);
    }
    else {
        gtk_image_set_from_gicon(GTK_IMAGE(self->icon), preview->icon, GTK_ICON_SIZE_DIALOG);
        gtk_image_set_pixel_size(GTK_IMAGE(self->icon), ICON_SIZE);
        gtk_stack_set_visible_child(GTK_STACK(self->stack), self->icon);
    }
}

static void
on_preview_loaded(GObject *source, GAsyncResult *result, gpointer user_data) {
    // Returns an error if it was cancelled. In that case something else is shown by now, or the pane is gone.
    if (g_task_propagate_boolean(G_TASK(result), NULL)) {
        show_preview(GTK_WIDGET(source), g_task_get_task_data(G_TASK(result)));
    }
}

static gboolean
on_load_timeout(gpointer user_data) {
    GtkWidget *pane = user_data;
    PreviewPane *self = get_data(pane);
    self->timeout_id = 0;

    const FsearchConfig *config = fsearch_application_get_config(FSEARCH_APPLICATION_DEFAULT);
    Preview *preview = g_new0(Preview, 1);
    preview->path = g_strdup(self->path);
    preview->date_format = g_strdup(config->date_format);
    preview->size_format = config_get_size_format(config);

    self->cancellable = g_cancellable_new();
    g_autoptr(GTask) task = g_task_new(pane, self->cancellable, on_preview_loaded, NULL);
    g_task_set_task_data(task, preview, (GDestroyNotify)preview_free);
    g_task_run_in_thread(task, load_preview);
    return G_SOURCE_REMOVE;
}

static void
cancel_loading(PreviewPane *self) {
    if (self->timeout_id) {
        g_source_remove(self->timeout_id);
        self->timeout_id = 0;
    }
    if (self->cancellable) {
        g_cancellable_cancel(self->cancellable);
        g_clear_object(&self->cancellable);
    }
}

void
fsearch_preview_pane_set_file(GtkWidget *pane, const char *path, const char *message) {
    PreviewPane *self = get_data(pane);
    g_return_if_fail(self);

    if (path && g_strcmp0(path, self->path) == 0) {
        return;
    }
    cancel_loading(self);
    g_free(self->path);
    self->path = g_strdup(path);
    if (path) {
        // The old preview stays until the new one is ready, that's less distracting than an empty pane
        self->timeout_id = g_timeout_add(LOAD_DELAY_MS, on_load_timeout, pane);
        return;
    }
    g_clear_object(&self->pixbuf);
    gtk_label_set_text(GTK_LABEL(self->message), message ? message : "");
    gtk_label_set_text(GTK_LABEL(self->name), NULL);
    gtk_label_set_text(GTK_LABEL(self->details), NULL);
    gtk_stack_set_visible_child(GTK_STACK(self->stack), self->message);
}

static gboolean
on_draw_image(GtkWidget *widget, cairo_t *cr, gpointer user_data) {
    const PreviewPane *self = user_data;
    if (!self->pixbuf) {
        return FALSE;
    }
    const double width = gtk_widget_get_allocated_width(widget);
    const double height = gtk_widget_get_allocated_height(widget);
    const double image_width = gdk_pixbuf_get_width(self->pixbuf);
    const double image_height = gdk_pixbuf_get_height(self->pixbuf);
    // Small images are shown pixel by pixel instead of making them bigger
    const double scale = MIN(1.0 / gtk_widget_get_scale_factor(widget), MIN(width / image_width, height / image_height));
    cairo_translate(cr, (width - image_width * scale) / 2, (height - image_height * scale) / 2);
    cairo_scale(cr, scale, scale);
    gdk_cairo_set_source_pixbuf(cr, self->pixbuf, 0, 0);
    cairo_paint(cr);
    return FALSE;
}

static void
preview_pane_free(PreviewPane *self) {
    cancel_loading(self);
    g_clear_object(&self->pixbuf);
    g_clear_pointer(&self->path, g_free);
    g_free(self);
}

static GtkWidget *
new_label(bool is_dim) {
    GtkWidget *label = gtk_label_new(NULL);
    gtk_label_set_xalign(GTK_LABEL(label), 0);
    gtk_label_set_line_wrap(GTK_LABEL(label), TRUE);
    gtk_label_set_line_wrap_mode(GTK_LABEL(label), PANGO_WRAP_WORD_CHAR);
    gtk_label_set_ellipsize(GTK_LABEL(label), PANGO_ELLIPSIZE_END);
    // Lines per paragraph, so that a long name can't fill the pane
    gtk_label_set_lines(GTK_LABEL(label), is_dim ? 1 : 3);
    if (is_dim) {
        gtk_style_context_add_class(gtk_widget_get_style_context(label), GTK_STYLE_CLASS_DIM_LABEL);
    }
    else {
        PangoAttrList *attributes = pango_attr_list_new();
        pango_attr_list_insert(attributes, pango_attr_weight_new(PANGO_WEIGHT_BOLD));
        gtk_label_set_attributes(GTK_LABEL(label), attributes);
        pango_attr_list_unref(attributes);
    }
    return label;
}

GtkWidget *
fsearch_preview_pane_new(void) {
    PreviewPane *self = g_new0(PreviewPane, 1);
    GtkWidget *pane = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    g_object_set_data_full(G_OBJECT(pane), "fsearch-preview-pane", self, (GDestroyNotify)preview_pane_free);
    gtk_container_set_border_width(GTK_CONTAINER(pane), 6);

    self->stack = gtk_stack_new();
    gtk_box_pack_start(GTK_BOX(pane), self->stack, TRUE, TRUE, 0);

    self->message = gtk_label_new(NULL);
    gtk_label_set_line_wrap(GTK_LABEL(self->message), TRUE);
    gtk_label_set_justify(GTK_LABEL(self->message), GTK_JUSTIFY_CENTER);
    gtk_style_context_add_class(gtk_widget_get_style_context(self->message), GTK_STYLE_CLASS_DIM_LABEL);
    gtk_container_add(GTK_CONTAINER(self->stack), self->message);

    self->image = gtk_drawing_area_new();
    g_signal_connect(self->image, "draw", G_CALLBACK(on_draw_image), self);
    gtk_container_add(GTK_CONTAINER(self->stack), self->image);

    self->icon = gtk_image_new();
    gtk_container_add(GTK_CONTAINER(self->stack), self->icon);

    self->text = gtk_text_view_new();
    gtk_text_view_set_editable(GTK_TEXT_VIEW(self->text), FALSE);
    gtk_text_view_set_cursor_visible(GTK_TEXT_VIEW(self->text), FALSE);
    gtk_text_view_set_monospace(GTK_TEXT_VIEW(self->text), TRUE);
    gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(self->text), GTK_WRAP_WORD_CHAR);
    self->text_window = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(self->text_window), GTK_SHADOW_IN);
    gtk_container_add(GTK_CONTAINER(self->text_window), self->text);
    gtk_container_add(GTK_CONTAINER(self->stack), self->text_window);

    self->name = new_label(false);
    gtk_box_pack_start(GTK_BOX(pane), self->name, FALSE, FALSE, 0);
    self->details = new_label(true);
    gtk_box_pack_start(GTK_BOX(pane), self->details, FALSE, FALSE, 0);

    gtk_widget_show_all(pane);
    return pane;
}
