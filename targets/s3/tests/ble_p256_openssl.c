/* Host tests only: the P-256 interface of ../ble/p256.h on OpenSSL's
 * EC_GROUP and EC_POINT calls. Firmware never links this file. */
#include "../ble/p256.h"
#include <openssl/bn.h>
#include <openssl/ec.h>
#include <openssl/obj_mac.h>

static EC_POINT *point(const EC_GROUP *g, const uint8_t key[64], BN_CTX *ctx)
{
    BIGNUM *x = BN_bin2bn(key, 32, NULL), *y = BN_bin2bn(key + 32, 32, NULL);
    BIGNUM *p = BN_new();
    EC_POINT *q = EC_POINT_new(g);
    bool ok = x && y && p && q && EC_GROUP_get_curve(g, p, NULL, NULL, ctx) == 1 &&
              BN_cmp(x, p) < 0 && BN_cmp(y, p) < 0 &&
              EC_POINT_set_affine_coordinates(g, q, x, y, ctx) == 1 &&
              EC_POINT_is_on_curve(g, q, ctx) == 1;
    BN_free(x);
    BN_free(y);
    BN_free(p);
    if (!ok) {
        EC_POINT_free(q);
        return NULL;
    }
    return q;
}

static bool scalar_mul(const uint8_t secret[32], const uint8_t *base, uint8_t *out, bool both)
{
    EC_GROUP *g = EC_GROUP_new_by_curve_name(NID_X9_62_prime256v1);
    BN_CTX *ctx = BN_CTX_new();
    BIGNUM *k = BN_bin2bn(secret, 32, NULL), *x = BN_new(), *y = BN_new();
    EC_POINT *q = g ? EC_POINT_new(g) : NULL, *b = NULL;
    bool ok = g && ctx && k && x && y && q && !BN_is_zero(k) &&
              BN_cmp(k, EC_GROUP_get0_order(g)) < 0;
    if (ok && base) {
        b = point(g, base, ctx);
        ok = b != NULL;
    }
    ok = ok && EC_POINT_mul(g, q, base ? NULL : k, b, base ? k : NULL, ctx) == 1 &&
         !EC_POINT_is_at_infinity(g, q) &&
         EC_POINT_get_affine_coordinates(g, q, x, y, ctx) == 1 && BN_bn2binpad(x, out, 32) == 32 &&
         (!both || BN_bn2binpad(y, out + 32, 32) == 32);
    EC_POINT_free(b);
    EC_POINT_free(q);
    BN_clear_free(k);
    BN_free(x);
    BN_free(y);
    BN_CTX_free(ctx);
    EC_GROUP_free(g);
    return ok;
}

bool ble_p256_public(const uint8_t secret[32], uint8_t public_key[64])
{
    return scalar_mul(secret, NULL, public_key, true);
}

bool ble_p256_valid(const uint8_t public_key[64])
{
    EC_GROUP *g = EC_GROUP_new_by_curve_name(NID_X9_62_prime256v1);
    BN_CTX *ctx = BN_CTX_new();
    EC_POINT *q = g && ctx ? point(g, public_key, ctx) : NULL;
    bool ok = q != NULL;
    EC_POINT_free(q);
    BN_CTX_free(ctx);
    EC_GROUP_free(g);
    return ok;
}

bool ble_p256_shared(const uint8_t secret[32], const uint8_t public_key[64], uint8_t x[32])
{
    return scalar_mul(secret, public_key, x, false);
}
