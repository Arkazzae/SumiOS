/* One character of UTF-8, for paths and JSON. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* The character at `p`, one of `n` bytes: returns how many bytes it takes and sets `code`, or
 * returns 0 for bytes that are not UTF-8 and sets `bad` to how many of them belong together as the
 * start of one, at least 1. Overlong forms, surrogates and anything past U+10FFFF are not UTF-8. */
static inline size_t utf8_next(const uint8_t *p, size_t n, uint32_t *code, size_t *bad)
{
    uint8_t c = p[0];
    if (c < 0x80) {
        *code = c;
        return 1;
    }
    size_t len;
    uint8_t low = 0x80, high = 0xbf; /* Of the second byte. */
    if (c >= 0xc2 && c <= 0xdf) {
        len = 2;
    } else if (c >= 0xe0 && c <= 0xef) {
        len = 3;
        if (c == 0xe0)
            low = 0xa0;
        else if (c == 0xed)
            high = 0x9f;
    } else if (c >= 0xf0 && c <= 0xf4) {
        len = 4;
        if (c == 0xf0)
            low = 0x90;
        else if (c == 0xf4)
            high = 0x8f;
    } else {
        *bad = 1;
        return 0;
    }
    uint32_t v = c & (0x7f >> len);
    for (size_t i = 1; i < len; i++) {
        uint8_t lo = i == 1 ? low : 0x80, hi = i == 1 ? high : 0xbf;
        if (i >= n || p[i] < lo || p[i] > hi) {
            *bad = i;
            return 0;
        }
        v = v << 6 | (p[i] & 0x3f);
    }
    *code = v;
    return len;
}
