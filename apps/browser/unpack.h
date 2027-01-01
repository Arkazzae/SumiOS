/* A page or a style sheet that came compressed with gzip, RFC 1952. It is in the file whole before
 * it is unpacked, because the window of deflate leaves no room for anything that reads pages. What
 * comes out goes behind it, into the same file. */
#pragma once
#include "css.h"
#include "decode.h"

enum {
    GZIP_HEAD = 68 << 10,   /* More than that before the data is no honest head. */
    UNPACK_STEP = 16 << 10, /* In one draw. Not more than WINDOW. */
};

typedef struct {
    inflate_t z;
    uint32_t to;    /* Where the next bytes go in the file. */
    uint32_t limit; /* How many may still come out. */
    uint32_t crc;
    bool cut;  /* There was more than the limit allows. */
    bool card; /* It is the card that failed. */
    bool sheet;
    css_t css; /* Of a sheet, for the others that it names. */
} unpack_t;

/* Nothing else that is shown here starts with this byte. The second one may be in the next
 * piece. */
static bool is_gzip(const char *data, int n)
{
    return n && data[0] == 0x1f && (n == 1 || (uint8_t)data[1] == 0x8b);
}

static uint32_t crc_32(uint32_t crc, const uint8_t *data, size_t n)
{
    static const uint32_t part[16] = {0x00000000, 0x1db71064, 0x3b6e20c8, 0x26d930ac,
                                      0x76dc4190, 0x6b6b51f4, 0x4db26158, 0x5005713c,
                                      0xedb88320, 0xf00f9344, 0xd6d6a3e8, 0xcb61b38c,
                                      0x9b64c2b0, 0x86d3d2d4, 0xa00ae278, 0xbdbdf21c};
    crc = ~crc;
    for (size_t i = 0; i < n; i++) {
        crc ^= data[i];
        crc = crc >> 4 ^ part[crc & 15];
        crc = crc >> 4 ^ part[crc & 15];
    }
    return ~crc;
}

static uint8_t gzip_byte(unpack_t *u)
{
    uint8_t byte = input_byte(&u->z.in);
    u->crc = crc_32(u->crc, &byte, 1);
    return byte;
}

static uint32_t gzip_word(unpack_t *u)
{
    uint32_t low = gzip_byte(u);
    return low | (uint32_t)gzip_byte(u) << 8;
}

static bool gzip_head(unpack_t *u)
{
    enum { CHECKED = 2, EXTRA = 4, NAME = 8, COMMENT = 16, RESERVED = 0xe0 };
    bool fine = gzip_word(u) == 0x8b1f && gzip_byte(u) == 8;
    uint8_t flags = gzip_byte(u);
    for (int i = 0; i < 6; i++) /* When, how and on what it was made. */
        gzip_byte(u);
    int left = GZIP_HEAD;
    if (flags & EXTRA)
        for (uint32_t n = gzip_word(u); n && left; n--, left--)
            gzip_byte(u);
    for (int text = NAME; text <= COMMENT; text <<= 1)
        while (flags & text && left && gzip_byte(u))
            left--;
    uint32_t sum = u->crc & 0xffff;
    return fine && !(flags & RESERVED) && left && (!(flags & CHECKED) || gzip_word(u) == sum) &&
           !u->z.in.failed;
}

/* What was unpacked has to be what was packed. Deflate may have read on into these bytes. */
static bool gzip_tail(unpack_t *u, uint32_t size)
{
    inflate_t *z = &u->z;
    uint32_t word[2] = {0};
    z->bits >>= z->count & 7;
    z->count &= 0xf8;
    for (int i = 0; i < 8; i++) {
        uint32_t byte = z->count ? z->bits & 255 : input_byte(&z->in);
        if (z->count) {
            z->bits >>= 8;
            z->count = (uint8_t)(z->count - 8);
        }
        word[i / 4] |= byte << 8 * (i % 4);
    }
    return !z->in.failed && word[0] == u->crc && word[1] == size;
}

/* `size` compressed bytes at `from`. False when they do not start like gzip. */
static bool unpack_start(unpack_t *u, os_file_t *file, uint32_t from, uint32_t size, uint32_t limit)
{
    inflate_start(&u->z, file, from, size, 8);
    input_shared(&u->z.in, file, from, size);
    u->to = from + size;
    u->limit = limit;
    u->crc = 0;
    u->cut = u->card = u->sheet = false;
    bool fine = gzip_head(u);
    u->crc = 0;
    return fine;
}

static flow_t unpack_step(unpack_t *u)
{
    inflate_t *z = &u->z;
    uint32_t from = z->made;
    flow_t flow = inflate_run(z, UNPACK_STEP);
    uint32_t left = z->made - from;
    if (left > u->limit) {
        left = u->limit;
        u->cut = true;
    }
    u->limit -= left;
    for (uint32_t n; left; left -= n, from += n) {
        uint32_t at = from & (WINDOW - 1);
        n = left < WINDOW - at ? left : WINDOW - at;
        const uint8_t *data = z->window + at;
        if (!os_seek(z->in.file, u->to) || !os_write(z->in.file, data, n)) {
            u->card = true;
            return FAILED;
        }
        u->crc = crc_32(u->crc, data, n);
        u->to += n;
        if (u->sheet)
            css_feed(&u->css, (const char *)data, (int)n);
    }
    if (u->cut)
        return ENDED;
    return flow == ENDED && !gzip_tail(u, z->made) ? FAILED : flow;
}
