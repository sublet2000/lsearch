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

#pragma once

#include <glib.h>
#include <stdbool.h>
#include <stdint.h>

G_BEGIN_DECLS

// What image and audio files say about themselves

typedef enum {
    // Images, in pixels and bits per pixel
    FSEARCH_MEDIA_WIDTH,
    FSEARCH_MEDIA_HEIGHT,
    FSEARCH_MEDIA_BIT_DEPTH,
    // Audio, the length is in seconds
    FSEARCH_MEDIA_LENGTH,
    FSEARCH_MEDIA_BITRATE,
    FSEARCH_MEDIA_TRACK,
    FSEARCH_MEDIA_YEAR,
    NUM_FSEARCH_MEDIA_NUMBERS,
} FsearchMediaNumber;

typedef enum {
    FSEARCH_MEDIA_TITLE,
    FSEARCH_MEDIA_ARTIST,
    FSEARCH_MEDIA_ALBUM,
    FSEARCH_MEDIA_GENRE,
    FSEARCH_MEDIA_COMMENT,
    NUM_FSEARCH_MEDIA_TEXTS,
} FsearchMediaText;

typedef struct {
    // 0 if it's not known
    int64_t numbers[NUM_FSEARCH_MEDIA_NUMBERS];
    // NULL if it's not known
    char *texts[NUM_FSEARCH_MEDIA_TEXTS];
} FsearchMediaInfo;

// Only reads the first few bytes, or wherever the size is stored in the format: PNG, JPEG, GIF, WebP, BMP, TIFF, HEIF,
// AVIF, and PSD
void
fsearch_media_info_read_image(FsearchMediaInfo *info, int fd);

// Does nothing if the program was built without TagLib or if the extension isn't one of an audio file
void
fsearch_media_info_read_audio(FsearchMediaInfo *info, const char *path);

void
fsearch_media_info_clear(FsearchMediaInfo *info);

G_END_DECLS
