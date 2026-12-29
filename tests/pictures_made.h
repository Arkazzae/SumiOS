/* Files that the tests of the pictures make themselves: kinds that tests/pictures does not have, and ones that
 * would take a careless decoder minutes. */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    uint8_t *data;
    uint32_t size, room;
    uint32_t bits; /* Of a JPEG, not yet written. */
    int left;
} made_t;

static inline void put(made_t *m, const void *data, uint32_t size)
{
    if (m->size + size > m->room) {
        m->room = 2 * (m->size + size);
        m->data = realloc(m->data, m->room);
    }
    if (size)
        memcpy(m->data + m->size, data, size);
    m->size += size;
}

static inline void put_byte(made_t *m, unsigned v)
{
    put(m, &(uint8_t){(uint8_t)v}, 1);
}

static inline void put_bytes(made_t *m, unsigned v, uint32_t times)
{
    while (times--)
        put_byte(m, v);
}

static inline void put_big(made_t *m, uint32_t v, int bytes)
{
    while (bytes--)
        put_byte(m, v >> 8 * bytes & 255);
}

static inline void put_little(made_t *m, uint32_t v, int bytes)
{
    for (; bytes--; v >>= 8)
        put_byte(m, v & 255);
}

/* --- JPEG: one value for each block --- */

static inline void put_bits(made_t *m, uint32_t v, int n)
{
    while (n--) {
        m->bits = m->bits << 1 | (v >> n & 1);
        if (++m->left == 8) {
            put_byte(m, m->bits & 255);
            if ((m->bits & 255) == 255)
                put_byte(m, 0);
            m->bits = 0;
            m->left = 0;
        }
    }
}

static inline void end_bits(made_t *m)
{
    while (m->left)
        put_bits(m, 1, 1);
}

static inline void put_marker(made_t *m, unsigned marker, uint32_t size)
{
    put_byte(m, 255);
    put_byte(m, marker);
    put_big(m, size + 2, 2);
}

/* `symbols` with codes of one length. */
static inline void put_codes(made_t *m, unsigned id, int length, const void *symbols, uint32_t count)
{
    put_marker(m, 0xC4, 17 + count);
    put_byte(m, id);
    for (int i = 1; i <= 16; i++)
        put_byte(m, i == length ? count : 0);
    put(m, symbols, count);
}

typedef struct {
    uint32_t w, h, parts, wide, high, interval; /* wide x high blocks of the first component in a unit. */
    const made_t *thumb;
} jpeg_make_t;

static inline void put_frame(made_t *m, const jpeg_make_t *k, unsigned marker)
{
    put_marker(m, 0xDB, 65);
    put_byte(m, 0);
    put_bytes(m, 8, 64);
    put_marker(m, marker, 6 + 3 * k->parts);
    put_byte(m, 8);
    put_big(m, k->h, 2);
    put_big(m, k->w, 2);
    put_byte(m, k->parts);
    for (unsigned i = 0; i < k->parts; i++)
        put(m, (uint8_t[]){(uint8_t)(i + 1), (uint8_t)(i ? 0x11 : k->wide << 4 | k->high), 0}, 3);
    put_codes(m, 0x00, 4, "\0\1\2\3\4\5\6\7\10", 9);
    put_codes(m, 0x10, 2, "\0\1\xF0", 3);
}

