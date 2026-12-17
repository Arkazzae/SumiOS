/* PNG covers, after the PNG specification (W3C, second edition): 8 bits a sample, grey, RGB, a
 * palette, with or without alpha, not interlaced.
 *
 * The chunks are taken apart while the picture is copied out of the book, so the copy holds only
 * the zlib stream of the pixels, which the inflate of the ZIP reads like any other. A row is
 * unfiltered in place over the one before it, so only one row is kept. */
#include <string.h>

#include "reader.h"

enum { SIGNATURE, HEAD, DATA, CRC };
enum { PNG_STEP = 4096 };

static const uint8_t signature[8] = {0x89, 'P', 'N', 'G', 13, 10, 26, 10};

static uint32_t be32(const uint8_t *p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

static bool is(const png_t *p, const char *type)
{
    return !memcmp(p->type, type, 4);
}

/* The header says what the rows are like. */
static bool header(png_t *p)
{
    static const uint8_t bytes[7] = {1, 0, 3, 1, 2, 0, 4};
    p->width = be32(p->ihdr);
    p->height = be32(p->ihdr + 4);
    p->colour = p->ihdr[9];
    if (!p->width || !p->height || p->width > PICTURE_MAX || p->height > PICTURE_MAX ||
        p->ihdr[8] != 8 || p->colour > 6 || !bytes[p->colour] || p->ihdr[10] || p->ihdr[11] ||
        p->ihdr[12]) {
        p->width = 0;
        return false;
    }
    p->bpp = bytes[p->colour];
    p->row_bytes = p->width * p->bpp;
    if (p->row_bytes > PNG_ROW) {
        p->width = 0;
        return false;
    }
    return true;
}

bool png_unpack(png_t *p, const uint8_t *data, size_t n, os_file_t *out)
{
    for (size_t i = 0; i < n && !p->ended;) {
        switch (p->stage) {
        case SIGNATURE:
            if (data[i++] != signature[p->head_len++])
                return false;
            if (p->head_len == 8) {
                p->stage = HEAD;
                p->head_len = 0;
            }
            break;
        case HEAD: {
            uint8_t b = data[i++];
            if (p->head_len < 4)
                p->left = p->left << 8 | b;
            else
                p->type[p->head_len - 4] = b;
            if (++p->head_len < 8)
                break;
            p->head_len = 0;
            p->got = 0;
            /* The header comes first, once, with 13 bytes. */
            if (p->left > 0x7FFFFFFF || is(p, "IHDR") == (p->width != 0) ||
                (is(p, "IHDR") && p->left != 13))
                return false;
            p->stage = p->left ? DATA : CRC;
            break;
        }
        case DATA: {
            size_t m = n - i < p->left ? n - i : p->left;
            if (is(p, "IHDR") && p->got + m <= sizeof p->ihdr) {
                memcpy(p->ihdr + p->got, data + i, m);
            } else if (is(p, "PLTE") && p->got + m <= sizeof p->palette) {
                memcpy(p->palette + p->got, data + i, m);
                p->palette_len = (uint16_t)(p->got + m);
            } else if (is(p, "IDAT")) {
                if (!os_write(out, data + i, m))
                    return p->card = true, false;
            }
            p->got += (uint32_t)m;
            p->left -= (uint32_t)m;
            i += m;
            if (!p->left)
                p->stage = CRC;
            break;
        }
        case CRC:
            i++;
            if (++p->head_len < 4)
                break;
            p->head_len = 0;
            p->stage = HEAD;
            p->left = 0;
            if (is(p, "IHDR") && (p->got != 13 || !header(p)))
                return false;
            if (is(p, "PLTE") && (p->got > sizeof p->palette || p->got % 3))
                return false;
            p->ended = is(p, "IEND");
            break;
        }
    }
    return true;
}

bool png_unpacked(const png_t *p)
{
    return p->ended && p->width && (p->colour != 3 || p->palette_len);
}

bool png_start(png_t *p, inflate_t *z, os_file_t *file, uint32_t size, os_file_t *out)
{
    uint8_t zlib[2];
    if (size < 2 || !os_seek(file, 0) || os_read(file, zlib, 2) != 2)
        return false;
    /* Deflate with a window of at most 32 KB, a correct check, no dictionary. */
    if ((zlib[0] & 15) != 8 || zlib[0] >> 4 > 7 || (zlib[0] << 8 | zlib[1]) % 31 || zlib[1] & 0x20)
        return false;
    inflate_start(z, file, 2, size - 2, 8);
    p->fed = p->y = p->at = 0;
    memset(p->row, 0, p->row_bytes);
    memset(p->keep, 0, sizeof p->keep);
    return sink_start(&p->sink, p->sum_, p->hits_, 1, (int)p->width, (int)p->height, COVER_W,
                      COVER_H, out);
}

static uint8_t paeth(int a, int b, int c)
{
    int p = a + b - c, pa = p > a ? p - a : a - p, pb = p > b ? p - b : b - p,
        pc = p > c ? p - c : c - p;
    return (uint8_t)(pa <= pb && pa <= pc ? a : pb <= pc ? b : c);
}

/* A colour over the background of the app, by its alpha. */
static int over(int c, int alpha, int back)
{
    return (c * alpha + back * (255 - alpha) + 127) / 255;
}

static void emit_row(png_t *p)
{
    const sink_t *k = &p->sink;
    if (p->y >= k->y0 && p->y < (uint32_t)k->y0 + k->ch) {
        for (uint32_t x = k->x0; x < (uint32_t)k->x0 + k->cw; x++) {
            const uint8_t *s = p->row + x * p->bpp;
            int r, g, b, a = 255;
            if (p->colour == 3) {
                unsigned i = s[0] * 3u;
                r = i + 2 < p->palette_len ? p->palette[i] : 0;
                g = i + 2 < p->palette_len ? p->palette[i + 1] : 0;
                b = i + 2 < p->palette_len ? p->palette[i + 2] : 0;
            } else if (p->colour == 0 || p->colour == 4) {
                r = g = b = s[0];
                a = p->colour == 4 ? s[1] : 255;
            } else {
                r = s[0];
                g = s[1];
                b = s[2];
                a = p->colour == 6 ? s[3] : 255;
            }
            if (a != 255) {
                r = over(r, a, 0x14);
                g = over(g, a, 0x12);
                b = over(b, a, 0x10);
            }
            sink_add(&p->sink, (int)x, (int)p->y, r, g, b);
        }
    }
    sink_rows_done(&p->sink, (int)p->y + 1);
}

flow_t png_step(png_t *p, inflate_t *z)
{
    flow_t f = inflate_run(z, PNG_STEP);
    unsigned bpp = p->bpp;
    while (p->fed != z->made && p->y < p->height) {
        uint8_t b = z->window[p->fed & (WINDOW - 1)];
        p->fed++;
        if (!p->at) {
            if (b > 4)
                return FAILED;
            p->filter = b;
            p->at = 1;
            continue;
        }
        unsigned i = p->at - 1;
        int up = p->row[i], left = i >= bpp ? p->row[i - bpp] : 0;
        int corner = i >= bpp ? p->keep[i % bpp] : 0;
        p->keep[i % bpp] = (uint8_t)up;
        switch (p->filter) {
        case 1:
            b = (uint8_t)(b + left);
            break;
        case 2:
            b = (uint8_t)(b + up);
            break;
        case 3:
            b = (uint8_t)(b + (left + up) / 2);
            break;
        case 4:
            b = (uint8_t)(b + paeth(left, up, corner));
            break;
        }
        p->row[i] = b;
        if (++p->at <= p->row_bytes)
            continue;
        emit_row(p);
        if (p->sink.failed)
            return FAILED;
        p->at = 0;
        p->y++;
    }
    if (p->y == p->height)
        return sink_end(&p->sink) ? ENDED : FAILED;
    return f == GOES_ON ? GOES_ON : FAILED;
}
