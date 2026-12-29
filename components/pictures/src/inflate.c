#include "inflate.h"

enum { NEXT_BLOCK, STORED, CODES, END };

void picture_inflate_start(inflate_t *z)
{
    z->written = z->bits = z->stored = 0;
    z->left = z->made_up = 0;
    z->stage = NEXT_BLOCK;
    z->last = false;
}

/* At least n bits, at most 24. Behind the end come zeros. */
static inline void need(picture_t *p, inflate_t *z, int n)
{
    while (z->left < n) {
        int c = z->next(p);
        if (c < 0) {
            z->made_up += 8;
            c = 0;
        }
        z->bits |= (uint32_t)c << z->left;
        z->left += 8;
    }
}

static inline uint32_t get(picture_t *p, inflate_t *z, int n)
{
    if (!n)
        return 0;
    need(p, z, n);
    uint32_t v = z->bits & ((1u << n) - 1);
    z->bits >>= n;
    z->left -= n;
    return v;
}

/* Whether bits were used that the data does not have. */
static inline bool over(const inflate_t *z)
{
    return z->left < z->made_up;
}

static uint32_t reversed(uint32_t code, int n)
{
    uint32_t r = 0;
    for (; n; n--, code >>= 1)
        r = r << 1 | (code & 1);
    return r;
}

/* Tables for codes with these lengths. An incomplete code is fine, only one with too many is not. */
static bool make(const uint8_t *length, int n, uint16_t *fast, int fast_bits, uint16_t count[16],
                 uint16_t *symbols, uint8_t *small_symbols)
{
    uint16_t at[16], code[16];
    int free_codes = 1;
    memset(count, 0, 16 * sizeof *count);
    memset(fast, 0, sizeof *fast << fast_bits);
    for (int i = 0; i < n; i++)
        count[length[i]]++;
    count[0] = 0;
    at[1] = code[1] = 0;
    for (int i = 1; i < 16; i++) {
        free_codes = 2 * free_codes - count[i];
        if (free_codes < 0)
            return false;
        if (i < 15) {
            at[i + 1] = (uint16_t)(at[i] + count[i]);
            code[i + 1] = (uint16_t)((code[i] + count[i]) << 1);
        }
    }
    for (int i = 0; i < n; i++) {
        int size = length[i];
        if (!size)
            continue;
        if (symbols)
            symbols[at[size]++] = (uint16_t)i;
        else
            small_symbols[at[size]++] = (uint8_t)i;
        uint32_t c = code[size]++;
        if (size <= fast_bits)
            for (uint32_t k = reversed(c, size); k < 1u << fast_bits; k += 1u << size)
                fast[k] = (uint16_t)(size << 9 | i);
    }
    return true;
}

/* Bit by bit, for a code that is not in the fast table. -1 when there is none. */
static int slow(inflate_t *z, const uint16_t count[16], const uint16_t *symbols,
                const uint8_t *small_symbols)
{
    uint32_t code = 0, first = 0, index = 0;
    for (int n = 1; n < 16; n++) {
        code |= z->bits >> (n - 1) & 1;
        if (code < first + count[n]) {
            z->bits >>= n;
            z->left -= n;
            index += code - first;
            return symbols ? symbols[index] : small_symbols[index];
        }
        index += count[n];
        first = (first + count[n]) << 1;
        code <<= 1;
    }
    return -1;
}

static inline int length_symbol(picture_t *p, inflate_t *z)
{
    need(p, z, 15);
    uint16_t e = z->lengths.fast[z->bits & 511];
    if (!e)
        return slow(z, z->lengths.count, z->lengths.symbol, NULL);
    z->bits >>= e >> 9;
    z->left -= e >> 9;
    return e & 511;
}

static inline int distance_symbol(picture_t *p, inflate_t *z)
{
    need(p, z, 15);
    uint16_t e = z->distances.fast[z->bits & 63];
    if (!e)
        return slow(z, z->distances.count, NULL, z->distances.symbol);
    z->bits >>= e >> 9;
    z->left -= e >> 9;
    return e & 511;
}

static bool set_codes(inflate_t *z, const uint8_t *lengths, int n, int distances)
{
    return make(lengths, n, z->lengths.fast, 9, z->lengths.count, z->lengths.symbol, NULL) &&
           make(lengths + n, distances, z->distances.fast, 6, z->distances.count, NULL,
                z->distances.symbol);
}

static bool fixed_codes(inflate_t *z)
{
    uint8_t lengths[288 + 30];
    memset(lengths, 8, 144);
    memset(lengths + 144, 9, 112);
    memset(lengths + 256, 7, 24);
    memset(lengths + 280, 8, 8);
    memset(lengths + 288, 5, 30);
    return set_codes(z, lengths, 288, 30);
}