static inline void make_jpeg(made_t *m, jpeg_make_t k)
{
    uint32_t across = (k.w + 8 * k.wide - 1) / (8 * k.wide), down = (k.h + 8 * k.high - 1) / (8 * k.high), n = 0;
    int before[3] = {0};
    put_big(m, 0xFFD8, 2);
    if (k.thumb) {
        put_marker(m, 0xE1, 50 + k.thumb->size);
        put(m, "Exif\0\0II*\0\10\0\0\0\0\0\16\0\0\0\2\0", 22);
        for (unsigned i = 0; i < 2; i++) {
            put_little(m, 0x201 + i, 2);
            put_little(m, 4, 2);
            put_little(m, 1, 4);
            put_little(m, i ? k.thumb->size : 44, 4);
        }
        put_little(m, 0, 4);
        put(m, k.thumb->data, k.thumb->size);
    }
    put_frame(m, &k, 0xC0);
    if (k.interval) {
        put_marker(m, 0xDD, 2);
        put_big(m, k.interval, 2);
    }
    put_marker(m, 0xDA, 4 + 2 * k.parts);
    put_byte(m, k.parts);
    for (unsigned i = 0; i < k.parts; i++)
        put_big(m, (i + 1) << 8, 2);
    put(m, "\0\77\0", 3);
    for (uint32_t y = 0; y < down; y++)
        for (uint32_t x = 0; x < across; x++, n++) {
            if (k.interval && n && !(n % k.interval)) {
                end_bits(m);
                put_big(m, 0xFFD0 | (n / k.interval - 1) % 8, 2);
                memset(before, 0, sizeof before);
            }
            for (unsigned i = 0; i < k.parts; i++)
                for (unsigned b = 0; b < (i ? 1 : k.wide * k.high); b++) {
                    int v = (int)((x * 7 + y * 13 + b * 5 + i * 60) % 200) - 100, d = v - before[i], c = 0;
                    before[i] = v;
                    while (abs(d) >> c)
                        c++;
                    put_bits(m, (unsigned)c, 4);
                    put_bits(m, (unsigned)(d < 0 ? d + (1 << c) - 1 : d), c);
                    put_bits(m, 0, 2); /* The rest is 0. */
                }
        }
    end_bits(m);
    put_big(m, 0xFFD9, 2);
}

/* Grey and progressive. Behind the first scan `scans` more, each full of short values. */
static inline void make_scans(made_t *m, uint32_t w, uint32_t h, int scans, bool full)
{
    jpeg_make_t k = {w, h, 1, 1, 1, 0, NULL};
    uint32_t blocks = ((w + 7) / 8) * ((h + 7) / 8);
    put_big(m, 0xFFD8, 2);
    put_frame(m, &k, 0xC2);
    put_marker(m, 0xDA, 6);
    put(m, "\1\1\0\0\0\0", 6);
    for (uint32_t i = 0; i < blocks; i++)
        put_bits(m, 0, 4);
    end_bits(m);
    for (int s = 0; s < scans; s++) {
        put_marker(m, 0xDA, 6);
        put(m, "\1\1\0", 3);
        put_byte(m, full ? 1 : (unsigned)s % 63 + 1);
        put_byte(m, full ? 63 : (unsigned)s % 63 + 1);
        put_byte(m, 0);
        for (uint32_t i = 0; i < blocks; i++)
            for (int c = full ? 0 : 63; c < 64; c++)
                put_bits(m, full && c < 63 ? 2 : 0, full && c < 63 ? 3 : full ? 0 : 2);
        end_bits(m);
    }
    put_big(m, 0xFFD9, 2);
}

/* Colour, with a scan for each component. Their tables for quantization have a place of their own, or
 * all come in the same one, each in front of its scan. */
