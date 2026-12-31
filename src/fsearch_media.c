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

#define G_LOG_DOMAIN "fsearch-media"

#ifdef HAVE_CONFIG_H
#include <config.h>
#endif

#include "fsearch_media.h"

#include <string.h>
#include <unistd.h>

#ifdef HAVE_TAGLIB
#include <tag_c.h>
#endif

#define HEADER_SIZE 32
// HEIF files have a list of all images they consist of at their start
#define HEIF_HEADER_SIZE (64 * 1024)
#define MAX_JPEG_SEGMENTS 1000
#define MAX_TIFF_TAGS 1000

// region Images
static uint32_t
get_be16(const uint8_t *data) {
    return data[0] << 8 | data[1];
}

static uint32_t
get_be32(const uint8_t *data) {
    return get_be16(data) << 16 | get_be16(data + 2);
}

static uint32_t
get_le16(const uint8_t *data) {
    return data[1] << 8 | data[0];
}

static uint32_t
get_le24(const uint8_t *data) {
    return data[2] << 16 | get_le16(data);
}

static uint32_t
get_le32(const uint8_t *data) {
    return get_le16(data + 2) << 16 | get_le16(data);
}

static void
set_image(FsearchMediaInfo *info, uint32_t width, uint32_t height, uint32_t bit_depth) {
    info->numbers[FSEARCH_MEDIA_WIDTH] = width;
    info->numbers[FSEARCH_MEDIA_HEIGHT] = height;
    info->numbers[FSEARCH_MEDIA_BIT_DEPTH] = bit_depth;
}

static void
read_png(FsearchMediaInfo *info, const uint8_t *header) {
    static const uint8_t num_channels[] = {1, 0, 3, 1, 2, 0, 4};
    const uint8_t color_type = header[25];
    set_image(info,
              get_be32(header + 16),
              get_be32(header + 20),
              color_type < G_N_ELEMENTS(num_channels) ? header[24] * num_channels[color_type] : 0);
}

static void
read_jpeg(FsearchMediaInfo *info, int fd) {
    int64_t offset = 2;
    for (uint32_t i = 0; i < MAX_JPEG_SEGMENTS; ++i) {
        uint8_t segment[10];
        if (pread(fd, segment, sizeof(segment), offset) != sizeof(segment) || segment[0] != 0xFF) {
            return;
        }
        const uint8_t marker = segment[1];
        if (marker == 0xFF) {
            // Only there to fill space
            offset++;
            continue;
        }
        if (marker >= 0xC0 && marker <= 0xCF && marker != 0xC4 && marker != 0xC8 && marker != 0xCC) {
            set_image(info, get_be16(segment + 7), get_be16(segment + 5), 0);
            uint8_t num_channels = 0;
            if (pread(fd, &num_channels, 1, offset + 9) == 1) {
                info->numbers[FSEARCH_MEDIA_BIT_DEPTH] = segment[4] * num_channels;
            }
            return;
        }
        if (marker == 0xD9 || marker == 0xDA) {
            return;
        }
        offset += 2 + (int64_t)get_be16(segment + 2);
    }
}

static void
read_webp(FsearchMediaInfo *info, const uint8_t *header) {
    if (memcmp(header + 12, "VP8 ", 4) == 0) {
        set_image(info, get_le16(header + 26) & 0x3FFF, get_le16(header + 28) & 0x3FFF, 24);
    }
    else if (memcmp(header + 12, "VP8L", 4) == 0) {
        const uint32_t bits = get_le32(header + 21);
        set_image(info, (bits & 0x3FFF) + 1, (bits >> 14 & 0x3FFF) + 1, bits >> 28 & 1 ? 32 : 24);
    }
    else if (memcmp(header + 12, "VP8X", 4) == 0) {
        set_image(info, get_le24(header + 24) + 1, get_le24(header + 27) + 1, header[20] & 0x10 ? 32 : 24);
    }
}

