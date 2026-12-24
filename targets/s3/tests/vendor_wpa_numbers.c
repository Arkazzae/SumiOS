#include "vendor_wpa_numbers.h"
#include "utils/includes.h"
#include "utils/common.h"
#include "crypto/crypto.h"

enum { WIDE = 48, POINT = 64 };

static int wide(const struct crypto_bignum *n, uint8_t *out)
{
    return crypto_bignum_to_bin(n, out, WIDE, WIDE);
}

/* Up to three numbers of 48 octets, big-endian. */
static int on_numbers(unsigned what, struct crypto_bignum *n[3], uint8_t *out)
{
    struct crypto_bignum *r = crypto_bignum_init();
    int e = -1, size;
    switch (what) {
    case 'a': e = crypto_bignum_add(n[0], n[1], r); break;
    case 's': e = crypto_bignum_sub(n[0], n[1], r); break;
    case 'r': e = crypto_bignum_mod(n[0], n[1], r); break;
    case 'A': e = crypto_bignum_addmod(n[0], n[1], n[2], r); break;
    case 'm': e = crypto_bignum_mulmod(n[0], n[1], n[2], r); break;
    case 'q': e = crypto_bignum_sqrmod(n[0], n[1], r); break;
    case 'e': e = crypto_bignum_exptmod(n[0], n[1], n[2], r); break;
    case 'i': e = crypto_bignum_inverse(n[0], n[1], r); break;
    case '>': {
        uint8_t by[2];
        e = crypto_bignum_to_bin(n[1], by, 2, 2) < 0 ? -1 : crypto_bignum_rshift(n[0], by[0] << 8 | by[1], r);
        break;
    }
    /* The answer alone, 1 more than it is so that -1 has an octet. */
    case 'l': e = 0; size = crypto_bignum_legendre(n[0], n[1]); goto small;
    case 'c': e = 0; size = crypto_bignum_cmp(n[0], n[1]); goto small;
    case '0': e = 0; size = crypto_bignum_is_zero(n[0]) + 2 * crypto_bignum_is_one(n[0]) +
                            4 * crypto_bignum_is_odd(n[0]); goto small;
    case 'b': size = crypto_bignum_to_bin(n[0], out, 128, 0); goto done;
    case 'B': size = crypto_bignum_to_bin(n[0], out, 32, 32); goto done;
    case 'y': {
        struct crypto_bignum *y = crypto_ec_point_compute_y_sqr(NULL, n[0]);
        size = y ? wide(y, out) : -1;
        crypto_bignum_deinit(y, 1);
        goto done;
    }
    default: break;
    }
    size = e ? -1 : wide(r, out);
    goto done;
small:
    out[0] = (uint8_t)(size + 1);
    size = 1;
done:
    crypto_bignum_deinit(r, 1);
    return size;
}

/* Points of 64 octets. 64 zeros are the one at infinity. */
static struct crypto_ec_point *point(struct crypto_ec *e, const uint8_t *in)
{
    static const uint8_t none[POINT];
    return memcmp(in, none, POINT) ? crypto_ec_point_from_bin(e, in) : crypto_ec_point_init(e);
}

int numbers(unsigned what, const uint8_t *in, size_t size, uint8_t out[128])
{
    int n = -1;
    if (what < 128) {
        struct crypto_bignum *a[3] = {0};
        for (unsigned i = 0; i < 3 && (i + 1) * WIDE <= size; ++i)
            a[i] = crypto_bignum_init_set(in + i * WIDE, WIDE);
        n = on_numbers(what, a, out);
        for (unsigned i = 0; i < 3; ++i)
            crypto_bignum_deinit(a[i], 1);
        return n;
    }
    struct crypto_ec *e = crypto_ec_init(19);
    struct crypto_ec_point *p = point(e, in), *q = NULL, *r = crypto_ec_point_init(e), *swap;
    struct crypto_bignum *k = NULL;
    int error = !p;
    if (p && size == 2 * POINT)
        error = !(q = point(e, in + POINT));
    if (p && size == POINT + 32)
        k = crypto_bignum_init_set(in + POINT, 32);
    if (!error) {
        switch (what - 128) {
        case '+': error = crypto_ec_point_add(e, p, q, r); break;
        case '*': error = crypto_ec_point_mul(e, p, k, r); break;
        case '-': error = crypto_ec_point_invert(e, p); swap = p; p = r; r = swap; break;
        case '=': out[0] = (uint8_t)crypto_ec_point_cmp(e, p, q); n = 1; break;
        default: error = 1; break;
        }
        if (n < 0 && !error) {
            memset(out, 0, POINT);
            n = crypto_ec_point_is_at_infinity(e, r) || !crypto_ec_point_to_bin(e, r, out, out + 32) ? POINT : -1;
        }
    }
    crypto_bignum_deinit(k, 1);
    crypto_ec_point_deinit(p, 1);
    crypto_ec_point_deinit(q, 1);
    crypto_ec_point_deinit(r, 1);
    crypto_ec_deinit(e);
    return error ? -1 : n;
}
