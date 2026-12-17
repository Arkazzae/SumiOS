/* This runs inside the screen's own sending, between drawing a group and handing it to the panel,
 * where a group of 16 columns has 0.87 ms on the wire. So it reads each group where it lies, once
 * for the hash and at most twice more for the runs, and keeps nothing of it. */
#include "portal/screen.h"

#include <string.h>

enum { ROWS = PORTAL_SCREEN_ROWS, STRIDE = PORTAL_SCREEN_STRIDE, UNIT = PORTAL_SCREEN_UNIT };

/* Pixel i of the sequence a message has, column after column, skipping the pixel outside the
 * glass at the end of each column. */
static inline uint16_t pixel(const uint16_t *pixels, size_t i)
{
    return pixels[i + i / ROWS];
}

static void raw(uint8_t *o, int n, const uint16_t *pixels)
{
    for (int c = 0; c < n; c++, o += ROWS * 2) {
        const uint16_t *column = pixels + (size_t)c * STRIDE;
#if __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
        memcpy(o, column, ROWS * 2);
#else
        for (int r = 0; r < ROWS; r++) {
            o[2 * r] = (uint8_t)column[r];
            o[2 * r + 1] = (uint8_t)(column[r] >> 8);
        }
#endif
    }
}

/* Writes the runs into `o` up to `end`. Returns where they end, or NULL when they would not be
 * shorter than the raw pixels. A pixel that repeats is a run however short: two of them take 3
 * bytes as a run and 4 as literals, and the control byte a literal saves is paid back by the next
 * literal. */
static uint8_t *runs(uint8_t *o, uint8_t *end, size_t total, const uint16_t *pixels)
{
    uint8_t *literal = NULL; /* The control byte of the literals being written. */
    for (size_t i = 0; i < total;) {
        uint16_t p = pixel(pixels, i);
        size_t r = 1;
        while (r < 129 && i + r < total && pixel(pixels, i + r) == p)
            r++;
        if (r >= 2) {
            if (end - o <= 3)
                return NULL;
            *o++ = (uint8_t)(126 + r);
            literal = NULL;
        } else if (!literal || *literal == 127) {
            if (end - o <= 3)
                return NULL;
            literal = o++;
            *literal = 0;
        } else {
            if (end - o <= 2)
                return NULL;
            ++*literal;
        }
        *o++ = (uint8_t)p;
        *o++ = (uint8_t)(p >> 8);
        i += r;
    }
    return o;
}

size_t portal_screen_group(uint8_t *out, int x, int n, const uint16_t *pixels)
{
    if (x < 0 || n < 1 || n > PORTAL_SCREEN_GROUP || x + n > PORTAL_SCREEN_W)
        return 0;
    size_t total = (size_t)n * ROWS, size = PORTAL_SCREEN_SIZE(n);
    out[0] = 1;
    out[1] = (uint8_t)x;
    out[2] = (uint8_t)n;
    uint8_t *end = runs(out + PORTAL_SCREEN_HEAD, out + size, total, pixels);
    if (end) {
        out[3] = PORTAL_SCREEN_RUNS;
        return (size_t)(end - out);
    }
    out[3] = PORTAL_SCREEN_RAW;
    raw(out + PORTAL_SCREEN_HEAD, n, pixels);
    return size;
}

/* --- What changed --- */

/* The steps of MurmurHash3 over two pixels at a time. */
static inline uint32_t mix(uint32_t h, uint32_t k)
{
    k *= 0xcc9e2d51u;
    k = k << 15 | k >> 17;
    k *= 0x1b873593u;
    h ^= k;
    h = h << 13 | h >> 19;
    return h * 5 + 0xe6546b64u;
}

static uint32_t unit_hash(const uint16_t *pixels)
{
    uint32_t h = 0;
    for (int c = 0; c < UNIT; c++) {
        const uint16_t *p = pixels + c * STRIDE;
        for (int r = 0; r + 1 < ROWS; r += 2)
            h = mix(h, p[r] | (uint32_t)p[r + 1] << 16);
        h = mix(h, p[ROWS - 1]);
    }
    h ^= h >> 16;
    h *= 0x85ebca6bu;
    h ^= h >> 13;
    h *= 0xc2b2ae35u;
    return h ^ h >> 16;
}

void portal_tracker_forget(portal_tracker_t *t, int x, int n)
{
    if (x < 0)
        n += x, x = 0;
    if (x + n > PORTAL_SCREEN_W)
        n = PORTAL_SCREEN_W - x;
    for (int u = x / UNIT; n > 0 && u * UNIT < x + n; u++)
        t->known &= ~(1u << u);
}

bool portal_tracker_changed(portal_tracker_t *t, int x, int n, const uint16_t *pixels, int *from,
                            int *count)
{
    if (x < 0 || n < 1 || n > PORTAL_SCREEN_GROUP || x + n > PORTAL_SCREEN_W)
        return false;
    int first = -1, last = -1;
    for (int u = x / UNIT; u * UNIT < x + n; u++) {
        int u0 = u * UNIT, u1 = u0 + UNIT;
        int c0 = u0 > x ? u0 : x, c1 = u1 < x + n ? u1 : x + n;
        bool changed = true;
        if (c0 == u0 && c1 == u1) {
            uint32_t h = unit_hash(pixels + (size_t)(u0 - x) * STRIDE);
            changed = !(t->known >> u & 1) || t->hash[u] != h;
            t->hash[u] = h;
            t->known |= 1u << u;
        } else {
            t->known &= ~(1u << u);
        }
        if (changed) {
            if (first < 0)
                first = c0;
            last = c1;
        }
    }
    if (first < 0)
        return false;
    *from = first;
    *count = last - first;
    return true;
}
