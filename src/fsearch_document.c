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

#define G_LOG_DOMAIN "fsearch-document"

#include "fsearch_document.h"

#include <errno.h>
#include <gio/gunixinputstream.h>
#include <poll.h>
#include <stdint.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <unistd.h>

// These files can come from anywhere, so nothing in them may be trusted: a tiny file can claim to have terabytes of text
#define MAX_TEXT_SIZE ((size_t)256 * 1024 * 1024)
#define MAX_ZIP_DIRECTORY_SIZE (8 * 1024 * 1024)
#define MAX_PAGE_SIZE (64 * 1024 * 1024)
#define PDF_TIME_LIMIT_SECONDS 20
#define PDF_MEMORY_LIMIT ((rlim_t)2 * 1024 * 1024 * 1024)

#define BUFFER_SIZE (64 * 1024)
// Longer tags are cut off, only their name and the first attributes matter
#define MAX_TAG_SIZE 256
#define MAX_ENTITY_SIZE 12

typedef struct {
    const char *extensions;
    // Those files in the archive which have the text
    const char *patterns[6];
} ZipFormat;

static const ZipFormat zip_formats[] = {
    {"docx;docm;dotx;dotm",
     {"word/document.xml", "word/header*.xml", "word/footer*.xml", "word/footnotes.xml", "word/endnotes.xml", "word/comments.xml"}},
    {"xlsx;xlsm;xltx;xltm", {"xl/sharedStrings.xml", "xl/worksheets/*.xml", "xl/comments*.xml"}},
    {"pptx;pptm;potx;potm;ppsx;ppsm", {"ppt/slides/*.xml", "ppt/notesSlides/*.xml"}},
    {"odt;ott;ods;ots;odp;otp;odg;otg", {"content.xml"}},
    {"epub", {"*.xhtml", "*.html", "*.htm"}},
};

typedef struct {
    int64_t offset;
    int64_t size;
    bool is_compressed;
} ZipEntry;

typedef struct {
    enum { XML_TEXT, XML_TAG, XML_ENTITY } state;
    GString *tag;
    GString *entity;
    // The name of the element whose text is skipped, empty if there's none
    char skipped[16];
} XmlState;

struct FsearchDocument {
    // Text which is ready to be read
    GString *text;
    size_t text_pos;
    size_t num_read;

    // Archives
    int fd;
    GArray *entries;
    uint32_t next_entry;
    // What's left of the current entry
    int64_t entry_offset;
    int64_t entry_size;
    GConverter *converter;
    uint8_t *compressed;
    size_t compressed_len;
    uint8_t *raw;
    XmlState xml;

    // PDF
    GSubprocess *process;
    int64_t end_time;
};

// region XML
static bool
is_one_of(const char *name, const char *const *names) {
    return g_strv_contains(names, name);
}

static void
append_tag(XmlState *xml, GString *text) {
    static const char *const line_tags[] =
        {"p", "h", "h1", "h2", "h3", "h4", "h5", "h6", "br", "cr", "li", "div", "td", "th", "tr", "title", "si", "v", "is", NULL};

    const char *tag = xml->tag->str;
    const bool is_end = *tag == '/';
    tag += is_end;
    const size_t name_len = strcspn(tag, " \t\r\n/>");
    const bool is_empty = xml->tag->len > 0 && xml->tag->str[xml->tag->len - 1] == '/';
    g_autofree char *full_name = g_strndup(tag, name_len);
    const char *colon = strchr(full_name, ':');
    const char *name = colon ? colon + 1 : full_name;

    if (xml->skipped[0]) {
        if (is_end && strcmp(name, xml->skipped) == 0) {
            xml->skipped[0] = '\0';
        }
        return;
    }
    if (!is_end && !is_empty) {
        // Cells of a spreadsheet with text only have the number of the text
        const bool is_text_reference = strcmp(name, "c") == 0 && strstr(tag, " t=\"s\"");
        if (is_text_reference || strcmp(name, "style") == 0 || strcmp(name, "script") == 0) {
            // OpenDocument has an element with this name as well, but there's no text in it
            g_strlcpy(xml->skipped, name, sizeof(xml->skipped));
            return;
        }
    }
    // Words can consist of several elements, so there's only space between them if it's displayed that way
    if ((is_end || is_empty || strcmp(name, "br") == 0) && is_one_of(name, line_tags)) {
        g_string_append_c(text, '\n');
    }
    else if (strcmp(name, "tab") == 0) {
        g_string_append_c(text, '\t');
    }
    else if (strcmp(full_name, "text:s") == 0) {
        g_string_append_c(text, ' ');
    }
}

