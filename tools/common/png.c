#include "common/png.h"

#include <stdlib.h>
#include <string.h>

typedef struct {
    uint8_t *data;
    size_t size, room;
    uint32_t bits;
    int bit_count;
} buffer_t;

static void put(buffer_t *b, const void *data, size_t n)
{
    if (b->size + n > b->room) {
        b->room = (b->size + n) * 2;
        b->data = realloc(b->data, b->room);
        if (!b->data)
            abort();
    }
    if (n)
        memcpy(b->data + b->size, data, n);
    b->size += n;
}

static void put32(buffer_t *b, uint32_t v)
{
    put(b, (uint8_t[]){(uint8_t)(v >> 24), (uint8_t)(v >> 16), (uint8_t)(v >> 8), (uint8_t)v}, 4);
}

/* Deflate sends numbers from the lowest bit and codes from the highest. */
static void put_bits(buffer_t *b, uint32_t v, int n)
{
    b->bits |= v << b->bit_count;
    for (b->bit_count += n; b->bit_count >= 8; b->bit_count -= 8, b->bits >>= 8)
        put(b, &(uint8_t){(uint8_t)b->bits}, 1);
}

static void put_code(buffer_t *b, uint32_t code, int n)
{
    uint32_t turned = 0;
    for (int i = 0; i < n; i++)
        turned |= (code >> i & 1) << (n - 1 - i);
    put_bits(b, turned, n);
}

/* The fixed code for literals and lengths. */
static void put_symbol(buffer_t *b, int s)
{
    if (s < 144)
        put_code(b, 0x30u + (unsigned)s, 8);
    else if (s < 256)
        put_code(b, 0x190u + (unsigned)(s - 144), 9);
    else if (s < 280)
        put_code(b, (unsigned)(s - 256), 7);
    else
        put_code(b, 0xc0u + (unsigned)(s - 280), 8);
}

static void put_match(buffer_t *b, int length, int distance)
{
    int symbol = 257, extra = 0, base = 3;
    if (length == 258) {
        symbol = 285;
        base = 258;
    } else {
        for (int group = 0; base + (1 << extra) <= length; group++) {
            base += 1 << extra;
            symbol++;
            if (group >= 7 && group % 4 == 3)
                extra++;
        }
    }
    put_symbol(b, symbol);
    put_bits(b, (uint32_t)(length - base), extra);

    symbol = extra = 0;
    base = 1;
    while (base + (1 << extra) <= distance) {
        base += 1 << extra;
        symbol++;
        if (symbol >= 4 && symbol % 2 == 0)
            extra++;
    }
    put_code(b, (uint32_t)symbol, 5);
    put_bits(b, (uint32_t)(distance - base), extra);
}

static int match_length(const uint8_t *a, const uint8_t *b, size_t room)
{
    int max = room < 258 ? (int)room : 258, n = 0;
    while (n < max && a[n] == b[n])
        n++;
    return n;
}

static void deflate(buffer_t *b, const uint8_t *in, size_t size)
{
    enum { WINDOW = 32768, BUCKETS = 4096, TRIES = 64 };
    long head[BUCKETS];
    long *before = malloc(WINDOW * sizeof *before);
    if (!before)
        abort();
    memset(head, 0xff, sizeof head);

    put_bits(b, 3, 3); /* the last block, fixed code */
    for (size_t i = 0; i < size;) {
        int best = 0, distance = 0;
        if (i + 3 <= size) {
            uint32_t key = (in[i] | (uint32_t)in[i + 1] << 8 | (uint32_t)in[i + 2] << 16) * 2654435761u >> 20;
            long p = head[key];
            for (int t = 0; t < TRIES && p >= 0 && i - (size_t)p < WINDOW; t++) {
                int n = match_length(in + p, in + i, size - i);
                if (n > best) {
                    best = n;
                    distance = (int)(i - (size_t)p);
                }
                p = before[p % WINDOW];
            }
        }
        if (best >= 3)
            put_match(b, best, distance);
        else
            put_symbol(b, in[i]);
        for (int n = best >= 3 ? best : 1; n; n--, i++) {
            if (i + 3 > size)
                continue;
            uint32_t key = (in[i] | (uint32_t)in[i + 1] << 8 | (uint32_t)in[i + 2] << 16) * 2654435761u >> 20;
            before[i % WINDOW] = head[key];
            head[key] = (long)i;
        }
    }
    put_symbol(b, 256);
    put_bits(b, 0, 7);
    free(before);
}

static uint32_t crc32(const uint8_t *p, size_t n)
{
    uint32_t crc = ~0u;
    while (n--) {
        crc ^= *p++;
        for (int i = 0; i < 8; i++)
            crc = crc >> 1 ^ (crc & 1 ? 0xedb88320 : 0);
    }
    return ~crc;
}

static void put_chunk(buffer_t *b, const char *type, const buffer_t *data)
{
    put32(b, (uint32_t)data->size);
    size_t start = b->size;
    put(b, type, 4);
    put(b, data->data, data->size);
    put32(b, crc32(b->data + start, b->size - start));
}

uint8_t *png_encode(const uint8_t *rgb, int w, int h, size_t *size)
{
    size_t row = (size_t)w * 3;
    buffer_t raw = {0}, header = {0}, body = {0}, file = {0};
    uint32_t a = 1, c = 0;
    for (int y = 0; y < h; y++) {
        put(&raw, "", 1); /* every row as it is, without prediction */
        put(&raw, rgb + (size_t)y * row, row);
    }
    for (size_t i = 0; i < raw.size; i++) {
        a = (a + raw.data[i]) % 65521;
        c = (c + a) % 65521;
    }

    put32(&header, (uint32_t)w);
    put32(&header, (uint32_t)h);
    put(&header, "\x08\x02\0\0\0", 5);
    put(&body, "\x78\x01", 2);
    deflate(&body, raw.data, raw.size);
    put32(&body, c << 16 | a);

    put(&file, "\x89PNG\r\n\x1a\n", 8);
    put_chunk(&file, "IHDR", &header);
    put_chunk(&file, "IDAT", &body);
    put_chunk(&file, "IEND", &(buffer_t){0});
    free(raw.data);
    free(header.data);
    free(body.data);
    *size = file.size;
    return file.data;
}
