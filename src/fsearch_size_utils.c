#include "fsearch_size_utils.h"

#include <glib.h>
#include <stdlib.h>

// Same limits as Everything
static const struct {
    const char *name;
    int64_t start;
    int64_t end;
} size_constants[] = {
    {"empty", 0, 1},
    {"tiny", 1, 10 * 1000 + 1},
    {"small", 10 * 1000 + 1, 100 * 1000 + 1},
    {"medium", 100 * 1000 + 1, 1000 * 1000 + 1},
    {"large", 1000 * 1000 + 1, 16 * 1000 * 1000 + 1},
    {"huge", 16 * 1000 * 1000 + 1, 128 * 1000 * 1000 + 1},
    {"gigantic", 128 * 1000 * 1000 + 1, INT64_MAX},
};

bool
fsearch_size_parse_constant(const char *str, int64_t *size_out, int64_t *size_end_out) {
    g_assert(str);
    for (uint32_t i = 0; i < G_N_ELEMENTS(size_constants); ++i) {
        if (g_ascii_strcasecmp(str, size_constants[i].name) == 0) {
            if (size_out) {
                *size_out = size_constants[i].start;
            }
            if (size_end_out) {
                *size_end_out = size_constants[i].end;
            }
            return true;
        }
    }
    return false;
}

bool
fsearch_size_parse(const char *str, int64_t *size_out, int64_t *size_end_out) {
    g_assert(str);

    if (fsearch_size_parse_constant(str, size_out, size_end_out)) {
        return true;
    }

    char *size_suffix = NULL;
    int64_t size = strtoll(str, &size_suffix, 10);
    if (size_suffix == str) {
        return false;
    }

    int64_t plus = 0;
    int64_t factor = 1;
    if (size_suffix && *size_suffix != '\0') {
        switch (*size_suffix) {
        case 'k':
        case 'K':
            factor = 1000;
            plus = 1000 - 50 - 1;
            break;
        case 'm':
        case 'M':
            factor = 1000 * 1000;
            plus = 1000 * (1000 - 50) - 1;
            break;
        case 'g':
        case 'G':
            factor = 1000 * 1000 * 1000;
            plus = 1000 * 1000 * (1000 - 50) - 1;
            break;
        case 't':
        case 'T':
            factor = (int64_t)1000 * 1000 * 1000 * 1000;
            plus = (int64_t)1000 * 1000 * 1000 * (1000 - 50) - 1;
            break;
        default:
            goto out;
        }
        size_suffix++;

        switch (*size_suffix) {
        case 'b':
        case 'B':
            size_suffix++;
            break;
        default:
            goto out;
        }
    }
out:
    if (size_suffix && size_suffix[0] != '\0') {
        return false;
    }
    // Nothing is that big
    if (__builtin_mul_overflow(size, factor, &size) || size > INT64_MAX - plus) {
        size = INT64_MAX - plus;
    }
    if (size_end_out) {
        *size_end_out = size + plus;
    }
    if (size_out) {
        *size_out = size;
    }
    return true;
}