static void
append_entity(const char *entity, GString *text) {
    static const struct {
        const char *name;
        gunichar c;
    } entities[] = {{"amp", '&'}, {"lt", '<'}, {"gt", '>'}, {"quot", '"'}, {"apos", '\''}, {"nbsp", 0xA0}};

    gunichar c = 0;
    if (entity[0] == '#') {
        const bool is_hex = entity[1] == 'x';
        c = (gunichar)g_ascii_strtoull(entity + (is_hex ? 2 : 1), NULL, is_hex ? 16 : 10);
    }
    for (uint32_t i = 0; i < G_N_ELEMENTS(entities) && !c; ++i) {
        c = strcmp(entity, entities[i].name) == 0 ? entities[i].c : 0;
    }
    if (c && g_unichar_validate(c)) {
        g_string_append_unichar(text, c);
    }
}

static void
append_xml(XmlState *xml, const char *data, size_t len, GString *text) {
    for (size_t i = 0; i < len; ++i) {
        const char c = data[i];
        switch (xml->state) {
        case XML_TEXT:
            if (c == '<') {
                xml->state = XML_TAG;
                g_string_truncate(xml->tag, 0);
            }
            else if (xml->skipped[0]) {
                break;
            }
            else if (c == '&') {
                xml->state = XML_ENTITY;
                g_string_truncate(xml->entity, 0);
            }
            else {
                g_string_append_c(text, c);
            }
            break;
        case XML_TAG:
            if (c == '>') {
                xml->state = XML_TEXT;
                append_tag(xml, text);
            }
            else if (xml->tag->len < MAX_TAG_SIZE) {
                g_string_append_c(xml->tag, c);
            }
            else {
                // Whether it's an empty element only shows at the end
                xml->tag->str[MAX_TAG_SIZE - 1] = c;
            }
            break;
        case XML_ENTITY:
            if (c == ';') {
                xml->state = XML_TEXT;
                append_entity(xml->entity->str, text);
            }
            else if (xml->entity->len < MAX_ENTITY_SIZE) {
                g_string_append_c(xml->entity, c);
            }
            else {
                xml->state = XML_TEXT;
            }
            break;
        }
    }
}
// endregion

// region ZIP
static bool
read_at(int fd, void *buffer, size_t size, int64_t offset) {
    size_t num_read = 0;
    while (num_read < size) {
        const ssize_t res = pread(fd, (char *)buffer + num_read, size - num_read, offset + (int64_t)num_read);
        if (res < 0 && errno == EINTR) {
            continue;
        }
        if (res <= 0) {
            return false;
        }
        num_read += res;
    }
    return true;
}

static uint32_t
get_u16(const uint8_t *data) {
    return data[0] | data[1] << 8;
}

static uint32_t
get_u32(const uint8_t *data) {
    return get_u16(data) | get_u16(data + 2) << 16;
}

// The list of files is at the end of the archive, only followed by a comment
static uint8_t *
read_zip_directory(int fd, size_t *size) {
    struct stat info;
    const size_t end_size = 22;
    if (fstat(fd, &info) != 0 || info.st_size < (off_t)end_size) {
        return NULL;
    }
    const size_t tail_size = MIN((size_t)info.st_size, end_size + G_MAXUINT16);
    g_autofree uint8_t *tail = g_malloc(tail_size);
    if (!read_at(fd, tail, tail_size, info.st_size - (int64_t)tail_size)) {
        return NULL;
    }
    size_t pos = tail_size - end_size;
    while (memcmp(tail + pos, "PK\5\6", 4) != 0) {
        if (pos == 0) {
            return NULL;
        }
        pos--;
    }
    *size = get_u32(tail + pos + 12);
    if (*size == 0 || *size > MAX_ZIP_DIRECTORY_SIZE) {
        return NULL;
    }
    uint8_t *directory = g_malloc(*size);
    if (!read_at(fd, directory, *size, get_u32(tail + pos + 16))) {
        g_clear_pointer(&directory, g_free);
    }
    return directory;
}

