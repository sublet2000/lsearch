#include "fsearch_utf.h"

#include <glib.h>
#include <locale.h>
#include <stdlib.h>
#include <string.h>

#include <unicode/uchar.h>
#include <unicode/ustring.h>

void
fsearch_utf_builder_init(FsearchUtfBuilder *builder, int32_t str_len) {
    g_return_if_fail(builder);

    builder->initialized = true;

    builder->fold_options = U_FOLD_CASE_DEFAULT;
    const char *current_locale = setlocale(LC_CTYPE, NULL);
    if (current_locale && (!strncmp(current_locale, "tr", 2) || !strncmp(current_locale, "az", 2))) {
        // Use special case mapping for Turkic languages
        builder->fold_options = U_FOLD_CASE_EXCLUDE_SPECIAL_I;
    }

    UErrorCode status = U_ZERO_ERROR;
    builder->case_map = ucasemap_open(current_locale, builder->fold_options, &status);
    g_assert(U_SUCCESS(status));

    builder->normalizer = unorm2_getNFDInstance(&status);
    g_assert(U_SUCCESS(status));

    builder->string_utf8_is_folded = false;
    builder->string_is_folded_and_normalized = false;
    // Ensure there's enough space, since case-folded strings may grow in size.
    builder->num_characters = 4 * str_len;
    builder->string_utf8_folded = calloc(builder->num_characters, sizeof(char));
    builder->string_utf8_folded_len = 0;
    builder->string_folded = calloc(builder->num_characters, sizeof(UChar));
    builder->string_folded_len = 0;
    builder->string_normalized_folded = calloc(builder->num_characters, sizeof(UChar));
    builder->string_normalized_folded_len = 0;
}

void
fsearch_utf_builder_clear(FsearchUtfBuilder *builder) {
    if (!builder) {
        return;
    }
    builder->initialized = false;
    g_clear_pointer(&builder->case_map, ucasemap_close);
    g_clear_pointer(&builder->string_utf8_folded, free);
    g_clear_pointer(&builder->string_folded, free);
    g_clear_pointer(&builder->string_normalized_folded, free);
}

bool
fsearch_utf_fold_case_utf8(UCaseMap *case_map, FsearchUtfBuilder *builder, const char *string) {
    if (!builder || !builder->initialized) {
        return false;
    }

    UErrorCode status = U_ZERO_ERROR;

    // first perform case folding (this can be done while our string is still in UTF8 form)
    builder->string_utf8_folded_len =
        ucasemap_utf8FoldCase(case_map, builder->string_utf8_folded, builder->num_characters, string, -1, &status);
    if (G_UNLIKELY(U_FAILURE(status))) {
        return false;
    }
    builder->string_utf8_is_folded = true;
    builder->string_is_folded_and_normalized = false;

    return true;
}

bool
fsearch_utf_builder_normalize_and_fold_case(FsearchUtfBuilder *builder,
                                            const char *string) {
    g_assert(builder);
    if (!builder->initialized) {
        goto fail;
    }

    UErrorCode status = U_ZERO_ERROR;

    // first perform case folding (this can be done while our string is still in UTF8 form)
    builder->string_utf8_folded_len =
        ucasemap_utf8FoldCase(builder->case_map,
                              builder->string_utf8_folded,
                              builder->num_characters,
                              string,
                              -1,
                              &status);
    if (G_UNLIKELY(U_FAILURE(status))) {
        goto fail;
    }
    builder->string_utf8_is_folded = true;

    // then convert folded UTF8 string to UTF16 for normalizer
    u_strFromUTF8(builder->string_folded,
                  builder->num_characters,
                  &builder->string_folded_len,
                  builder->string_utf8_folded,
                  builder->string_utf8_folded_len,
                  &status);
    if (G_UNLIKELY(U_FAILURE(status))) {
        goto fail;
    }

    // check how much of the string needs to be normalized (if anything at all)
    const int32_t span_end =
        unorm2_spanQuickCheckYes(builder->normalizer, builder->string_folded, builder->string_folded_len, &status);
    if (G_UNLIKELY(U_FAILURE(status))) {
        goto fail;
    }

    if (G_LIKELY(span_end == builder->string_folded_len)) {
        // the string is already normalized
        // this should be the most common case and fortunately is the quickest (simple memcpy)
        memcpy(builder->string_normalized_folded, builder->string_folded, span_end * sizeof(UChar));
        builder->string_normalized_folded_len = builder->string_folded_len;
    }
    else if (span_end < builder->string_folded_len) {
        // the string isn't fully normalized
        // normalize everything after string_folded + span_end
        u_strncpy(builder->string_normalized_folded, builder->string_folded, span_end);
        builder->string_normalized_folded_len = unorm2_normalizeSecondAndAppend(builder->normalizer,
            builder->string_normalized_folded,
            span_end,
            builder->num_characters,
            builder->string_folded + span_end,
            builder->string_folded_len - span_end,
            &status);
        if (G_UNLIKELY(U_FAILURE(status))) {
            goto fail;
        }
    }
    else {
        // span_end is reported to be after string_folded_len, there's likely a bug in our code
        g_assert_not_reached();
    }

    builder->string_is_folded_and_normalized = true;
    return true;

fail:
    builder->string_utf8_folded_len = 0;
    builder->string_folded_len = 0;
    builder->string_normalized_folded_len = 0;
    builder->string_is_folded_and_normalized = false;
    builder->string_utf8_is_folded = false;
    return false;
}