static inline void make_apart(made_t *m, uint32_t w, uint32_t h, bool one_place)
{
    uint32_t blocks = ((w + 7) / 8) * ((h + 7) / 8);
    put_big(m, 0xFFD8, 2);
    put_codes(m, 0x00, 4, "\0\1\2\3\4\5\6\7\10", 9);
    put_codes(m, 0x10, 2, "\0\1\xF0", 3);
    put_marker(m, 0xDB, one_place ? 65 : 3 * 65);
    for (unsigned i = 0; i < (one_place ? 1 : 3); i++) {
        put_byte(m, i);
        put_bytes(m, 16 >> i, 64);
    }
    put_marker(m, 0xC0, 15);
    put_byte(m, 8);
    put_big(m, h, 2);
    put_big(m, w, 2);
    put_byte(m, 3);
    for (unsigned i = 0; i < 3; i++)
        put(m, (uint8_t[]){(uint8_t)(i + 1), 0x11, (uint8_t)(one_place ? 0 : i)}, 3);
    for (unsigned i = 0; i < 3; i++) {
        int before = 0;
        if (one_place && i) {
            put_marker(m, 0xDB, 65);
            put_byte(m, 0);
            put_bytes(m, 16 >> i, 64);
        }
        put_marker(m, 0xDA, 6);
        put(m, (uint8_t[]){1, (uint8_t)(i + 1), 0, 0, 63, 0}, 6);
        for (uint32_t n = 0; n < blocks; n++) {
            int v = (int)((n * 7 + i * 60) % 60) - 30, d = v - before, c = 0;
            before = v;
            while (abs(d) >> c)
                c++;
            put_bits(m, (unsigned)c, 4);
            put_bits(m, (unsigned)(d < 0 ? d + (1 << c) - 1 : d), c);
            put_bits(m, 0, 2);
        }
        end_bits(m);
    }
    put_big(m, 0xFFD9, 2);
}

/* Grey and progressive, every block with the first value 3. Its last bit comes in the second scan.
 * Gives the place where that begins. */
static inline uint32_t make_late_bit(made_t *m, uint32_t w, uint32_t h, unsigned quant)
{
    jpeg_make_t k = {w, h, 1, 1, 1, 0, NULL};
    uint32_t blocks = ((w + 7) / 8) * ((h + 7) / 8);
    put_big(m, 0xFFD8, 2);
    put_frame(m, &k, 0xC2);
    m->data[7] = (uint8_t)quant;
    put_marker(m, 0xDA, 6);
    put(m, "\1\1\0\0\0\1", 6);
    for (uint32_t i = 0; i < blocks; i++)
        put_bits(m, i ? 0 : 3, i ? 4 : 5); /* 1 in the first block, then no difference. */
    end_bits(m);
    uint32_t second = m->size;
    put_marker(m, 0xDA, 6);
    put(m, "\1\1\0\0\0\x10", 6);
    for (uint32_t i = 0; i < blocks; i++)
        put_bits(m, 1, 1);
    end_bits(m);
    put_big(m, 0xFFD9, 2);
    return second;
}

/* --- PNG, with checksums that nobody reads --- */

static inline void put_chunk(made_t *m, const char *name, const void *data, uint32_t size)
{
    put_big(m, size, 4);
    put(m, name, 4);
    put(m, data, size);
    put_big(m, 0, 4);
}

static inline void put_png(made_t *m, uint32_t w, uint32_t h, unsigned depth, unsigned type, bool interlaced)
{
    put(m, "\x89PNG\r\n\x1a\n\0\0\0\15IHDR", 16);
    put_big(m, w, 4);
    put_big(m, h, 4);
    put(m, (uint8_t[]){(uint8_t)depth, (uint8_t)type, 0, 0, interlaced}, 5);
    put_big(m, 0, 4);
}