static void
read_bmp(FsearchMediaInfo *info, const uint8_t *header) {
    if (get_le32(header + 14) == 12) {
        set_image(info, get_le16(header + 18), get_le16(header + 20), get_le16(header + 24));
        return;
    }
    // The height is negative if the first line is the top one
    const int32_t height = (int32_t)get_le32(header + 22);
    set_image(info, get_le32(header + 18), height < 0 ? -(uint32_t)height : (uint32_t)height, get_le16(header + 28));
}

static void
read_tiff(FsearchMediaInfo *info, int fd, const uint8_t *header) {
    const bool is_big_endian = header[0] == 'M';
    uint32_t (*get16)(const uint8_t *) = is_big_endian ? get_be16 : get_le16;
    uint32_t (*get32)(const uint8_t *) = is_big_endian ? get_be32 : get_le32;

    int64_t offset = get32(header + 4);
    uint8_t count[2];
    if (pread(fd, count, sizeof(count), offset) != sizeof(count)) {
        return;
    }
    offset += 2;
    uint32_t bits = 1;
    uint32_t num_channels = 1;
    for (uint32_t i = 0; i < MIN(get16(count), MAX_TIFF_TAGS); ++i, offset += 12) {
        uint8_t tag[12];
        if (pread(fd, tag, sizeof(tag), offset) != sizeof(tag)) {
            break;
        }
        const bool is_short = get16(tag + 2) == 3;
        const uint32_t value = is_short ? get16(tag + 8) : get32(tag + 8);
        switch (get16(tag)) {
        case 256:
            info->numbers[FSEARCH_MEDIA_WIDTH] = value;
            break;
        case 257:
            info->numbers[FSEARCH_MEDIA_HEIGHT] = value;
            break;
        case 258: {
            // More than two values are stored somewhere else. They're the same for all channels.
            uint8_t first[2];
            bits = get32(tag + 4) <= 2                                                ? value
                 : pread(fd, first, sizeof(first), get32(tag + 8)) == sizeof(first) ? get16(first)
                                                                                      : 0;
            break;
        }
        case 277:
            num_channels = value;
            break;
        default:
            break;
        }
    }
    info->numbers[FSEARCH_MEDIA_BIT_DEPTH] = (int64_t)bits * num_channels;
}

static void
read_heif(FsearchMediaInfo *info, int fd) {
    g_autofree uint8_t *data = g_malloc(HEIF_HEADER_SIZE);
    const ssize_t len = pread(fd, data, HEIF_HEADER_SIZE, 0);
    // The biggest one is the image itself, the others are its thumbnail or the tiles
    for (ssize_t i = 0; i + 16 <= len; ++i) {
        if (memcmp(data + i, "ispe", 4) == 0) {
            const int64_t width = get_be32(data + i + 8);
            const int64_t height = get_be32(data + i + 12);
            if (width * height > info->numbers[FSEARCH_MEDIA_WIDTH] * info->numbers[FSEARCH_MEDIA_HEIGHT]) {
                set_image(info, width, height, 24);
            }
        }
    }
}

static bool
is_heif_brand(const uint8_t *brand) {
    static const char *const brands[] = {"heic", "heix", "heim", "heis", "mif1", "msf1", "avif", "avis"};
    for (uint32_t i = 0; i < G_N_ELEMENTS(brands); ++i) {
        if (memcmp(brand, brands[i], 4) == 0) {
            return true;
        }
    }
    return false;
}

