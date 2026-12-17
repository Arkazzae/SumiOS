#include "qr.h"

#include <stdlib.h>
#include <string.h>

/* Tables 7 and 9 of the standard, by version: all codewords, and per level the error correction
 * codewords of one block and the number of blocks. */
static const uint16_t codewords[] = {0, 26, 44, 70, 100, 134, 172, 196, 242, 292, 346, 404, 466};
static const uint8_t correction[2][13] = {
    {0, 7, 10, 15, 20, 26, 18, 20, 24, 30, 18, 20, 24},
    {0, 10, 16, 26, 18, 24, 16, 18, 22, 22, 26, 30, 22},
};
static const uint8_t blocks[2][13] = {
    {0, 1, 1, 1, 1, 1, 2, 2, 2, 2, 4, 4, 4},
    {0, 1, 1, 1, 2, 2, 4, 4, 4, 5, 5, 5, 8},
};

enum { NUMERIC, ALPHANUMERIC, BYTES };

static const char alphanumeric[] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ $%*+-./:";

static int mode_of(const char *text, size_t length)
{
    int mode = length ? NUMERIC : BYTES;
    for (size_t i = 0; i < length && mode < BYTES; i++) {
        if (text[i] < '0' || text[i] > '9')
            mode = text[i] && strchr(alphanumeric, text[i]) ? ALPHANUMERIC : BYTES;
    }
    return mode;
}

static int count_bits(int mode, int version)
{
    static const uint8_t bits[2][3] = {{10, 9, 8}, {12, 11, 16}};
    return bits[version >= 10][mode];
}

static int data_codewords(int version, int level)
{
    return codewords[version] - correction[level][version] * blocks[level][version];
}

int qr_room(int version, int level)
{
    return data_codewords(version, level) * 8;
}

int qr_bits(const char *text, size_t length, int version)
{
    int mode = mode_of(text, length), n = (int)length, bits = 4 + count_bits(mode, version);
    if (mode == NUMERIC)
        return bits + n / 3 * 10 + (n % 3 == 2 ? 7 : n % 3 ? 4 : 0);
    if (mode == ALPHANUMERIC)
        return bits + n / 2 * 11 + n % 2 * 6;
    return bits + n * 8;
}

/* --- The bit stream --- */

static void put(qr_t *q, int *at, unsigned value, int bits)
{
    for (int i = bits - 1; i >= 0; i--, (*at)++)
        q->data[*at >> 3] |= (uint8_t)((value >> i & 1) << (7 - (*at & 7)));
}

static unsigned alphanumeric_value(char c)
{
    return (unsigned)(strchr(alphanumeric, c) - alphanumeric);
}

static void stream(qr_t *q, const char *text, size_t length, int room)
{
    int mode = mode_of(text, length), at = 0;
    memset(q->data, 0, sizeof q->data);
    put(q, &at, 1u << mode, 4);
    put(q, &at, (unsigned)length, count_bits(mode, q->version));
    for (size_t i = 0; i < length;) {
        size_t n = length - i;
        if (mode == NUMERIC) {
            n = n < 3 ? n : 3;
            unsigned value = 0;
            for (size_t k = 0; k < n; k++)
                value = value * 10 + (unsigned)(text[i + k] - '0');
            put(q, &at, value, (int)n * 3 + 1);
        } else if (mode == ALPHANUMERIC) {
            n = n < 2 ? n : 2;
            unsigned value = alphanumeric_value(text[i]);
            put(q, &at, n == 2 ? value * 45 + alphanumeric_value(text[i + 1]) : value,
                n == 2 ? 11 : 6);
        } else {
            n = 1;
            put(q, &at, (uint8_t)text[i], 8);
        }
        i += n;
    }
    put(q, &at, 0, room - at < 4 ? room - at : 4);
    at = (at + 7) & ~7;
    for (int pad = 0; at < room; pad ^= 1)
        put(q, &at, pad ? 0x11 : 0xEC, 8);
}

/* --- Error correction, in GF(256) with the polynomial 0x11D --- */

typedef struct {
    uint8_t exp[256], log[256];
} field_t;

static void field(field_t *f)
{
    for (int i = 0, v = 1; i < 255; i++, v = v << 1 ^ (v & 0x80 ? 0x11D : 0)) {
        f->exp[i] = (uint8_t)v;
        f->log[v] = (uint8_t)i;
    }
}

static uint8_t times(const field_t *f, uint8_t a, uint8_t b)
{
    return a && b ? f->exp[(f->log[a] + f->log[b]) % 255] : 0;
}

