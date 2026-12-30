/* Arithmetic flags shared by the interpreter and the copy loops. */
#pragma once
#include "internal.h"
static inline void nz(gba_cpu_t *c, uint32_t v)
{
    c->neg = c->zero = v;
}
static inline uint32_t plus(gba_cpu_t *c, uint32_t a, uint32_t b)
{
    uint32_t v = a + b;
    c->carry = v < a;
    c->over = ~(a ^ b) & (a ^ v);
    nz(c, v);
    return v;
}
static inline uint32_t minus(gba_cpu_t *c, uint32_t a, uint32_t b)
{
    uint32_t v = a - b;
    c->carry = a >= b;
    c->over = (a ^ b) & (a ^ v);
    nz(c, v);
    return v;
}
/* A Thumb immediate has no sign bit. Only a change of sign from positive to
 * negative on addition, or the reverse on subtraction, can set V. */
static inline uint32_t plus_small(gba_cpu_t *c, uint32_t a, unsigned b)
{
    uint32_t v = a + b;
    c->carry = v < a;
    c->over = ~a & v;
    nz(c, v);
    return v;
}
static inline uint32_t minus_small(gba_cpu_t *c, uint32_t a, unsigned b)
{
    uint32_t v = a - b;
    c->carry = a >= b;
    c->over = a & ~v;
    nz(c, v);
    return v;
}