static bool
has_text(const ZipFormat *format, const char *name) {
    for (uint32_t i = 0; i < G_N_ELEMENTS(format->patterns) && format->patterns[i]; ++i) {
        if (g_pattern_match_simple(format->patterns[i], name)) {
            return true;
        }
    }
    return false;
}

static GArray *
read_zip_entries(int fd, const ZipFormat *format) {
    size_t size = 0;
    g_autofree uint8_t *directory = read_zip_directory(fd, &size);
    if (!directory) {
        return NULL;
    }
    GArray *entries = g_array_new(FALSE, FALSE, sizeof(ZipEntry));
    const size_t header_size = 46;
    for (size_t pos = 0; pos + header_size <= size;) {
        const uint8_t *header = directory + pos;
        const size_t name_len = get_u16(header + 28);
        if (memcmp(header, "PK\1\2", 4) != 0 || pos + header_size + name_len > size) {
            break;
        }
        const uint32_t method = get_u16(header + 10);
        const bool is_encrypted = get_u16(header + 8) & 1;
        g_autofree char *name = g_strndup((const char *)header + header_size, name_len);
        if (!is_encrypted && (method == 0 || method == 8) && has_text(format, name)) {
            const ZipEntry entry = {
                .offset = get_u32(header + 42),
                .size = get_u32(header + 20),
                .is_compressed = method == 8,
            };
            g_array_append_val(entries, entry);
        }
        pos += header_size + name_len + get_u16(header + 30) + get_u16(header + 32);
    }
    return entries;
}

static bool
start_zip_entry(FsearchDocument *self, const ZipEntry *entry) {
    // The length of the name can be different here
    uint8_t header[30];
    if (!read_at(self->fd, header, sizeof(header), entry->offset) || memcmp(header, "PK\3\4", 4) != 0) {
        return false;
    }
    self->entry_offset = entry->offset + (int64_t)sizeof(header) + get_u16(header + 26) + get_u16(header + 28);
    self->entry_size = entry->size;
    self->compressed_len = 0;
    if (entry->is_compressed) {
        self->converter = G_CONVERTER(g_zlib_decompressor_new(G_ZLIB_COMPRESSOR_FORMAT_RAW));
    }
    self->xml.state = XML_TEXT;
    self->xml.skipped[0] = '\0';
    return true;
}

static void
finish_zip_entry(FsearchDocument *self) {
    self->entry_size = -1;
    self->compressed_len = 0;
    g_clear_object(&self->converter);
    // The end of one file and the start of the next one don't belong together
    g_string_append_c(self->text, '\n');
}

// Returns false at the end of the current entry
static bool
read_zip_entry(FsearchDocument *self) {
    // Compressed data goes to its own buffer, a part of it might be left from the last time
    uint8_t *buffer = self->converter ? self->compressed : self->raw;
    const size_t num_wanted = MIN((int64_t)(BUFFER_SIZE - self->compressed_len), self->entry_size);
    if (num_wanted > 0) {
        if (!read_at(self->fd, buffer + self->compressed_len, num_wanted, self->entry_offset)) {
            return false;
        }
        self->entry_offset += (int64_t)num_wanted;
        self->entry_size -= (int64_t)num_wanted;
    }
    if (!self->converter) {
        append_xml(&self->xml, (const char *)self->raw, num_wanted, self->text);
        return num_wanted > 0;
    }

    self->compressed_len += num_wanted;
    gsize num_converted = 0;
    gsize num_written = 0;
    const GConverterResult res = g_converter_convert(self->converter,
                                                     self->compressed,
                                                     self->compressed_len,
                                                     self->raw,
                                                     BUFFER_SIZE,
                                                     self->entry_size == 0 ? G_CONVERTER_INPUT_AT_END : 0,
                                                     &num_converted,
                                                     &num_written,
                                                     NULL);
    if (res == G_CONVERTER_ERROR) {
        return false;
    }
    append_xml(&self->xml, (const char *)self->raw, num_written, self->text);
    memmove(self->compressed, self->compressed + num_converted, self->compressed_len - num_converted);
    self->compressed_len -= num_converted;
    return res != G_CONVERTER_FINISHED && (num_converted > 0 || num_written > 0);
}