/* The generator polynomial of `n` codewords, without its leading 1. */
static void generator(const field_t *f, uint8_t *g, int n)
{
    memset(g, 0, (size_t)n);
    g[n - 1] = 1;
    for (int i = 0; i < n; i++)
        for (int j = 0; j < n; j++)
            g[j] = (uint8_t)(times(f, g[j], f->exp[i]) ^ (j + 1 < n ? g[j + 1] : 0));
}

static void correction_of(const field_t *f, const uint8_t *data, int length, const uint8_t *g,
                          int n, uint8_t *out)
{
    memset(out, 0, (size_t)n);
    for (int i = 0; i < length; i++) {
        uint8_t factor = data[i] ^ out[0];
        memmove(out, out + 1, (size_t)n - 1);
        out[n - 1] = 0;
        for (int j = 0; j < n; j++)
            out[j] ^= times(f, g[j], factor);
    }
}

/* Splits the data into blocks, adds their error correction and interleaves all of it. */
static void interleave(qr_t *q)
{
    int count = blocks[q->level][q->version], n = correction[q->level][q->version];
    int data = data_codewords(q->version, q->level), size = data / count;
    int short_blocks = count - data % count;
    uint8_t g[30], ec[30];
    field_t f;
    field(&f);
    generator(&f, g, n);
    for (int b = 0, from = 0; b < count; b++) {
        int length = size + (b >= short_blocks);
        for (int j = 0; j < length; j++)
            q->codewords[j < size ? j * count + b : size * count + b - short_blocks] =
                q->data[from + j];
        correction_of(&f, q->data + from, length, g, n, ec);
        for (int j = 0; j < n; j++)
            q->codewords[data + j * count + b] = ec[j];
        from += length;
    }
}

/* --- The symbol --- */

static void set(qr_t *q, int x, int y, bool dark)
{
    q->modules[y * q->size + x] = (uint8_t)(2 | dark);
}

static void finder(qr_t *q, int cx, int cy)
{
    for (int dy = -4; dy <= 4; dy++)
        for (int dx = -4; dx <= 4; dx++) {
            int x = cx + dx, y = cy + dy, d = abs(dx) > abs(dy) ? abs(dx) : abs(dy);
            if (x >= 0 && x < q->size && y >= 0 && y < q->size)
                set(q, x, y, d != 2 && d != 4);
        }
}

static void alignment(qr_t *q, int cx, int cy)
{
    for (int dy = -2; dy <= 2; dy++)
        for (int dx = -2; dx <= 2; dx++)
            set(q, cx + dx, cy + dy, (abs(dx) > abs(dy) ? abs(dx) : abs(dy)) != 1);
}

/* Format and version information, after the mask is chosen. Until then their modules are light. */
static void information(qr_t *q, bool reserve)
{
    int n = q->size, data = (q->level ^ 1) << 3 | q->mask, bits = data;
    for (int i = 0; i < 10; i++)
        bits = bits << 1 ^ (bits >> 9) * 0x537;
    bits = (data << 10 | bits) ^ 0x5412;
    for (int i = 0; i < 15; i++) {
        bool dark = !reserve && bits >> i & 1;
        set(q, 8, i < 6 ? i : i < 8 ? i + 1 : n - 15 + i, dark);
        set(q, i < 8 ? n - 1 - i : i < 9 ? 7 : 14 - i, 8, dark);
    }
    set(q, 8, n - 8, !reserve);
    if (q->version < 7)
        return;
    bits = q->version;
    for (int i = 0; i < 12; i++)
        bits = bits << 1 ^ (bits >> 11) * 0x1F25;
    bits |= q->version << 12;
    for (int i = 0; i < 18; i++) {
        bool dark = !reserve && bits >> i & 1;
        set(q, n - 11 + i % 3, i / 3, dark);
        set(q, i / 3, n - 11 + i % 3, dark);
    }
}

static void patterns(qr_t *q)
{
    int n = q->size, last = q->version * 4 + 10;
    int centres[3] = {6, (6 + last) / 2, last}, count = q->version >= 7 ? 3 : 2;
    if (count == 2)
        centres[1] = last;
    memset(q->modules, 0, sizeof q->modules);
    for (int i = 0; i < n; i++) {
        set(q, 6, i, i % 2 == 0);
        set(q, i, 6, i % 2 == 0);
    }
    finder(q, 3, 3);
    finder(q, n - 4, 3);
    finder(q, 3, n - 4);
    for (int i = 0; i < count && q->version > 1; i++)
        for (int j = 0; j < count; j++)
            if (!((i == 0 && j == 0) || (i == 0 && j == count - 1) || (i == count - 1 && j == 0)))
                alignment(q, centres[i], centres[j]);
    information(q, true);
}

