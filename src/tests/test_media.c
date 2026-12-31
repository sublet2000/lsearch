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

#include "fsearch_media.h"

#include <config.h>
#include <fcntl.h>
#include <glib/gstdio.h>
#include <string.h>
#include <unistd.h>

typedef struct {
    char *dir;
} Fixture;

static void
set_up(Fixture *f, gconstpointer user_data) {
    f->dir = g_dir_make_tmp("lsearch-test-media-XXXXXX", NULL);
    g_assert_nonnull(f->dir);
}

static void
tear_down(Fixture *f, gconstpointer user_data) {
    g_assert_cmpint(g_rmdir(f->dir), ==, 0);
    g_free(f->dir);
}

static void
read_image(Fixture *f, FsearchMediaInfo *info, const void *data, size_t len) {
    g_autofree char *path = g_build_filename(f->dir, "image", NULL);
    g_assert_true(g_file_set_contents(path, data, (gssize)len, NULL));
    const int fd = g_open(path, O_RDONLY, 0);
    g_assert_cmpint(fd, >=, 0);
    fsearch_media_info_read_image(info, fd);
    close(fd);
    g_remove(path);
}

static void
test_images(Fixture *f, gconstpointer user_data) {
#define IMAGE(name, data, width, height, bit_depth) {name, data, sizeof(data) - 1, width, height, bit_depth}
    const struct {
        const char *name;
        const char *data;
        size_t len;
        int64_t width;
        int64_t height;
        int64_t bit_depth;
    } images[] = {
        IMAGE("png", "\x89PNG\r\n\x1A\n\0\0\0\rIHDR\0\0\x01\x2C\0\0\0\xC8\x08\x06\0\0\0", 300, 200, 32),
        // With a segment in front which has to be skipped, and a filler
        IMAGE("jpeg", "\xFF\xD8\xFF\xE0\0\x06JFIF\xFF\xFF\xC2\0\x11\x08\0\xC8\x01\x2C\x03\x01\x22", 300, 200, 24),
        // The image itself starts without a size
        IMAGE("broken jpeg", "\xFF\xD8\xFF\xDA\0\x06\0\0\0\0\xFF\xC0\0\x11\x08\0\xC8\x01\x2C\x03", 0, 0, 0),
        IMAGE("gif", "GIF89a\x2C\x01\xC8\0\xF7\0\0", 300, 200, 8),
        IMAGE("webp", "RIFF\0\0\0\0WEBPVP8 \0\0\0\0\0\0\0\x9D\x01\x2A\x2C\x01\xC8\0\0\0", 300, 200, 24),
        IMAGE("lossless webp", "RIFF\0\0\0\0WEBPVP8L\0\0\0\0\x2F\x2B\xC1\x31\x10\0\0\0\0\0\0\0", 300, 200, 32),
        IMAGE("extended webp", "RIFF\0\0\0\0WEBPVP8X\x0A\0\0\0\0\0\0\0\x2B\x01\0\xC7\0\0\0\0", 300, 200, 24),
        IMAGE("bmp", "BM\0\0\0\0\0\0\0\0\x36\0\0\0\x28\0\0\0\x2C\x01\0\0\x38\xFF\xFF\xFF\x01\0\x18\0\0\0", 300, 200, 24),
        IMAGE("tiff",
              "II*\0\x08\0\0\0\x03\0"
              "\0\x01\x03\0\x01\0\0\0\x2C\x01\0\0"
              "\x01\x01\x04\0\x01\0\0\0\xC8\0\0\0"
              "\x02\x01\x03\0\x01\0\0\0\x08\0\0\0",
              300,
              200,
              8),
        IMAGE("psd", "8BPS\0\x01\0\0\0\0\0\0\0\x03\0\0\0\xC8\0\0\x01\x2C\0\x08\0\x03\0\0\0\0", 300, 200, 24),
        IMAGE("avif",
              "\0\0\0\x18" "ftypavif\0\0\0\0mif1\0\0\0\0"
              "\0\0\0\x14ispe\0\0\0\0\0\0\0\x40\0\0\0\x20"
              "\0\0\0\x14ispe\0\0\0\0\0\0\x01\x2C\0\0\0\xC8",
              300,
              200,
              24),
        IMAGE("mp4", "\0\0\0\x18" "ftypisom\0\0\0\0mif1\0\0\0\0\0\0\0\x14ispe\0\0\0\0\0\0\0\x40\0\0\0\x20", 0, 0, 0),
        IMAGE("text", "BMW is a car, and this is a sentence about it", 0, 0, 0),
        IMAGE("empty", "", 0, 0, 0),
    };
    for (uint32_t i = 0; i < G_N_ELEMENTS(images); ++i) {
        g_test_message("%s", images[i].name);
        FsearchMediaInfo info = {};
        read_image(f, &info, images[i].data, images[i].len);
        g_assert_cmpint(info.numbers[FSEARCH_MEDIA_WIDTH], ==, images[i].width);
        g_assert_cmpint(info.numbers[FSEARCH_MEDIA_HEIGHT], ==, images[i].height);
        g_assert_cmpint(info.numbers[FSEARCH_MEDIA_BIT_DEPTH], ==, images[i].bit_depth);

        // Files can end anywhere
        for (size_t len = 0; len < images[i].len; ++len) {
            FsearchMediaInfo ignored = {};
            read_image(f, &ignored, images[i].data, len);
        }
    }
}

