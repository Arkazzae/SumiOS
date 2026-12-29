/* Of the JPEG decoder only. */
#pragma once

#include "internal.h"

/* `side` is 8, 4, 2 or 1. `c` holds side x side coefficients row by row, `out` gets as many pixels. */
void picture_idct(int side, const int16_t *c, uint8_t *out);

/* Huffman coded data. The next bits are the high ones of `bits`. */
typedef struct {
    pieces_t in;
    uint32_t bits;
    int32_t left;
    int32_t made_up; /* Zeros of `left` that stand behind the end of the data. */
    uint8_t marker;  /* That ended the data, 0 for the end of the file. */
    bool stopped;
} bits_t;

/* A table as the file has it: 16 counts, then the symbols. Codes of up to 8 bits are looked up. */
typedef struct {
    uint16_t fast[256]; /* Length and symbol, 0 for a longer code. */
    const uint8_t *raw;
} codes_t;

bool picture_codes_valid(const uint8_t counts[16], int *symbols);
void picture_codes_make(codes_t *t, const uint8_t *raw);

void picture_bits_start(bits_t *b, uint32_t at);
void picture_bits_fill(picture_t *p, bits_t *b);

/* At least 16 bits after it, or as many zeros. */
static inline void bits_need(picture_t *p, bits_t *b)
{
    if (b->left < 16)
        picture_bits_fill(p, b);
}

static inline void bits_drop(bits_t *b, int n)
{
    b->bits <<= n;
    b->left -= n;
}

/* 1 to 16 bits that are there. */
static inline uint32_t bits_get(bits_t *b, int n)
{
    uint32_t v = b->bits >> (32 - n);
    bits_drop(b, n);
    return v;
}

static inline bool bits_over(const bits_t *b)
{
    return b->left < b->made_up;
}

int picture_codes_long(bits_t *b, const uint8_t *raw);

/* The next symbol, -1 for a code that the table does not have. */
static inline int symbol(picture_t *p, bits_t *b, const codes_t *t)
{
    bits_need(p, b);
    uint16_t e = t->fast[b->bits >> 24];
    if (!e)
        return picture_codes_long(b, t->raw);
    bits_drop(b, e >> 8);
    return e & 255;
}

/* The value of n bits, 1 to 15: half of them are negative. */
static inline int32_t signed_bits(picture_t *p, bits_t *b, int n)
{
    bits_need(p, b);
    int32_t v = (int32_t)bits_get(b, n);
    return v < 1 << (n - 1) ? v + 1 - (1 << n) : v;
}