/* From the bottom right corner, two columns at a time, up and down in turn. */
static void place(qr_t *q)
{
    int n = q->size, bit = 0, total = codewords[q->version] * 8;
    for (int right = n - 1; right >= 1; right -= 2) {
        if (right == 6)
            right = 5;
        for (int i = 0; i < n; i++)
            for (int j = 0; j < 2; j++) {
                int x = right - j, y = ((right + 1) & 2) == 0 ? n - 1 - i : i;
                uint8_t *m = &q->modules[y * n + x];
                if (*m & 2)
                    continue;
                if (bit < total)
                    *m = q->codewords[bit >> 3] >> (7 - (bit & 7)) & 1;
                bit++;
            }
    }
}

static bool masked(int mask, int x, int y)
{
    switch (mask) {
    case 0:
        return (x + y) % 2 == 0;
    case 1:
        return y % 2 == 0;
    case 2:
        return x % 3 == 0;
    case 3:
        return (x + y) % 3 == 0;
    case 4:
        return (x / 3 + y / 2) % 2 == 0;
    case 5:
        return x * y % 2 + x * y % 3 == 0;
    case 6:
        return (x * y % 2 + x * y % 3) % 2 == 0;
    default:
        return ((x + y) % 2 + x * y % 3) % 2 == 0;
    }
}

/* Every mask repeats after 12 modules both ways. */
static void apply(qr_t *q, int mask)
{
    uint8_t tile[12][12];
    for (int y = 0; y < 12; y++)
        for (int x = 0; x < 12; x++)
            tile[y][x] = masked(mask, x, y);
    uint8_t *m = q->modules;
    for (int y = 0, ty = 0; y < q->size; y++, ty = ty == 11 ? 0 : ty + 1)
        for (int x = 0, tx = 0; x < q->size; x++, m++, tx = tx == 11 ? 0 : tx + 1)
            if (!(*m & 2))
                *m ^= tile[ty][tx];
}

/* --- Penalty, section 7.8.3 --- */

/* Runs of five or more, and 1:1:3:1:1 with four light modules before or after it, where the
 * edge counts as light. The last eleven modules are the bits of `seen`. A counted pattern is not
 * counted again in part. */
static int line_penalty(const uint8_t *m, int step, int n)
{
    int score = 0, run = 0, counted = -7;
    unsigned seen = 0;
    for (int i = 0; i < n + 4; i++) {
        unsigned c = i < n ? m[i * step] & 1 : 0;
        if (i < n) {
            run = i && c == (seen & 1) ? run + 1 : 1;
            score += run == 5 ? 3 : run > 5;
        }
        seen = (seen << 1 | c) & 0x7FF;
        int end = seen == 0x05D ? i : seen == 0x5D0 ? i - 4 : -1;
        if (end >= counted + 7) {
            score += 40;
            counted = end;
        }
    }
    return score;
}

static int penalty(const qr_t *q)
{
    int n = q->size, score = 0, dark = 0;
    const uint8_t *m = q->modules;
    for (int i = 0; i < n; i++)
        score += line_penalty(m + i * n, 1, n) + line_penalty(m + i, n, n);
    for (int y = 0; y < n; y++)
        for (int x = 0; x < n; x++) {
            int c = m[y * n + x] & 1;
            dark += c;
            if (x + 1 < n && y + 1 < n && c == (m[y * n + x + 1] & 1) &&
                c == (m[(y + 1) * n + x] & 1) && c == (m[(y + 1) * n + x + 1] & 1))
                score += 3;
        }
    return score + abs(20 * dark - 10 * n * n) / (n * n) * 10;
}

bool qr_encode(qr_t *q, const char *text, size_t length, int version, int level, int mask)
{
    int room = qr_room(version, level);
    if (version < 1 || version > QR_VERSION_MAX || qr_bits(text, length, version) > room)
        return false;
    q->version = (uint8_t)version;
    q->level = (uint8_t)level;
    q->size = (uint8_t)(17 + 4 * version);
    stream(q, text, length, room);
    interleave(q);
    patterns(q);
    place(q);
    if (mask < 0) {
        int best = -1;
        for (int m = 0; m < 8; m++) {
            apply(q, m);
            int score = penalty(q);
            if (best < 0 || score < best) {
                best = score;
                mask = m;
            }
            apply(q, m);
        }
    }
    q->mask = (uint8_t)mask;
    apply(q, mask);
    information(q, false);
    return true;
}
