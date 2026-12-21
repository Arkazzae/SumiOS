/* Helpers around the Montgomery product. Every loop runs a fixed number
 * of times and every choice is a mask. */
#include "bn.h"

const uint32_t bn_one[BN_MAX] = {1};

uint32_t bn_factor(uint32_t m0)
{
    uint32_t inverse = 1;
    for (unsigned i = 0; i < 5; ++i)
        inverse *= 2 - m0 * inverse;
    return 0u - inverse;
}

uint32_t bn_add(uint32_t *r, const uint32_t *a, const uint32_t *b, unsigned n)
{
    uint64_t carry = 0;
    for (unsigned i = 0; i < n; ++i) {
        carry += (uint64_t)a[i] + b[i];
        r[i] = (uint32_t)carry;
        carry >>= 32;
    }
    return (uint32_t)carry;
}

uint32_t bn_sub(uint32_t *r, const uint32_t *a, const uint32_t *b, unsigned n)
{
    uint64_t borrow = 0;
    for (unsigned i = 0; i < n; ++i) {
        uint64_t d = (uint64_t)a[i] - b[i] - borrow;
        r[i] = (uint32_t)d;
        borrow = d >> 63;
    }
    return (uint32_t)borrow;
}

void bn_select(uint32_t *r, const uint32_t *a, const uint32_t *b, uint32_t mask, unsigned n)
{
    for (unsigned i = 0; i < n; ++i)
        r[i] = b[i] ^ (mask & (a[i] ^ b[i]));
}

void bn_add_mod(uint32_t *r, const uint32_t *a, const uint32_t *b, const uint32_t *m, unsigned n)
{
    uint32_t carry = bn_add(r, a, b, n);
    /* Subtract m when the sum overflowed or is at least m. */
    uint64_t borrow = 0;
    for (unsigned i = 0; i < n; ++i)
        borrow = ((uint64_t)r[i] - m[i] - borrow) >> 63;
    uint32_t mask = 0u - ((carry | (uint32_t)(borrow ^ 1)) & 1);
    borrow = 0;
    for (unsigned i = 0; i < n; ++i) {
        uint64_t d = (uint64_t)r[i] - (m[i] & mask) - borrow;
        r[i] = (uint32_t)d;
        borrow = d >> 63;
    }
}

void bn_sub_mod(uint32_t *r, const uint32_t *a, const uint32_t *b, const uint32_t *m, unsigned n)
{
    uint32_t mask = 0u - bn_sub(r, a, b, n);
    uint64_t carry = 0;
    for (unsigned i = 0; i < n; ++i) {
        carry += (uint64_t)r[i] + (m[i] & mask);
        r[i] = (uint32_t)carry;
        carry >>= 32;
    }
}

void bn_mul(uint32_t *r, const uint32_t *a, unsigned n, const uint32_t *b, unsigned m)
{
    for (unsigned i = 0; i < n + m; ++i)
        r[i] = 0;
    for (unsigned i = 0; i < m; ++i) {
        uint64_t c = 0;
        for (unsigned j = 0; j < n; ++j) {
            c += (uint64_t)a[j] * b[i] + r[i + j];
            r[i + j] = (uint32_t)c;
            c >>= 32;
        }
        r[i + n] = (uint32_t)c;
    }
}

uint32_t bn_less(const uint32_t *a, const uint32_t *b, unsigned n)
{
    uint64_t borrow = 0;
    for (unsigned i = 0; i < n; ++i)
        borrow = ((uint64_t)a[i] - b[i] - borrow) >> 63;
    return 0u - (uint32_t)borrow;
}

uint32_t bn_zero(const uint32_t *x, unsigned n)
{
    uint32_t any = 0;
    for (unsigned i = 0; i < n; ++i)
        any |= x[i];
    return (uint32_t)(((uint64_t)any - 1) >> 32);
}

uint32_t bn_equal(const uint32_t *a, const uint32_t *b, unsigned n)
{
    uint32_t any = 0;
    for (unsigned i = 0; i < n; ++i)
        any |= a[i] ^ b[i];
    return (uint32_t)(((uint64_t)any - 1) >> 32);
}

bool bn_read(uint32_t *x, unsigned n, const uint8_t *bytes, size_t size)
{
    for (unsigned i = 0; i < n; ++i)
        x[i] = 0;
    for (size_t i = 0; i < size; ++i) {
        size_t at = size - 1 - i;
        if (i >= 4 * (size_t)n) {
            if (bytes[at])
                return false;
            continue;
        }
        x[i / 4] |= (uint32_t)bytes[at] << (8 * (i % 4));
    }
    return true;
}

void bn_write(uint8_t *bytes, size_t size, const uint32_t *x, unsigned n)
{
    for (size_t i = 0; i < size; ++i)
        bytes[size - 1 - i] = i < 4 * (size_t)n ? (uint8_t)(x[i / 4] >> (8 * (i % 4))) : 0;
}
