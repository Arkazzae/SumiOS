/* PICO-8 PNG cartridges. Stream DEFLATE into two scanlines and extract only
 * the cartridge bits. The image itself would cost 131,200 bytes. */
#include "internal.h"

typedef struct {
    const uint8_t *data;
    unsigned pos, end;
    bool bad;
} bits_t;

static unsigned read_bits(bits_t *b, unsigned count)
{
    if (b->pos + count > b->end) {
        b->bad = true;
        return 0;
    }
    unsigned n = 0;
    for (unsigned i = 0; i < count; i++) {
        unsigned pos = b->pos++;
        n |= ((b->data[pos >> 3] >> (pos & 7)) & 1u) << i;
    }
    return n;
}

static uint32_t big(const uint8_t *a)
{
    return (uint32_t)a[0] << 24 | (uint32_t)a[1] << 16 | (unsigned)a[2] << 8 | a[3];
}

static bool crc(const uint8_t *a, unsigned count)
{
    uint32_t v = ~0u;
    for (unsigned i = 0; i < count; i++) {
        v ^= a[i];
        for (int j = 0; j < 8; j++)
            v = (v >> 1) ^ ((v & 1) ? 0xedb88320u : 0);
    }
    return ~v == big(a + count);
}

/* Canonical Huffman codes in length order, as in apps/reader/zip.c. */
typedef struct {
    uint16_t count[16], symbol[288];
} tree_t;

static bool tree(tree_t *t, const uint8_t *length, unsigned n)
{
    unsigned offset[16] = {0}, sum = 0;
    memset(t->count, 0, sizeof t->count);
    for (unsigned i = 0; i < n; i++)
        if (length[i])
            t->count[length[i]]++;
    int left = 1;
    for (int len = 1; len <= 15; len++) {
        left = left * 2 - t->count[len];
        if (left < 0)
            return false;
        offset[len] = sum;
        sum += t->count[len];
    }
    for (unsigned i = 0; i < n; i++)
        if (length[i])
            t->symbol[offset[length[i]]++] = i;
    return true;
}

static int decode(bits_t *b, const tree_t *t)
{
    unsigned code = 0, index = 0;
    for (int len = 1; len <= 15; len++) {
        code = 2 * code + read_bits(b, 1);
        if (code < t->count[len])
            return t->symbol[index + code];
        index += t->count[len];
        code -= t->count[len];
    }
    b->bad = true;
    return -1;
}

static bool trees(bits_t *b, bool fixed, tree_t *literal, tree_t *dist)
{
    static const uint8_t order[] = {16, 17, 18, 0, 8,  7, 9,  6, 10, 5,
                                    11, 4,  12, 3, 13, 2, 14, 1, 15};
    uint8_t lengths[320] = {0};
    if (fixed) {
        for (int i = 0; i < 288; i++)
            lengths[i] = i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8;
        memset(lengths + 288, 5, 32);
        return tree(literal, lengths, 288) && tree(dist, lengths + 288, 32);
    }
    unsigned n = read_bits(b, 5) + 257;
    unsigned m = read_bits(b, 5) + 1;
    unsigned count = read_bits(b, 4) + 4;
    if (n > 286)
        return false;
    for (unsigned i = 0; i < count; i++)
        lengths[order[i]] = read_bits(b, 3);
    if (!tree(literal, lengths, 19))
        return false;
    for (unsigned i = 0; i < n + m;) {
        int symbol = decode(b, literal);
        if (b->bad || (symbol == 16 && !i))
            return false;
        if (symbol < 16)
            lengths[i++] = symbol;
        else {
            unsigned repeat = symbol == 16   ? 3 + read_bits(b, 2)
                              : symbol == 17 ? 3 + read_bits(b, 3)
                                             : 11 + read_bits(b, 7);
            if (i + repeat > n + m)
                return false;
            memset(lengths + i, symbol == 16 ? lengths[i - 1] : 0, repeat);
            i += repeat;
        }
    }
    return lengths[256] && tree(literal, lengths, n) && tree(dist, lengths + n, m);
}