static void
append_number(GString *data, uint32_t number, uint32_t num_bytes) {
    for (uint32_t i = 0; i < num_bytes; ++i) {
        g_string_append_c(data, (gchar)(number >> (8 * i) & 0xFF));
    }
}

static void
append_info(GString *data, const char *id, const char *text) {
    const uint32_t len = strlen(text) + 1;
    g_string_append(data, id);
    append_number(data, len, 4);
    g_string_append_len(data, text, len);
    append_number(data, 0, len % 2);
}

static void
test_audio(Fixture *f, gconstpointer user_data) {
#ifndef HAVE_TAGLIB
    g_test_skip("built without TagLib");
#else
    g_autoptr(GString) tags = g_string_new("INFO");
    append_info(tags, "INAM", "The Title");
    append_info(tags, "IART", "Björk");
    append_info(tags, "IPRD", "The Album");
    append_info(tags, "IGNR", "Pop");
    append_info(tags, "ICMT", "Nothing");
    append_info(tags, "IPRT", "7");
    append_info(tags, "ICRD", "1997");

    // Three seconds of silence: one channel, 1000 samples per second, 8 bit
    const uint32_t num_samples = 3000;
    g_autoptr(GString) wave = g_string_new("RIFF");
    append_number(wave, 4 + 24 + 8 + num_samples + 8 + tags->len, 4);
    g_string_append(wave, "WAVEfmt ");
    append_number(wave, 16, 4);
    append_number(wave, 1, 2);
    append_number(wave, 1, 2);
    append_number(wave, 1000, 4);
    append_number(wave, 1000, 4);
    append_number(wave, 1, 2);
    append_number(wave, 8, 2);
    g_string_append(wave, "data");
    append_number(wave, num_samples, 4);
    for (uint32_t i = 0; i < num_samples; ++i) {
        append_number(wave, 128, 1);
    }
    g_string_append(wave, "LIST");
    append_number(wave, tags->len, 4);
    g_string_append_len(wave, tags->str, (gssize)tags->len);

    g_autofree char *path = g_build_filename(f->dir, "song.WAV", NULL);
    g_assert_true(g_file_set_contents(path, wave->str, (gssize)wave->len, NULL));
    FsearchMediaInfo info = {};
    fsearch_media_info_read_audio(&info, path);
    g_assert_cmpstr(info.texts[FSEARCH_MEDIA_TITLE], ==, "The Title");
    g_assert_cmpstr(info.texts[FSEARCH_MEDIA_ARTIST], ==, "Björk");
    g_assert_cmpstr(info.texts[FSEARCH_MEDIA_ALBUM], ==, "The Album");
    g_assert_cmpstr(info.texts[FSEARCH_MEDIA_GENRE], ==, "Pop");
    g_assert_cmpstr(info.texts[FSEARCH_MEDIA_COMMENT], ==, "Nothing");
    g_assert_cmpint(info.numbers[FSEARCH_MEDIA_TRACK], ==, 7);
    g_assert_cmpint(info.numbers[FSEARCH_MEDIA_YEAR], ==, 1997);
    g_assert_cmpint(info.numbers[FSEARCH_MEDIA_LENGTH], ==, 3);
    g_assert_cmpint(info.numbers[FSEARCH_MEDIA_BITRATE], ==, 8);
    fsearch_media_info_clear(&info);
    g_assert_null(info.texts[FSEARCH_MEDIA_TITLE]);
    g_remove(path);

    // Other files aren't even opened
    g_autofree char *text_path = g_build_filename(f->dir, "song.txt", NULL);
    g_assert_true(g_file_set_contents(text_path, wave->str, (gssize)wave->len, NULL));
    fsearch_media_info_read_audio(&info, text_path);
    g_assert_null(info.texts[FSEARCH_MEDIA_TITLE]);
    g_remove(text_path);
#endif
}

int
main(int argc, char *argv[]) {
    g_test_init(&argc, &argv, NULL);
    g_test_add("/FSearch/media/images", Fixture, NULL, set_up, test_images, tear_down);
    g_test_add("/FSearch/media/audio", Fixture, NULL, set_up, test_audio, tear_down);
    return g_test_run();
}