static bool read_codes(picture_t *p, inflate_t *z)
{
    static const uint8_t order[19] = {16, 17, 18, 0, 8,  7, 9,  6, 10, 5,
                                      11, 4,  12, 3, 13, 2, 14, 1, 15};
    uint8_t lengths[286 + 30 + 138];
    int n = (int)get(p, z, 5) + 257, distances = (int)get(p, z, 5) + 1, given = (int)get(p, z, 4) + 4;
    if (n > 286 || distances > 30)
        return false;
    memset(lengths, 0, 19);
    for (int i = 0; i < given; i++)
        lengths[order[i]] = (uint8_t)get(p, z, 3);
    /* The tables for lengths hold this code meanwhile. */
    if (!make(lengths, 19, z->lengths.fast, 9, z->lengths.count, z->lengths.symbol, NULL))
        return false;
    for (int i = 0; i < n + distances;) {
        int s = length_symbol(p, z), times = 1, value = s;
        if (s < 0 || over(z))
            return false;
        if (s == 16) {
            if (!i)
                return false;
            value = lengths[i - 1];
            times = 3 + (int)get(p, z, 2);
        } else if (s > 16) {
            value = 0;
            times = s == 17 ? 3 + (int)get(p, z, 3) : 11 + (int)get(p, z, 7);
        }
        if (i + times > n + distances)
            return false;
        while (times--)
            lengths[i++] = (uint8_t)value;
    }
    return lengths[256] && set_codes(z, lengths, n, distances);
}

static bool begin_block(picture_t *p, inflate_t *z)
{
    z->last = get(p, z, 1);
    uint32_t kind = get(p, z, 2);
    if (kind == 0) {
        z->bits >>= z->left & 7;
        z->left &= ~7;
        uint32_t size = get(p, z, 16), check = get(p, z, 16);
        z->stored = size;
        z->stage = STORED;
        return size == (check ^ 0xFFFF) && !over(z);
    }
    z->stage = CODES;
    return kind == 1 ? fixed_codes(z) : kind == 2 && read_codes(p, z);
}

inflate_result_t picture_inflate(picture_t *p, inflate_t *z, uint32_t least)
{
    static const uint16_t length_base[29] = {3,  4,  5,  6,  7,  8,  9,  10,  11,  13,
                                             15, 17, 19, 23, 27, 31, 35, 43,  51,  59,
                                             67, 83, 99, 115, 131, 163, 195, 227, 258};
    static const uint8_t length_bits[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2,
                                            2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
    static const uint16_t distance_base[30] = {
        1,   2,   3,   4,   5,   7,    9,    13,   17,   25,   33,   49,   65,    97,    129,
        193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
    uint8_t *ring = z->ring;
    uint32_t mask = z->mask, start = z->written;
    while (z->written - start < least && p->work > 0) { /* Blocks may be empty. */
        if (over(z))
            return INFLATE_DAMAGED;
        if (z->stage == END)
            return INFLATE_DONE;
        if (z->stage == NEXT_BLOCK) {
            if (z->last) {
                z->stage = END;
                continue;
            }
            p->work -= 120; /* For its tables. */
            if (!begin_block(p, z))
                return INFLATE_DAMAGED;
        } else if (z->stage == STORED) {
            for (; z->stored && z->written - start < least; z->stored--) {
                ring[z->written & mask] = (uint8_t)get(p, z, 8);
                if (over(z))
                    return INFLATE_DAMAGED;
                z->written++;
            }
            if (!z->stored)
                z->stage = NEXT_BLOCK;
        } else {
            int s = length_symbol(p, z);
            if (s < 0 || s > 285)
                return INFLATE_DAMAGED;
            if (s < 256) {
                ring[z->written++ & mask] = (uint8_t)s;
                continue;
            }
            if (s == 256) {
                z->stage = NEXT_BLOCK;
                continue;
            }
            uint32_t length = length_base[s - 257] + get(p, z, length_bits[s - 257]);
            int d = distance_symbol(p, z);
            if (d < 0 || d > 29)
                return INFLATE_DAMAGED;
            uint32_t distance = distance_base[d] + get(p, z, d < 4 ? 0 : d / 2 - 1);
            if (distance > z->written || distance > mask + 1)
                return INFLATE_DAMAGED;
            for (uint32_t from = z->written - distance; length; length--)
                ring[z->written++ & mask] = ring[from++ & mask];
        }
    }
    return INFLATE_MORE;
}