static bool
read_zip(FsearchDocument *self) {
    while (self->entry_size < 0) {
        if (self->next_entry >= self->entries->len) {
            return false;
        }
        if (!start_zip_entry(self, &g_array_index(self->entries, ZipEntry, self->next_entry++))) {
            self->entry_size = -1;
        }
    }
    if (!read_zip_entry(self)) {
        finish_zip_entry(self);
    }
    return true;
}
// endregion

// region PDF
static void
limit_resources(gpointer data) {
    // Only functions which are safe between fork() and exec() are allowed here
    const struct rlimit memory = {PDF_MEMORY_LIMIT, PDF_MEMORY_LIMIT};
    const struct rlimit time = {PDF_TIME_LIMIT_SECONDS, PDF_TIME_LIMIT_SECONDS};
    setrlimit(RLIMIT_AS, &memory);
    setrlimit(RLIMIT_CPU, &time);
}

// `arguments`: the first one is the name of the program
static GSubprocess *
start_program(const char *path, const char *const *arguments) {
    // Something else than an absolute path could be taken for an option
    if (!g_path_is_absolute(path)) {
        return NULL;
    }
    g_autoptr(GSubprocessLauncher) launcher =
        g_subprocess_launcher_new(G_SUBPROCESS_FLAGS_STDOUT_PIPE | G_SUBPROCESS_FLAGS_STDERR_SILENCE);
    g_subprocess_launcher_set_child_setup(launcher, limit_resources, NULL, NULL);
    return g_subprocess_launcher_spawnv(launcher, arguments, NULL);
}

static GSubprocess *
start_pdftotext(const char *path) {
    const char *arguments[] = {"pdftotext", "-q", "-enc", "UTF-8", path, "-", NULL};
    return start_program(path, arguments);
}

static size_t
read_process(GSubprocess *process, int64_t end_time, void *buffer, size_t size, GCancellable *cancellable) {
    const int fd = g_unix_input_stream_get_fd(G_UNIX_INPUT_STREAM(g_subprocess_get_stdout_pipe(process)));
    while (!g_cancellable_is_cancelled(cancellable) && g_get_monotonic_time() < end_time) {
        struct pollfd poll_fd = {.fd = fd, .events = POLLIN};
        if (poll(&poll_fd, 1, 100) <= 0) {
            continue;
        }
        const ssize_t res = read(fd, buffer, size);
        if (res >= 0) {
            return res;
        }
        if (errno != EINTR && errno != EAGAIN) {
            break;
        }
    }
    return 0;
}

static void
finish_process(GSubprocess *process) {
    g_subprocess_force_exit(process);
    g_subprocess_wait(process, NULL, NULL);
    g_object_unref(process);
}
// endregion

static bool
has_extension(const char *path, const char *extensions) {
    const char *name = strrchr(path, G_DIR_SEPARATOR);
    const char *extension = strrchr(name ? name : path, '.');
    if (!extension) {
        return false;
    }
    g_auto(GStrv) list = g_strsplit(extensions, ";", -1);
    for (uint32_t i = 0; list[i]; ++i) {
        if (g_ascii_strcasecmp(list[i], extension + 1) == 0) {
            return true;
        }
    }
    return false;
}

static const ZipFormat *
get_zip_format(const char *path) {
    for (uint32_t i = 0; i < G_N_ELEMENTS(zip_formats); ++i) {
        if (has_extension(path, zip_formats[i].extensions)) {
            return &zip_formats[i];
        }
    }
    return NULL;
}

bool
fsearch_document_has_supported_name(const char *path) {
    g_return_val_if_fail(path, false);
    return has_extension(path, "pdf") || get_zip_format(path);
}

