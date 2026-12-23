/* The supplicant's map to the curve, which it keeps to itself. */
#include "src/common/sae.c"

struct crypto_ec_point *theirs_sswu(struct crypto_ec *ec, const struct crypto_bignum *u)
{
    return sswu(ec, IANA_SECP256R1, u);
}
