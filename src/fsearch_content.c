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

#define G_LOG_DOMAIN "fsearch-content"

#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include "fsearch_content.h"
#include "fsearch_document.h"

#define PCRE2_CODE_UNIT_WIDTH 8

#include <errno.h>
#include <fcntl.h>
#include <pcre2.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

// That much is read at once
#define CHUNK_SIZE (1024 * 1024)
// That much text of a chunk is searched again together with the next one, to find what's at their border
#define OVERLAP_SIZE (64 * 1024)
// That much text around a match has to be known, because expressions can look at what's next to it
#define CONTEXT_SIZE 1024
// Files with a NUL byte in this part aren't text
#define BINARY_CHECK_SIZE (8 * 1024)

typedef enum {
    ENCODING_UNKNOWN,
    ENCODING_BINARY,
    ENCODING_UTF8,
    ENCODING_UTF16_LE,
    ENCODING_UTF16_BE,
    ENCODING_WINDOWS_1252,
} Encoding;

struct FsearchContentPattern {
    pcre2_code *regex;
    volatile gint ref_count;
};

struct FsearchContentReader {
    // What was read, but not converted yet
    uint8_t *raw;
    size_t raw_len;
    // UTF-8, but not necessarily valid
    GByteArray *text;

    pcre2_match_data *match_data;
    pcre2_match_context *match_context;
    pcre2_jit_stack *jit_stack;
};

// region Pattern
#define WORD_CHARACTERS "\\p{L}\\p{M}\\p{N}"
#define WORD_START "(?:(?<![" WORD_CHARACTERS "])|(?![" WORD_CHARACTERS "]))"
#define WORD_END "(?:(?![" WORD_CHARACTERS "])|(?<![" WORD_CHARACTERS "]))"

FsearchContentPattern *
fsearch_content_pattern_new(const char *term, FsearchQueryFlags flags) {
    g_return_val_if_fail(term, NULL);

    g_autofree char *escaped = flags & QUERY_FLAG_REGEX ? g_strdup(term) : g_regex_escape_string(term, -1);
    g_autofree char *regex_term = flags & QUERY_FLAG_WHOLE_WORD
                                    ? g_strdup_printf("%s(?:%s)%s", WORD_START, escaped, WORD_END)
                                    : g_steal_pointer(&escaped);

    uint32_t options = PCRE2_UTF | PCRE2_UCP | PCRE2_MULTILINE | (flags & QUERY_FLAG_MATCH_CASE ? 0 : PCRE2_CASELESS);
#ifdef PCRE2_MATCH_INVALID_UTF
    options |= PCRE2_MATCH_INVALID_UTF;
#endif

    int error_code = 0;
    PCRE2_SIZE error_offset = 0;
    pcre2_compile_context *context = pcre2_compile_context_create(NULL);
    pcre2_set_newline(context, PCRE2_NEWLINE_ANYCRLF);
    pcre2_code *regex =
        pcre2_compile((PCRE2_SPTR)regex_term, PCRE2_ZERO_TERMINATED, options, &error_code, &error_offset, context);
    pcre2_compile_context_free(context);
    if (!regex) {
        g_debug("invalid expression, error %d at %zu", error_code, error_offset);
        return NULL;
    }
    if (pcre2_jit_compile(regex, PCRE2_JIT_COMPLETE) != 0) {
        g_debug("JIT compilation failed");
    }

    FsearchContentPattern *pattern = g_new0(FsearchContentPattern, 1);
    pattern->regex = regex;
    pattern->ref_count = 1;
    return pattern;
}

bool
fsearch_content_pattern_matches_text(FsearchContentPattern *pattern, const char *text) {
    g_return_val_if_fail(pattern, false);
    g_return_val_if_fail(text, false);

    pcre2_match_data *match_data = pcre2_match_data_create(1, NULL);
    const int res = pcre2_match(pattern->regex, (PCRE2_SPTR)text, strlen(text), 0, 0, match_data, NULL);
    pcre2_match_data_free(match_data);
    return res >= 0;
}

FsearchContentPattern *
fsearch_content_pattern_ref(FsearchContentPattern *pattern) {
    g_return_val_if_fail(pattern, NULL);
    g_atomic_int_inc(&pattern->ref_count);
    return pattern;
}

void
fsearch_content_pattern_unref(FsearchContentPattern *pattern) {
    if (pattern && g_atomic_int_dec_and_test(&pattern->ref_count)) {
        g_clear_pointer(&pattern->regex, pcre2_code_free);
        g_free(pattern);
    }
}
// endregion

