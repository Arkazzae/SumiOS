#include "find.h"

#include <string.h>

#include "gfx/text.h"

/* The letters from U+00C0 on, in lower case and without marks: 65 bytes. */
static const char latin1[] = "aaaaaaaceeeeiiiidnooooo*ouuuuytsaaaaaaaceeeeiiiidnooooo/ouuuuyty";

/* Ą ą Ć ć Ę ę Ł ł Ń ń Ś ś Ź ź Ż ż, and what they compare as: 32 + 17 bytes. */
static const uint16_t polish[16] = {0x104, 0x105, 0x106, 0x107, 0x118, 0x119, 0x141, 0x142,
                                    0x143, 0x144, 0x15a, 0x15b, 0x179, 0x17a, 0x17b, 0x17c};
static const char plain[] = "aacceellnnsszzzz";

/* Anything else outside ASCII/Latin/Cyrillic becomes DEL, which nobody types. */
static uint16_t fold(uint32_t c)
{
    if (c >= 'A' && c <= 'Z')
        return (uint16_t)(c + 'a' - 'A');
    if (c < 128)
        return (uint16_t)c;
    if (c >= 0xc0 && c <= 0xff)
        return (uint8_t)latin1[c - 0xc0];
    for (int i = 0; i < 16; i++)
        if (polish[i] == c)
            return (uint8_t)plain[i];
    if (c == 0x401 || c == 0x451)
        return 0x435; /* Ё and ё compare as е */
    if (c >= 0x410 && c <= 0x42f)
        return (uint16_t)(c + 0x20);
    if (c >= 0x430 && c <= 0x44f)
        return (uint16_t)c;
    return 127;
}

static size_t folded(const char *name, uint16_t *out)
{
    const char *end = name + strlen(name);
    size_t n = 0;
    while (n < FIND_NAME_MAX && name < end)
        out[n++] = fold(gfx_utf8(&name, end));
    return n;
}

static int letter(uint16_t c)
{
    return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || (c >= 0x400 && c != 0xffff) ||
           c == 127;
}

int find_match(const char *name, const char *typed)
{
    uint16_t f[FIND_NAME_MAX], t[FIND_NAME_MAX];
    size_t n = folded(name, f), len = folded(typed, t);
    int found = -1;
    for (size_t i = 0; len && i + len <= n; i++) {
        size_t k = 0;
        while (k < len && f[i + k] == t[k])
            k++;
        if (k != len)
            continue;
        if (i == 0 || !letter(f[i - 1]))
            return 0;
        found = 1;
    }
    return found;
}

bool find_starts(const char *name, const char *typed)
{
    uint16_t f[FIND_NAME_MAX], t[FIND_NAME_MAX];
    size_t n = folded(name, f), len = folded(typed, t);
    if (len > n)
        return false;
    for (size_t i = 0; i < len; i++)
        if (f[i] != t[i])
            return false;
    return true;
}

int find_order(const char *a, const char *b)
{
    const char *a_end = a + strlen(a), *b_end = b + strlen(b);
    for (;;) {
        int x = a < a_end ? fold(gfx_utf8(&a, a_end)) : -1;
        int y = b < b_end ? fold(gfx_utf8(&b, b_end)) : -1;
        if (x != y || x < 0)
            return x - y;
    }
}

static int least(int a, int b)
{
    return a < b ? a : b;
}

int find_distance(const char *name, const char *typed)
{
    /* Rows for the typed text, columns for the name. Three rows are kept for the swaps. */
    uint16_t f[FIND_NAME_MAX], t[FIND_NAME_MAX];
    size_t n = folded(name, f), len = folded(typed, t);
    unsigned char d[3][FIND_NAME_MAX + 1];
    for (size_t j = 0; j <= n; j++)
        d[0][j] = (unsigned char)j;
    for (size_t i = 1; i <= len; i++) {
        unsigned char *row = d[i % 3], *up = d[(i - 1) % 3], *up2 = d[(i + 1) % 3];
        row[0] = (unsigned char)i;
        for (size_t j = 1; j <= n; j++) {
            int v = least(least(up[j] + 1, row[j - 1] + 1), up[j - 1] + (t[i - 1] != f[j - 1]));
            if (i > 1 && j > 1 && t[i - 1] == f[j - 2] && t[i - 2] == f[j - 1])
                v = least(v, up2[j - 2] + 1);
            row[j] = (unsigned char)v;
        }
    }
    int best = 255;
    for (size_t j = 0; j <= n; j++)
        best = least(best, d[len % 3][j]);
    return best;
}

size_t find_skip(const char *name, const char *typed)
{
    const char *p = name, *end = name + strlen(name), *q = typed,
               *typed_end = typed + strlen(typed);
    while (gfx_utf8(&q, typed_end) && gfx_utf8(&p, end))
        ;
    return (size_t)(p - name);
}