typedef struct {
    p8_t *p;
    unsigned made, a, b, filter;
} image_t;

static int paeth(int a, int b, int c)
{
    int x = b - c, y = a - c, z = x + y;
    if (x < 0)
        x = -x;
    if (y < 0)
        y = -y;
    if (z < 0)
        z = -z;
    return x <= y && x <= z ? a : y <= z ? b : c;
}

static bool push(image_t *im, uint8_t byte)
{
    if (im->made >= 641 * 205)
        return false;
    p8_t *p = im->p;
    unsigned y = im->made / 641, x = im->made % 641;
    im->a = (im->a + byte) % 65521;
    im->b = (im->b + im->a) % 65521;
    p->window[im->made++ & 32767] = byte;
    if (!x) {
        im->filter = byte;
        return byte <= 4;
    }
    x--;
    uint8_t *row = p->rows[y & 1], *prev = p->rows[1 - (y & 1)];
    int left = x >= 4 ? row[x - 4] : 0, top = prev[x], corner = x >= 4 ? prev[x - 4] : 0;
    switch (im->filter) {
    case 1:
        byte += left;
        break;
    case 2:
        byte += top;
        break;
    case 3:
        byte += (left + top) / 2;
        break;
    case 4:
        byte += paeth(left, top, corner);
        break;
    }
    row[x] = byte;
    unsigned address = y * 160 + x / 4;
    if ((x & 3) == 3 && address < sizeof p->ram)
        p->ram[address] = ((byte & 3) << 6) | ((row[x - 3] & 3) << 4) | ((row[x - 2] & 3) << 2) |
                          (row[x - 1] & 3);
    return true;
}

static bool inflate(p8_t *p, unsigned n)
{
    const uint8_t *data = p->compressed;
    if (n < 7 || (data[0] & 15) != 8 || data[0] > 120 || (data[1] & 32) ||
        (256 * data[0] + data[1]) % 31)
        return false;
    bits_t bits = {data, 16, (n - 4) * 8, false};
    image_t im = {p, 0, 1, 0, 0};
    memset(p->rows, 0, sizeof p->rows);
    bool last;
    int blocks = 0;
    do {
        if (++blocks > 1024)
            return false;
        last = read_bits(&bits, 1);
        unsigned type = read_bits(&bits, 2);
        if (bits.bad || type == 3)
            return false;
        if (!type) {
            bits.pos = (bits.pos + 7) & ~7u;
            unsigned bytes = read_bits(&bits, 16);
            if ((bytes ^ read_bits(&bits, 16)) != 65535 || bits.bad)
                return false;
            while (bytes--)
                if (!push(&im, read_bits(&bits, 8)) || bits.bad)
                    return false;
            continue;
        }
        tree_t lit, dist;
        if (!trees(&bits, type == 1, &lit, &dist))
            return false;
        for (;;) {
            int k = decode(&bits, &lit);
            if (bits.bad || k > 285)
                return false;
            if (k == 256)
                break;
            if (k < 256) {
                if (!push(&im, k))
                    return false;
                continue;
            }
            k -= 257;
            int extra = k / 4 - 1;
            unsigned length = k < 8     ? k + 3u
                              : k == 28 ? 258
                                        : 3 + ((4 + (k & 3)) << extra) + read_bits(&bits, extra);
            int d = decode(&bits, &dist);
            if (bits.bad || d >= 30)
                return false;
            extra = d / 2 - 1;
            unsigned back = d < 4 ? d + 1u : 1 + ((2 + (d & 1)) << extra) + read_bits(&bits, extra);
            if (bits.bad || back > im.made)
                return false;
            while (length--)
                if (!push(&im, p->window[(im.made - back) & 32767]))
                    return false;
        }
    } while (!last);
    return !bits.bad && (bits.pos + 7) / 8 == n - 4 && im.made == 641 * 205 &&
           ((im.b << 16) | im.a) == big(data + n - 4);
}

