#include "shot/png.h"

#include <string.h>

enum { HEAD = 8, TAIL = 4, MATCH_MIN = 3, MATCH_MAX = 258, FILTER_UP = 2, ADLER = 65521 };

static uint32_t crc32(const uint8_t *data, size_t size)
{
    static const uint32_t table[16] = {
        0x00000000, 0x1db71064, 0x3b6e20c8, 0x26d930ac, 0x76dc4190, 0x6b6b51f4, 0x4db26158, 0x5005713c,
        0xedb88320, 0xf00f9344, 0xd6d6a3e8, 0xcb61b38c, 0x9b64c2b0, 0x86d3d2d4, 0xa00ae278, 0xbdbdf21c,
    };
    uint32_t crc = ~0u;
    while (size--) {
        crc ^= *data++;
        crc = crc >> 4 ^ table[crc & 15];
        crc = crc >> 4 ^ table[crc & 15];
    }
    return ~crc;
}

static void big(uint8_t *out, uint32_t v)
{
    for (int i = 0; i < 4; ++i)
        out[i] = (uint8_t)(v >> (24 - 8 * i));
}

/* Writes a chunk whose `size` bytes of data are at `chunk` + HEAD already. */
static void put_chunk(shot_png_t *p, uint8_t *chunk, const char *name, size_t size)
{
    big(chunk, (uint32_t)size);
    memcpy(chunk + 4, name, 4);
    big(chunk + HEAD + size, crc32(chunk + 4, 4 + size));
    if (!p->failed && !p->write(p->context, chunk, HEAD + size + TAIL))
        p->failed = true;
}

static void put_byte(shot_png_t *p, uint8_t byte)
{
    p->piece[HEAD + p->used++] = byte;
    if (p->used == SHOT_PIECE - HEAD - TAIL) {
        put_chunk(p, p->piece, "IDAT", p->used);
        p->used = 0;
    }
}

static void put_bits(shot_png_t *p, uint32_t value, unsigned count)
{
    p->bits |= value << p->count;
    p->count = (uint8_t)(p->count + count);
    for (; p->count >= 8; p->count = (uint8_t)(p->count - 8), p->bits >>= 8)
        put_byte(p, (uint8_t)p->bits);
}

/* Codes go from their highest bit, everything else from the lowest. */
static void put_code(shot_png_t *p, unsigned code, unsigned count)
{
    unsigned turned = 0;
    for (unsigned i = 0; i < count; ++i)
        turned |= (code >> i & 1) << (count - 1 - i);
    put_bits(p, turned, count);
}

/* The fixed codes of RFC 1951, section 3.2.6. */
static void put_symbol(shot_png_t *p, unsigned symbol)
{
    if (symbol < 144)
        put_code(p, 0x30 + symbol, 8);
    else if (symbol < 256)
        put_code(p, 0x190 + symbol - 144, 9);
    else if (symbol < 280)
        put_code(p, symbol - 256, 7);
    else
        put_code(p, 0xc0 + symbol - 280, 8);
}

/* What repeats the three bytes before it: a match at distance 3, or the bytes themselves. */
static void put_run(shot_png_t *p)
{
    unsigned run = p->run;
    p->run = 0;
    if (run < MATCH_MIN) {
        while (run--)
            put_symbol(p, p->last[run]);
        return;
    }
    unsigned over = run - MATCH_MIN, extra = 0;
    if (run == MATCH_MAX) {
        put_symbol(p, 285);
    } else {
        while (over >> extra >= 8)
            ++extra;
        put_symbol(p, 257 + 4 * extra + (over >> extra));
        put_bits(p, over & ((1u << extra) - 1), extra);
    }
    put_code(p, 2, 5);
}

static void put_data(shot_png_t *p, uint8_t byte)
{
    p->a += byte;
    p->b += p->a;
    if (p->seen == 3 && byte == p->last[2]) {
        ++p->run;
    } else {
        put_run(p);
        put_symbol(p, byte);
        if (p->seen < 3)
            ++p->seen;
    }
    p->last[2] = p->last[1];
    p->last[1] = p->last[0];
    p->last[0] = byte;
    if (p->run == MATCH_MAX)
        put_run(p);
}

bool shot_png_begin(shot_png_t *p, int width, int height, shot_write_t *write, void *context)
{
    static const uint8_t signature[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n'};
    memset(p, 0, sizeof *p);
    p->write = write;
    p->context = context;
    p->failed = width < 1 || width > SHOT_WIDTH || height < 1 || height > UINT16_MAX;
    if (p->failed)
        return false;
    p->width = (uint16_t)width;
    p->rows = (uint16_t)height;
    p->a = 1;
    uint8_t *data = p->piece + sizeof signature + HEAD;
    memcpy(p->piece, signature, sizeof signature);
    big(data, (uint32_t)width);
    big(data + 4, (uint32_t)height);
    data[8] = 8; /* Bits of each of the three colours. */
    data[9] = 2;
    if (!write(context, p->piece, sizeof signature))
        p->failed = true;
    put_chunk(p, p->piece + sizeof signature, "IHDR", 13);
    put_byte(p, 0x78);
    put_byte(p, 0x01);
    put_bits(p, 3, 3); /* The last block, with the fixed codes. */
    return !p->failed;
}

/* A colour of five or six bits as eight: its high bits again below them, so that white is 255. */
static unsigned five(unsigned v)
{
    return (v & 31) << 3 | (v & 31) >> 2;
}

static unsigned six(unsigned v)
{
    return (v & 63) << 2 | (v & 63) >> 4;
}

bool shot_png_row(shot_png_t *p, const uint16_t *pixels)
{
    if (p->failed || !p->rows)
        return false;
    --p->rows;
    put_data(p, FILTER_UP);
    for (unsigned i = 0; i < p->width; ++i) {
        unsigned now = pixels[i], up = p->above[i];
        p->above[i] = pixels[i];
        put_data(p, (uint8_t)(five(now >> 11) - five(up >> 11)));
        put_data(p, (uint8_t)(six(now >> 5) - six(up >> 5)));
        put_data(p, (uint8_t)(five(now) - five(up)));
    }
    p->a %= ADLER; /* A row is short enough for both sums. */
    p->b %= ADLER;
    return !p->failed;
}

bool shot_png_end(shot_png_t *p)
{
    if (p->failed || p->rows)
        return false;
    put_run(p);
    put_symbol(p, 256);
    if (p->count)
        put_bits(p, 0, 8u - p->count);
    uint8_t sum[4];
    big(sum, p->b << 16 | p->a);
    for (int i = 0; i < 4; ++i)
        put_byte(p, sum[i]);
    if (p->used)
        put_chunk(p, p->piece, "IDAT", p->used);
    put_chunk(p, p->piece, "IEND", 0);
    p->rows = 0;
    bool ok = !p->failed;
    p->failed = true; /* The file is over. */
    return ok;
}
