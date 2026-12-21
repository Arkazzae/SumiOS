/* p256.h on the shared curve code. ec.c reads and writes SEC 1 points
 * with the 0x04 prefix; LE Secure Connections leaves it out, so the
 * octets pass through a 65-octet buffer here. */
#include "p256.h"
#include <string.h>

/* One run of the plain functions. Each step stays near this budget, and
 * nothing else runs while they work, so it only bounds the loop. */
enum { WHOLE = 1u << 30 };

static void wipe(void *p, size_t n)
{
    volatile uint8_t *bytes = p;
    while (n--)
        *bytes++ = 0;
}

/* The peer's key as a projective point: both coordinates below p and on
 * the curve. The affine form has no encoding for the identity. */
static bool read_point(ec_point_t *p, const uint8_t public_key[64])
{
    uint8_t point[65];
    point[0] = 4;
    memcpy(point + 1, public_key, 64);
    return ec_point_read(&ec_p256, p, point, sizeof point);
}

void ble_p256_clear(ble_p256_job_t *j)
{
    wipe(j, sizeof *j);
}

bool ble_p256_public_start(ble_p256_job_t *j, const uint8_t secret[32])
{
    ble_p256_clear(j);
    if (!ec_scalar_ok(&ec_p256, secret))
        return false;
    ec_mul_start(&j->ec, &ec_p256, secret, NULL);
    return true;
}

bool ble_p256_shared_start(ble_p256_job_t *j, const uint8_t secret[32],
                           const uint8_t public_key[64])
{
    ble_p256_clear(j);
    ec_point_t q;
    if (!ec_scalar_ok(&ec_p256, secret) || !read_point(&q, public_key))
        return false;
    ec_mul_start(&j->ec, &ec_p256, secret, &q);
    j->shared = true;
    return true;
}

bool ble_p256_step(ble_p256_job_t *j, unsigned budget)
{
    /* ec_step reads the curve before anything else, and a budget of zero
     * would never finish. */
    if (!j->ec.curve)
        return true;
    return ec_step(&j->ec, budget ? budget : 1);
}

bool ble_p256_result(ble_p256_job_t *j, uint8_t *out)
{
    uint8_t point[65];
    bool shared = j->shared;
    bool ok = j->ec.curve && ec_mul_result(&j->ec, point);
    ble_p256_clear(j);
    if (ok)
        memcpy(out, point + 1, shared ? 32 : 64);
    /* For a shared job the Y coordinate is secret too. */
    wipe(point, sizeof point);
    return ok;
}

static bool finish(ble_p256_job_t *j, uint8_t *out)
{
    while (!ble_p256_step(j, WHOLE)) {
    }
    return ble_p256_result(j, out);
}

bool ble_p256_public(const uint8_t secret[32], uint8_t public_key[64])
{
    ble_p256_job_t j;
    if (!ble_p256_public_start(&j, secret))
        return false;
    return finish(&j, public_key);
}

bool ble_p256_valid(const uint8_t public_key[64])
{
    ec_point_t q;
    return read_point(&q, public_key);
}

bool ble_p256_shared(const uint8_t secret[32], const uint8_t public_key[64], uint8_t x[32])
{
    ble_p256_job_t j;
    if (!ble_p256_shared_start(&j, secret, public_key))
        return false;
    return finish(&j, x);
}
