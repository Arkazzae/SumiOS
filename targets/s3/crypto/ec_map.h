/* Points of P-256 from field values, for password-based key exchange
 * (WPA3 SAE, IEEE 802.11-2020 12.4.4.2). Every operation takes the same
 * steps for any input: no branch and no table index depends on a value.
 * Each long one is a job in bounded steps, like those of ec.h. */
#pragma once
#include "ec.h"

enum { EC_MAP_WORDS = 8 };

typedef struct {
    const uint32_t *exponent;  /* of the power being computed */
    uint32_t base[EC_MAP_WORDS], power[EC_MAP_WORDS];
    uint32_t x[EC_MAP_WORDS], y[EC_MAP_WORDS];     /* the first candidate */
    uint32_t other[EC_MAP_WORDS], right[EC_MAP_WORDS];
    uint32_t good, odd;
    uint16_t bit;
    uint8_t stage;
} ec_map_t;

/* The point with this x-coordinate, 32 octets, big-endian. */
void ec_lift_start(ec_map_t *j, const uint8_t x[32]);
/* The simplified SWU map (RFC 9380 6.6.2, Z = -10) of 48 octets,
 * big-endian, reduced modulo p. Every value has a point. */
void ec_map_start(ec_map_t *j, const uint8_t value[48]);
/* Spends about budget 32-bit multiply-adds. True once finished. */
bool ec_map_step(ec_map_t *j, unsigned budget);
/* The point whose y has the parity of `odd`. Returns all ones, or zero if
 * x is not below p or no point has it; then *p is not on the curve. */
uint32_t ec_lift_result(ec_map_t *j, uint32_t odd, ec_point_t *p);
void ec_map_result(ec_map_t *j, ec_point_t *p);

/* p = mask ? other : p, with mask all ones or zero. */
void ec_point_choose(ec_point_t *p, const ec_point_t *other, uint32_t mask);
/* The inverse of 04 || x || y, in place. */
void ec_negate(uint8_t point[65]);
/* r = a + b mod n for a, b < n, big-endian. */
void ec_scalar_add(uint8_t r[32], const uint8_t a[32], const uint8_t b[32]);
/* k = k mod (n - 1) + 1 for any 32 octets: a scalar for ec_mul_start. */
void ec_scalar_fold(uint8_t k[32]);