static bool
is_accent(UChar32 c) {
    const uint8_t combining_class = u_getCombiningClass(c);
    // 1: overlays, 10-35: Hebrew and Arabic vowel signs, 200-240: everything attached to, above or below a letter
    return combining_class == 1 || (combining_class >= 10 && combining_class <= 35)
        || (combining_class >= 200 && combining_class <= 240);
}

static gunichar
get_base_letter(gunichar c) {
    // The stroke of these letters isn't a separate character for Unicode
    switch (c) {
    case 0x00D8: // Ø
        return 'O';
    case 0x00F8: // ø
        return 'o';
    case 0x0110: // Đ
        return 'D';
    case 0x0111: // đ
        return 'd';
    case 0x0126: // Ħ
        return 'H';
    case 0x0127: // ħ
        return 'h';
    case 0x0141: // Ł
        return 'L';
    case 0x0142: // ł
        return 'l';
    case 0x0166: // Ŧ
        return 'T';
    case 0x0167: // ŧ
        return 't';
    default:
        return c;
    }
}

void
fsearch_utf_remove_accents(const char *string, GString *out, GArray *offsets) {
    g_assert(string);
    g_assert(out);

    UErrorCode status = U_ZERO_ERROR;
    const UNormalizer2 *normalizer = unorm2_getNFDInstance(&status);
    g_assert(U_SUCCESS(status));

    g_string_truncate(out, 0);
    if (offsets) {
        g_array_set_size(offsets, 0);
    }

    const char *s = string;
    while (*s != '\0') {
        const gsize old_len = out->len;
        const uint32_t offset = s - string;

        const gunichar c = g_utf8_get_char_validated(s, -1);
        if (c < 0x80 || c == (gunichar)-1 || c == (gunichar)-2) {
            // ASCII, or not valid UTF-8 which is possible in file names
            g_string_append_c(out, *s++);
        }
        else {
            s = g_utf8_next_char(s);

            UChar decomposed[32];
            const int32_t len =
                unorm2_getDecomposition(normalizer, (UChar32)c, decomposed, G_N_ELEMENTS(decomposed), &status);
            if (len < 0 || U_FAILURE(status)) {
                status = U_ZERO_ERROR;
                if (!is_accent((UChar32)c)) {
                    g_string_append_unichar(out, get_base_letter(c));
                }
            }
            else {
                bool has_accent = false;
                for (int32_t i = 0; i < len;) {
                    UChar32 part = 0;
                    U16_NEXT(decomposed, i, len, part);
                    if (is_accent(part)) {
                        has_accent = true;
                    }
                    else {
                        g_string_append_unichar(out, get_base_letter((gunichar)part));
                    }
                }
                if (!has_accent) {
                    // It consists of other parts (e.g. Korean syllables), leave it alone
                    g_string_truncate(out, old_len);
                    g_string_append_unichar(out, c);
                }
            }
        }

        for (gsize i = old_len; offsets && i < out->len; ++i) {
            g_array_append_val(offsets, offset);
        }
    }
    if (offsets) {
        const uint32_t end = s - string;
        g_array_append_val(offsets, end);
    }
}