// region Encodings
static bool
is_continuation_byte(uint8_t c) {
    return (c & 0xC0) == 0x80;
}

static Encoding
detect_encoding(const uint8_t *data, size_t len, size_t *bom_len) {
    *bom_len = 0;
    if (len >= 3 && memcmp(data, "\xEF\xBB\xBF", 3) == 0) {
        *bom_len = 3;
        return ENCODING_UTF8;
    }
    if (len >= 2 && memcmp(data, "\xFF\xFE", 2) == 0) {
        *bom_len = 2;
        return ENCODING_UTF16_LE;
    }
    if (len >= 2 && memcmp(data, "\xFE\xFF", 2) == 0) {
        *bom_len = 2;
        return ENCODING_UTF16_BE;
    }
    return memchr(data, '\0', MIN(len, BINARY_CHECK_SIZE)) ? ENCODING_BINARY : ENCODING_UTF8;
}

// Whether it's more likely that text which isn't valid UTF-8 has one byte per character. Characters can be cut in half at
// the start and at the end, unless that's also where the file starts or ends.
static bool
has_single_byte_characters(const uint8_t *data, size_t len, bool is_start, bool is_end) {
    for (uint32_t i = 0; !is_start && i < 3 && len > 0 && is_continuation_byte(*data); ++i) {
        data++;
        len--;
    }
    const char *pos = (const char *)data;
    const char *end = pos + len;
    size_t num_valid = 0;
    size_t num_invalid = 0;
    while (pos < end) {
        const char *invalid = NULL;
        g_utf8_validate(pos, end - pos, &invalid);
        for (; pos < invalid; ++pos) {
            // The first byte of each character
            num_valid += ((uint8_t)*pos >= 0xC0);
        }
        if (pos < end && (is_end || end - pos >= 4)) {
            num_invalid += ((uint8_t)*pos >= 0x80);
        }
        pos = pos < end ? pos + 1 : end;
    }
    return num_invalid > num_valid;
}

static const gunichar windows_1252[] = {
    0x20AC, 0x0081, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021, 0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0x008D,
    0x017D, 0x008F, 0x0090, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014, 0x02DC, 0x2122, 0x0161, 0x203A,
    0x0153, 0x009D, 0x017E, 0x0178,
};

static void
append_character(GByteArray *text, gunichar c) {
    char buffer[6];
    const gint len = g_unichar_to_utf8(c, buffer);
    g_byte_array_append(text, (const guint8 *)buffer, len);
}

static void
append_windows_1252(GByteArray *text, const uint8_t *data, size_t len) {
    size_t start = 0;
    for (size_t i = 0; i < len; ++i) {
        if (data[i] < 0x80) {
            continue;
        }
        g_byte_array_append(text, data + start, i - start);
        append_character(text, data[i] < 0xA0 ? windows_1252[data[i] - 0x80] : data[i]);
        start = i + 1;
    }
    g_byte_array_append(text, data + start, len - start);
}

// Returns how many bytes were converted, the rest is an incomplete character
static size_t
append_utf16(GByteArray *text, const uint8_t *data, size_t len, bool big_endian) {
    size_t pos = 0;
    while (pos + 2 <= len) {
        gunichar c = big_endian ? data[pos] << 8 | data[pos + 1] : data[pos + 1] << 8 | data[pos];
        size_t char_len = 2;
        if (c >= 0xD800 && c < 0xDC00) {
            if (pos + 4 > len) {
                break;
            }
            const gunichar low =
                big_endian ? data[pos + 2] << 8 | data[pos + 3] : data[pos + 3] << 8 | data[pos + 2];
            if (low >= 0xDC00 && low < 0xE000) {
                c = 0x10000 + ((c - 0xD800) << 10) + (low - 0xDC00);
                char_len = 4;
            }
        }
        append_character(text, c >= 0xD800 && c < 0xE000 ? 0xFFFD : c);
        pos += char_len;
    }
    return pos;
}
// endregion