/* The program may be plain P8SCII, legacy dictionary code or PXA with a
 * move-to-front alphabet. Copy one byte at a time for overlapping matches. */
static bool program(p8_t *p)
{
    static const char dictionary[] = "\n 0123456789abcdefghijklmnopqrstuvwxyz!#%(){}[]<>+=/*:;.,~_";
    const uint8_t *src = p->ram + 0x4300;
    unsigned limit = 0x8000 - 0x4300;
    char *out = p->source;
    bool pxa = !memcmp(src, "\0pxa", 4);
    if (!pxa && memcmp(src, ":c:\0", 4)) {
        unsigned size = strnlen((const char *)src, limit);
        memcpy(out, src, size);
        out[size] = out[size + 1] = 0;
        return size != 0;
    }
    unsigned size = src[4] * 256 + src[5], packed = src[6] * 256 + src[7];
    if (!size || (pxa && (packed < 8 || packed > limit)))
        return false;
    bits_t bits = {src, 64, (pxa ? packed : limit) * 8, false};
    uint8_t alphabet[256];
    for (unsigned i = 0; i < 256; i++)
        alphabet[i] = i;
    unsigned made = 0;
    while (made < size && !bits.bad) {
        unsigned back, length;
        if (!pxa) {
            unsigned code = read_bits(&bits, 8);
            if (code < 60) {
                out[made++] = code ? (unsigned char)dictionary[code - 1] : read_bits(&bits, 8);
                continue;
            }
            unsigned b = read_bits(&bits, 8);
            back = (code - 60) * 16 + (b & 15);
            length = (b >> 4) + 2;
        } else if (read_bits(&bits, 1)) {
            unsigned width = 4;
            while (read_bits(&bits, 1))
                if (++width > 8)
                    return false;
            unsigned index = read_bits(&bits, width) + (1u << width) - 16;
            if (index >= 256 || !alphabet[index])
                return false;
            uint8_t ch = alphabet[index];
            memmove(alphabet + 1, alphabet, index);
            out[made++] = alphabet[0] = ch;
            continue;
        } else {
            unsigned width = !read_bits(&bits, 1) ? 15 : read_bits(&bits, 1) ? 5 : 10;
            back = 1 + read_bits(&bits, width);
            if (width == 10 && back == 1) {
                unsigned ch;
                while ((ch = read_bits(&bits, 8))) {
                    if (made == size)
                        return false;
                    out[made++] = ch;
                }
                continue;
            }
            length = 3;
            unsigned more;
            do {
                more = read_bits(&bits, 3);
                length += more;
            } while (more == 7);
        }
        if (!back || back > made || length > size - made)
            return false;
        while (length--) {
            out[made] = out[made - back];
            made++;
        }
    }
    out[size] = out[size + 1] = 0;
    return !bits.bad && !memchr(out, 0, size);
}

bool p8_png(p8_t *p, size_t size)
{
    static const uint8_t header[] = {0, 0, 0, 160, 0, 0, 0, 205, 8, 6, 0, 0, 0};
    unsigned bytes = 0;
    for (unsigned at = 8; at + 12 <= size;) {
        uint8_t *type = p->cart + at + 4;
        unsigned n = big(type - 4);
        if (n > size - at - 12 || !crc(type, n + 4))
            return false;
        if (at == 8) {
            if (n != 13 || memcmp(type, "IHDR", 4) || memcmp(type + 4, header, 13))
                return false;
        } else if (!memcmp(type, "IDAT", 4)) {
            if (bytes + n > sizeof p->compressed)
                return false;
            memmove(p->cart + bytes, type + 4, n);
            bytes += n;
        } else if (!memcmp(type, "IEND", 4)) {
            return !n && at + 12 == size && inflate(p, bytes) && program(p);
        } else if (!(type[0] & 32) && memcmp(type, "PLTE", 4))
            return false;
        at += 12 + n;
    }
    return false;
}