/* Without compression. `plain` leaves all pixels 0. `clear` adds what makes some transparent. */
static inline void make_png(made_t *m, uint32_t w, uint32_t h, unsigned depth, unsigned type, bool interlaced, bool clear,
                     bool plain)
{
    static const uint8_t passes[8][4] = {{0, 8, 0, 8}, {4, 8, 0, 8}, {0, 4, 4, 8}, {2, 4, 0, 4},
                                         {0, 2, 2, 4}, {1, 2, 0, 2}, {0, 1, 1, 2}, {0, 1, 0, 1}};
    static const uint8_t channels[7] = {1, 0, 3, 1, 2, 0, 4};
    made_t rows = {0}, z = {0};
    uint32_t noise = 5;
    for (int i = interlaced ? 0 : 7; i < (interlaced ? 7 : 8); i++) {
        const uint8_t *s = passes[i];
        if (w <= s[0])
            continue;
        uint32_t size = ((w - s[0] + s[1] - 1u) / s[1] * channels[type] * depth + 7) / 8;
        for (uint32_t y = s[2]; y < h; y += s[3]) {
            put_byte(&rows, plain ? 0 : y / s[3] % 5);
            for (uint32_t x = 0; x < size; x++) {
                noise = noise * 1103515245u + 12345;
                put_byte(&rows, plain ? 0 : noise >> 28 ? 7 : noise >> 16 & 255);
            }
        }
    }
    put(&z, "\x78\1", 2);
    for (uint32_t at = 0, n; at < rows.size; at += n) {
        n = rows.size - at < 60000 ? rows.size - at : 60000;
        put_byte(&z, at + n == rows.size);
        put_little(&z, n | (n ^ 0xFFFF) << 16, 4);
        put(&z, rows.data + at, n);
    }
    put_png(m, w, h, depth, type, interlaced);
    if (type == 3) {
        uint8_t palette[768];
        for (unsigned i = 0; i < sizeof palette; i++)
            palette[i] = (uint8_t)(i * 37);
        put_chunk(m, "PLTE", palette, depth == 8 ? 768 : 3u << depth);
    }
    if (clear)
        put_chunk(m, "tRNS", "\0\7\0\7\0\7", type == 2 ? 6 : 2);
    uint32_t half = z.size / 2;
    put_chunk(m, "IDAT", z.data, half);
    put_chunk(m, "IDAT", "", 0);
    put_chunk(m, "IDAT", z.data + half, z.size - half);
    put_chunk(m, "IEND", "", 0);
    free(rows.data);
    free(z.data);
}

/* --- BMP --- */

static inline void make_bmp(made_t *m, uint32_t w, uint32_t h, unsigned depth, bool top_down, const uint32_t *masks)
{
    uint32_t stride = (w * depth + 31) / 32 * 4, colours = depth <= 8 ? 1u << depth : 0;
    uint32_t data = 54 + (masks ? 12 : 0) + 4 * colours;
    put(m, "BM", 2);
    put_little(m, data + stride * h, 4);
    put_little(m, 0, 4);
    put_little(m, data, 4);
    put_little(m, 40, 4);
    put_little(m, w, 4);
    put_little(m, top_down ? 0u - h : h, 4);
    put_little(m, 1 | depth << 16, 4);
    put_little(m, masks ? 3 : 0, 4);
    put_bytes(m, 0, 20);
    for (int i = 0; masks && i < 3; i++)
        put_little(m, masks[i], 4);
    for (uint32_t i = 0; i < colours; i++)
        put_little(m, i * 0x3A5C7 & 0xFFFFFF, 4);
    for (uint32_t i = 0; i < stride * h; i++)
        put_byte(m, i * 31 / 7);
}

/* --- GIF: one colour in strings that grow --- */

static inline void make_gif(made_t *m, uint32_t w, uint32_t h)
{
    made_t z = {0};
    uint32_t held = 4, left = 3, size = 3; /* The first code clears the table. */
    put(m, "GIF89a", 6);
    put_little(m, w | h << 16, 4);
    put(m, "\x80\0\0\x10\x20\x30\xF0\xE0\xD0,\0\0\0\0", 14);
    put_little(m, w | h << 16, 4);
    put(m, "\0\2", 2);
    uint32_t code = 0;
    for (int64_t todo = (int64_t)w * h; todo > 0; code = code < 6 ? 6 : code < 4095 ? code + 1 : 4095) {
        held |= code << left;
        left += size;
        for (; left >= 8; left -= 8, held >>= 8)
            put_byte(&z, held & 255);
        todo -= code < 6 ? 1 : code - 4; /* Code 6 is a string of two, and each one after it is longer. */
        if (code >= 6 && code + 1 == 1u << size && size < 12)
            size++;
    }
    put_little(&z, held, 4);
    for (uint32_t at = 0, n; at < z.size; at += n) {
        n = z.size - at < 255 ? z.size - at : 255;
        put_byte(m, n);
        put(m, z.data + at, n);
    }
    put(m, "\0;", 2);
    free(z.data);
}