FsearchDocument *
fsearch_document_open(const char *path, int fd) {
    g_return_val_if_fail(path, NULL);

    char start[4] = "";
    if (!fsearch_document_has_supported_name(path) || !read_at(fd, start, sizeof(start), 0)) {
        return NULL;
    }

    const ZipFormat *format = get_zip_format(path);
    g_autoptr(GArray) entries = NULL;
    g_autoptr(GSubprocess) process = NULL;
    if (format && memcmp(start, "PK\3\4", 4) == 0) {
        entries = read_zip_entries(fd, format);
    }
    else if (!format && memcmp(start, "%PDF", 4) == 0) {
        process = start_pdftotext(path);
    }
    if (!entries && !process) {
        return NULL;
    }

    FsearchDocument *self = g_new0(FsearchDocument, 1);
    self->text = g_string_new(NULL);
    self->fd = fd;
    self->entry_size = -1;
    if (entries) {
        self->entries = g_steal_pointer(&entries);
        self->compressed = g_malloc(BUFFER_SIZE);
        self->raw = g_malloc(BUFFER_SIZE);
        self->xml.tag = g_string_new(NULL);
        self->xml.entity = g_string_new(NULL);
    }
    else {
        self->process = g_steal_pointer(&process);
        self->end_time = g_get_monotonic_time() + PDF_TIME_LIMIT_SECONDS * G_TIME_SPAN_SECOND;
    }
    return self;
}

size_t
fsearch_document_read(FsearchDocument *self, void *buffer, size_t size, GCancellable *cancellable) {
    g_return_val_if_fail(self, 0);

    if (self->num_read >= MAX_TEXT_SIZE) {
        return 0;
    }
    size_t num_read = 0;
    if (self->process) {
        num_read = read_process(self->process, self->end_time, buffer, size, cancellable);
    }
    else {
        size_t num_raw = 0;
        while (self->text_pos == self->text->len) {
            g_string_truncate(self->text, 0);
            self->text_pos = 0;
            // There can also be far too much data without any text
            num_raw += BUFFER_SIZE;
            if (num_raw > MAX_TEXT_SIZE || g_cancellable_is_cancelled(cancellable) || !read_zip(self)) {
                return 0;
            }
        }
        num_read = MIN(size, self->text->len - self->text_pos);
        memcpy(buffer, self->text->str + self->text_pos, num_read);
        self->text_pos += num_read;
    }
    self->num_read += num_read;
    return num_read;
}

GBytes *
fsearch_document_render_page(const char *path, int size, GCancellable *cancellable) {
    g_return_val_if_fail(path, NULL);
    if (!has_extension(path, "pdf")) {
        return NULL;
    }

    g_autofree char *size_text = g_strdup_printf("%d", size);
    const char *arguments[] =
        {"pdftoppm", "-q", "-png", "-singlefile", "-f", "1", "-l", "1", "-scale-to", size_text, path, NULL};
    GSubprocess *process = start_program(path, arguments);
    if (!process) {
        return NULL;
    }
    const int64_t end_time = g_get_monotonic_time() + PDF_TIME_LIMIT_SECONDS * G_TIME_SPAN_SECOND;
    g_autoptr(GByteArray) image = g_byte_array_new();
    g_autofree uint8_t *buffer = g_malloc(BUFFER_SIZE);
    size_t num_read = 0;
    while (image->len < MAX_PAGE_SIZE
           && (num_read = read_process(process, end_time, buffer, BUFFER_SIZE, cancellable)) > 0) {
        g_byte_array_append(image, buffer, num_read);
    }
    finish_process(process);
    return image->len > 0 ? g_byte_array_free_to_bytes(g_steal_pointer(&image)) : NULL;
}

void
fsearch_document_free(FsearchDocument *self) {
    if (!self) {
        return;
    }
    g_clear_pointer(&self->process, finish_process);
    g_clear_pointer(&self->entries, g_array_unref);
    g_clear_object(&self->converter);
    g_clear_pointer(&self->compressed, g_free);
    g_clear_pointer(&self->raw, g_free);
    if (self->xml.tag) {
        g_string_free(g_steal_pointer(&self->xml.tag), TRUE);
        g_string_free(g_steal_pointer(&self->xml.entity), TRUE);
    }
    g_string_free(g_steal_pointer(&self->text), TRUE);
    g_free(self);
}