// region Reader
FsearchContentReader *
fsearch_content_reader_new(void) {
    FsearchContentReader *reader = g_new0(FsearchContentReader, 1);
    reader->raw = g_malloc(CHUNK_SIZE);
    reader->text = g_byte_array_sized_new(CHUNK_SIZE + OVERLAP_SIZE);
    // Only the position of the whole match matters
    reader->match_data = pcre2_match_data_create(1, NULL);
    reader->match_context = pcre2_match_context_create(NULL);
    reader->jit_stack = pcre2_jit_stack_create(32 * 1024, 1024 * 1024, NULL);
    pcre2_jit_stack_assign(reader->match_context, NULL, reader->jit_stack);
    return reader;
}

void
fsearch_content_reader_free(FsearchContentReader *reader) {
    if (!reader) {
        return;
    }
    g_clear_pointer(&reader->raw, g_free);
    g_clear_pointer(&reader->text, g_byte_array_unref);
    g_clear_pointer(&reader->match_data, pcre2_match_data_free);
    g_clear_pointer(&reader->match_context, pcre2_match_context_free);
    g_clear_pointer(&reader->jit_stack, pcre2_jit_stack_free);
    g_free(reader);
}

static bool
text_contains(FsearchContentReader *reader, FsearchContentPattern *pattern, size_t start, size_t next_start, bool is_end) {
    const GByteArray *text = reader->text;
    // An empty array doesn't have to have data
    PCRE2_SPTR subject = text->len > 0 ? text->data : (PCRE2_SPTR) "";
    const int res = pcre2_match(pattern->regex,
                                subject,
                                text->len,
                                start,
                                is_end ? 0 : PCRE2_NOTEOL,
                                reader->match_data,
                                reader->match_context);
    if (res < 0) {
        return false;
    }
    const PCRE2_SIZE *offsets = pcre2_get_ovector_pointer(reader->match_data);
    // What follows can still change whether that's a match (e.g. the end of a word). It'll be found again with more text.
    return is_end || offsets[1] + CONTEXT_SIZE <= text->len || offsets[0] < next_start;
}

// Returns 0 at the end
static size_t
read_data(int fd, FsearchDocument *document, void *buffer, size_t size, GCancellable *cancellable) {
    if (document) {
        return fsearch_document_read(document, buffer, size, cancellable);
    }
    ssize_t res = 0;
    do {
        res = read(fd, buffer, size);
    } while (res < 0 && errno == EINTR);
    return MAX(res, 0);
}

// `document` is NULL if the file itself has the text
static void
search_fd(FsearchContentReader *reader,
          int fd,
          FsearchDocument *document,
          FsearchContentPattern **patterns,
          uint32_t num_patterns,
          bool *found,
          GCancellable *cancellable) {
    GByteArray *text = reader->text;
    g_byte_array_set_size(text, 0);
    reader->raw_len = 0;

    Encoding encoding = document ? ENCODING_UTF8 : ENCODING_UNKNOWN;
    int64_t num_read = 0;
    // Where to look for the start of the next match
    size_t start = 0;
    bool is_start = true;
    bool is_end = false;
    while (!is_end && !g_cancellable_is_cancelled(cancellable)) {
        // The first piece shows if it's worth to read more
        const size_t wanted = encoding == ENCODING_UNKNOWN ? BINARY_CHECK_SIZE : CHUNK_SIZE;
        while (reader->raw_len < wanted) {
            const size_t res =
                read_data(fd, document, reader->raw + reader->raw_len, wanted - reader->raw_len, cancellable);
            if (res == 0) {
                is_end = true;
                break;
            }
            reader->raw_len += res;
            num_read += (int64_t)res;
        }
        is_end = is_end || num_read >= FSEARCH_CONTENT_MAX_FILE_SIZE;

        size_t raw_start = 0;
        if (encoding == ENCODING_UNKNOWN) {
            encoding = detect_encoding(reader->raw, reader->raw_len, &raw_start);
            if (encoding == ENCODING_BINARY) {
                return;
            }
        }
        const uint8_t *raw = reader->raw + raw_start;
        const size_t raw_len = reader->raw_len - raw_start;
        size_t num_converted = raw_len;
        if (encoding == ENCODING_UTF8 && !document && !g_utf8_validate((const char *)raw, raw_len, NULL)
            && has_single_byte_characters(raw, raw_len, is_start, is_end)) {
            encoding = ENCODING_WINDOWS_1252;
        }
        if (encoding == ENCODING_UTF8) {
            g_byte_array_append(text, raw, raw_len);
        }
        else if (encoding == ENCODING_WINDOWS_1252) {
            append_windows_1252(text, raw, raw_len);
        }
        else {
            num_converted = append_utf16(text, raw, raw_len, encoding == ENCODING_UTF16_BE);
        }
        memmove(reader->raw, raw + num_converted, raw_len - num_converted);
        reader->raw_len = raw_len - num_converted;

        const size_t num_dropped = text->len > OVERLAP_SIZE ? text->len - OVERLAP_SIZE : 0;
        size_t next_start = start;
        if (num_dropped > 0) {
            next_start = num_dropped + CONTEXT_SIZE;
            while (next_start < text->len && is_continuation_byte(text->data[next_start])) {
                next_start++;
            }
        }
        bool found_all = true;
        for (uint32_t i = 0; i < num_patterns; ++i) {
            if (!found[i] && patterns[i]) {
                found[i] = text_contains(reader, patterns[i], start, next_start, is_end);
                found_all = found_all && found[i];
            }
        }
        if (found_all) {
            return;
        }
        if (num_dropped > 0) {
            g_byte_array_remove_range(text, 0, num_dropped);
        }
        start = next_start - num_dropped;
        is_start = false;
    }
}

