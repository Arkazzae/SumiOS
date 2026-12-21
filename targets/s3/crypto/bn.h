/* Constant-time multi-word arithmetic for odd moduli up to 4096 bits.
 * Numbers are little-endian arrays of 32-bit words. Timing depends only
 * on the word count, never on the values. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum { BN_MAX = 128 };
/* The number one, for leaving the Montgomery domain. */
extern const uint32_t bn_one[BN_MAX];

/* -m^-1 mod 2^32 for an odd low word m0. */
uint32_t bn_factor(uint32_t m0);
/* Hook for the RSA accelerator: r = a * b / 2^(32n) mod m for a, b < m.
 * r may alias a or b. bn_soft.c is the portable version. */
void bn_mont(uint32_t *r, const uint32_t *a, const uint32_t *b, const uint32_t *m,
             uint32_t factor, unsigned n);

uint32_t bn_add(uint32_t *r, const uint32_t *a, const uint32_t *b, unsigned n);
uint32_t bn_sub(uint32_t *r, const uint32_t *a, const uint32_t *b, unsigned n);
/* r = a + b mod m and r = a - b mod m for a, b < m. */
void bn_add_mod(uint32_t *r, const uint32_t *a, const uint32_t *b, const uint32_t *m, unsigned n);
void bn_sub_mod(uint32_t *r, const uint32_t *a, const uint32_t *b, const uint32_t *m, unsigned n);
/* r = a * b with n and m words, r holding n + m words and no alias. */
void bn_mul(uint32_t *r, const uint32_t *a, unsigned n, const uint32_t *b, unsigned m);
/* r = mask ? a : b, with mask all ones or zero. */
void bn_select(uint32_t *r, const uint32_t *a, const uint32_t *b, uint32_t mask, unsigned n);
/* Masks: all ones when a < b, when x is zero and when a equals b. */
uint32_t bn_less(const uint32_t *a, const uint32_t *b, unsigned n);
uint32_t bn_zero(const uint32_t *x, unsigned n);
uint32_t bn_equal(const uint32_t *a, const uint32_t *b, unsigned n);

/* Big-endian bytes. Reading fails when the value needs more than n words. */
bool bn_read(uint32_t *x, unsigned n, const uint8_t *bytes, size_t size);
void bn_write(uint8_t *bytes, size_t size, const uint32_t *x, unsigned n);
