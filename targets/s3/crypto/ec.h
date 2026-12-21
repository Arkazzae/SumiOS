/* NIST P-256 and P-384 (SP 800-186 section 3.2.1), y^2 = x^3 - 3x + b.
 * Secret scalars run in constant time. Long operations are jobs that
 * advance in bounded steps so a cooperative scheduler keeps running.
 * Nothing here knows about TLS: Bluetooth LE Secure Connections (P-256
 * ECDH) and WPA3-SAE (point arithmetic on P-256) can share it. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum { EC_WORDS = 12, EC_BYTES = 48 };
typedef struct ec_curve ec_curve_t;
extern const ec_curve_t ec_p256, ec_p384;

/* Projective X:Y:Z in the Montgomery domain. Z = 0 is the identity. */
typedef struct {
    uint32_t x[EC_WORDS], y[EC_WORDS], z[EC_WORDS];
} ec_point_t;

size_t ec_size(const ec_curve_t *c);
/* An uncompressed point 04 || x || y that lies on the curve. */
bool ec_point_read(const ec_curve_t *c, ec_point_t *p, const uint8_t *bytes, size_t size);
/* 04 || x || y, 1 + 2 * ec_size bytes. False for the identity. */
bool ec_point_write(const ec_curve_t *c, const ec_point_t *p, uint8_t *bytes);
/* Complete addition: any inputs, including equal points and the identity. */
void ec_add(const ec_curve_t *c, ec_point_t *r, const ec_point_t *a, const ec_point_t *b);
/* 1 <= k < n, big-endian, ec_size bytes. Constant time. */
bool ec_scalar_ok(const ec_curve_t *c, const uint8_t *k);

typedef struct {
    const ec_curve_t *curve;
    uint8_t kind, stage;
    uint16_t bit;
    ec_point_t r, a, b;
    uint32_t k[EC_WORDS], l[EC_WORDS], u[EC_WORDS], v[EC_WORDS], w[EC_WORDS];
} ec_job_t;

/* k * P, or k * G when p is NULL. k must pass ec_scalar_ok. */
void ec_mul_start(ec_job_t *j, const ec_curve_t *c, const uint8_t *k, const ec_point_t *p);
/* ECDSA (FIPS 186-5 section 6.4). The hash is cut to the order's length.
 * r and s are ec_size bytes each. Public inputs, variable checks. */
bool ec_verify_start(ec_job_t *j, const ec_curve_t *c, const ec_point_t *q, const uint8_t *hash,
                     size_t hash_size, const uint8_t *r, const uint8_t *s);
/* d is the private key and k the per-signature secret, both checked with
 * ec_scalar_ok. The caller derives k, for example as in RFC 6979. */
bool ec_sign_start(ec_job_t *j, const ec_curve_t *c, const uint8_t *d, const uint8_t *k,
                   const uint8_t *hash, size_t hash_size);
/* Spends about budget 32-bit multiply-adds per call. True once finished. */
bool ec_step(ec_job_t *j, unsigned budget);
/* Each clears the job. */
bool ec_mul_result(ec_job_t *j, uint8_t *point);
bool ec_verify_result(ec_job_t *j);
bool ec_sign_result(ec_job_t *j, uint8_t *r, uint8_t *s);
void ec_clear(ec_job_t *j);