void
fsearch_media_info_read_image(FsearchMediaInfo *info, int fd) {
    g_return_if_fail(info);

    uint8_t header[HEADER_SIZE] = {};
    if (pread(fd, header, sizeof(header), 0) < 10) {
        return;
    }
    if (memcmp(header, "\x89PNG\r\n\x1A\n", 8) == 0) {
        read_png(info, header);
    }
    else if (memcmp(header, "\xFF\xD8\xFF", 3) == 0) {
        read_jpeg(info, fd);
    }
    else if (memcmp(header, "GIF8", 4) == 0) {
        set_image(info, get_le16(header + 6), get_le16(header + 8), (header[10] & 7) + 1);
    }
    else if (memcmp(header, "RIFF", 4) == 0 && memcmp(header + 8, "WEBP", 4) == 0) {
        read_webp(info, header);
    }
    else if (memcmp(header, "BM", 2) == 0 && get_le32(header + 6) == 0) {
        read_bmp(info, header);
    }
    else if (memcmp(header, "II*\0", 4) == 0 || memcmp(header, "MM\0*", 4) == 0) {
        read_tiff(info, fd, header);
    }
    else if (memcmp(header, "8BPS", 4) == 0) {
        set_image(info, get_be32(header + 18), get_be32(header + 14), get_be16(header + 22) * get_be16(header + 12));
    }
    else if (memcmp(header + 4, "ftyp", 4) == 0 && is_heif_brand(header + 8)) {
        read_heif(info, fd);
    }
}
// endregion

// region Audio
#ifdef HAVE_TAGLIB
static bool
is_audio(const char *path) {
    static const char *const extensions[] = {"mp3", "flac", "ogg", "oga", "opus", "m4a", "m4b", "mp4", "m4v", "aac", "wav", "aif",
                                             "aiff", "wma", "asf", "ape", "mpc", "wv", "tta", "spx", "dsf", "dff", "mka", "mkv", "webm"};
    const char *extension = strrchr(path, '.');
    for (uint32_t i = 0; extension && i < G_N_ELEMENTS(extensions); ++i) {
        if (g_ascii_strcasecmp(extension + 1, extensions[i]) == 0) {
            return true;
        }
    }
    return false;
}

static char *
steal_text(char *text) {
    char *copy = text && *text ? g_strdup(text) : NULL;
    taglib_free(text);
    return copy;
}
#endif

void
fsearch_media_info_read_audio(FsearchMediaInfo *info, const char *path) {
    g_return_if_fail(info);
    g_return_if_fail(path);

#ifdef HAVE_TAGLIB
    static gsize is_initialized = 0;
    if (g_once_init_enter(&is_initialized)) {
        // By default it keeps a list of all strings, which isn't safe with multiple threads
        taglib_set_string_management_enabled(0);
        g_once_init_leave(&is_initialized, 1);
    }
    TagLib_File *file = is_audio(path) ? taglib_file_new(path) : NULL;
    if (!file) {
        return;
    }
    const TagLib_Tag *tag = taglib_file_is_valid(file) ? taglib_file_tag(file) : NULL;
    if (tag) {
        info->texts[FSEARCH_MEDIA_TITLE] = steal_text(taglib_tag_title(tag));
        info->texts[FSEARCH_MEDIA_ARTIST] = steal_text(taglib_tag_artist(tag));
        info->texts[FSEARCH_MEDIA_ALBUM] = steal_text(taglib_tag_album(tag));
        info->texts[FSEARCH_MEDIA_GENRE] = steal_text(taglib_tag_genre(tag));
        info->texts[FSEARCH_MEDIA_COMMENT] = steal_text(taglib_tag_comment(tag));
        info->numbers[FSEARCH_MEDIA_TRACK] = taglib_tag_track(tag);
        info->numbers[FSEARCH_MEDIA_YEAR] = taglib_tag_year(tag);
    }
    const TagLib_AudioProperties *properties = taglib_file_is_valid(file) ? taglib_file_audioproperties(file) : NULL;
    if (properties) {
        info->numbers[FSEARCH_MEDIA_LENGTH] = taglib_audioproperties_length(properties);
        info->numbers[FSEARCH_MEDIA_BITRATE] = taglib_audioproperties_bitrate(properties);
    }
    taglib_file_free(file);
#endif
}
// endregion

void
fsearch_media_info_clear(FsearchMediaInfo *info) {
    for (uint32_t i = 0; i < NUM_FSEARCH_MEDIA_TEXTS; ++i) {
        g_clear_pointer(&info->texts[i], g_free);
    }
    memset(info, 0, sizeof(*info));
}