int
fsearch_content_open_file(const char *path) {
    // Opening devices can have side effects
    struct stat info;
    if (lstat(path, &info) != 0 || !S_ISREG(info.st_mode) || info.st_size == 0) {
        return -1;
    }
    const int flags = O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK | O_NOCTTY;
    // Searching shouldn't change when files have been accessed, but that's only possible for own files
    int fd = open(path, flags | O_NOATIME);
    if (fd < 0 && errno == EPERM) {
        fd = open(path, flags);
    }
    // It could have been replaced in the meantime
    if (fd >= 0 && (fstat(fd, &info) != 0 || !S_ISREG(info.st_mode))) {
        close(fd);
        return -1;
    }
    return fd;
}

char *
fsearch_content_read_text(const char *path, size_t max_size, GCancellable *cancellable) {
    g_return_val_if_fail(path, NULL);

    const int fd = fsearch_content_open_file(path);
    if (fd < 0) {
        return NULL;
    }
    g_autoptr(FsearchDocument) document = fsearch_document_open(path, fd);
    g_autofree uint8_t *raw = g_malloc(max_size);
    size_t len = 0;
    size_t num_read = 0;
    while (len < max_size && !g_cancellable_is_cancelled(cancellable)
           && (num_read = read_data(fd, document, raw + len, max_size - len, cancellable)) > 0) {
        len += num_read;
    }
    close(fd);

    size_t start = 0;
    const Encoding encoding = document ? ENCODING_UTF8 : detect_encoding(raw, len, &start);
    if (encoding == ENCODING_BINARY || len == start) {
        return NULL;
    }
    g_autoptr(GByteArray) text = g_byte_array_new();
    if (encoding == ENCODING_UTF16_LE || encoding == ENCODING_UTF16_BE) {
        append_utf16(text, raw + start, len - start, encoding == ENCODING_UTF16_BE);
    }
    else if (!document && !g_utf8_validate((const char *)raw + start, (gssize)(len - start), NULL)
             && has_single_byte_characters(raw + start, len - start, true, len < max_size)) {
        append_windows_1252(text, raw + start, len - start);
    }
    else {
        g_byte_array_append(text, raw + start, len - start);
    }
    // The last character can be cut off
    for (guint i = 1; len == max_size && i <= MIN(3, text->len); ++i) {
        if (g_utf8_get_char_validated((const char *)text->data + text->len - i, i) == (gunichar)-2) {
            g_byte_array_set_size(text, text->len - i);
            break;
        }
    }
    // Everything behind them would be missing
    for (guint i = 0; i < text->len; ++i) {
        if (text->data[i] == '\0') {
            text->data[i] = ' ';
        }
    }
    return g_utf8_make_valid((const char *)text->data, text->len);
}

void
fsearch_content_reader_search(FsearchContentReader *reader,
                              const char *path,
                              FsearchContentPattern **patterns,
                              uint32_t num_patterns,
                              bool *found,
                              GCancellable *cancellable) {
    g_return_if_fail(reader);
    g_return_if_fail(path);

    memset(found, 0, num_patterns * sizeof(bool));
    const int fd = fsearch_content_open_file(path);
    if (fd >= 0) {
        g_autoptr(FsearchDocument) document = fsearch_document_open(path, fd);
        search_fd(reader, fd, document, patterns, num_patterns, found, cancellable);
        close(fd);
    }
}
// endregion
