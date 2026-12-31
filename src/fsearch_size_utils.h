#pragma once

#include <stdbool.h>
#include <stdint.h>

// Names for ranges of sizes, e.g. "large". The end isn't part of the range.
bool
fsearch_size_parse_constant(const char *str, int64_t *size_out, int64_t *size_end_out);

bool
fsearch_size_parse(const char *str, int64_t *size_out, int64_t *size_end_out);