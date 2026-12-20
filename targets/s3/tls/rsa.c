/* Public RSA-2048 signature verification for the TLS client.
 * Only SHA-256, e = 65537, PKCS#1 v1.5 certificates and TLS RSA-PSS
 * with a 32-byte salt and MGF1-SHA256. RFC 8017, sections 8 and 9. */
#include "crypto.h"

enum { WORDS = TLS_MODULUS / 4 };
typedef uint32_t integer_t[WORDS];

static void read_number(integer_t x, const uint8_t bytes[TLS_MODULUS])
{
    for (unsigned i = 0; i < WORDS; ++i) {
        const uint8_t *p = bytes + TLS_MODULUS - 4 * (i + 1);
        x[i] = (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | p[2] << 8 | p[3];
    }
}

static bool smaller(const integer_t x, const integer_t y)
{
    for (unsigned i = WORDS; i-- > 0;)
        if (x[i] != y[i])
            return x[i] < y[i];
    return false;
}

static void reduce(integer_t x, uint32_t carry, const integer_t n)
{
    if (!carry && smaller(x, n))
        return;
    uint64_t borrow = 0;
    for (unsigned i = 0; i < WORDS; ++i) {
        uint64_t v = (uint64_t)x[i] - n[i] - borrow;
        x[i] = v;
        borrow = v >> 63;
    }
}

/* Montgomery product of two public values in [0,n). */
static void product(integer_t x, const integer_t y, const integer_t n, uint32_t factor)
{
    uint32_t t[2 * WORDS + 1] = {0};
    for (unsigned i = 0; i < WORDS; ++i) {
        uint64_t c = 0;
        for (unsigned j = 0; j < WORDS; ++j) {
            c += (uint64_t)x[i] * y[j] + t[i + j];
            t[i + j] = c;
            c >>= 32;
        }
        t[i + WORDS] = c;
    }
    for (unsigned i = 0; i < WORDS; ++i) {
        uint32_t m = t[i] * factor;
        uint64_t c = 0;
        for (unsigned j = 0; j < WORDS; ++j) {
            c += (uint64_t)m * n[j] + t[i + j];
            t[i + j] = c;
            c >>= 32;
        }
        for (unsigned j = i + WORDS; c && j <= 2 * WORDS; ++j) {
            c += t[j];
            t[j] = c;
            c >>= 32;
        }
    }
    memcpy(x, t + WORDS, sizeof(integer_t));
    reduce(x, t[2 * WORDS], n);
}

static bool verify_pss(uint8_t *em, const uint8_t *hash)
{
    enum { DB = TLS_MODULUS - 33, SALT = DB - 32 };
    if ((em[0] & 128) || em[TLS_MODULUS - 1] != 0xbc)
        return false;
    uint8_t buf[72] = {0}, digest[32];
    memcpy(buf, em + DB, 32);
    for (unsigned i = 0; i < DB; ++i) {
        if (i % 32 == 0) {
            buf[35] = i / 32;
            tls_hash(buf, 36, digest);
        }
        em[i] ^= digest[i % 32];
    }
    em[0] &= 127;
    for (unsigned i = 0; i < SALT - 1; ++i)
        if (em[i])
            return false;
    if (em[SALT - 1] != 1)
        return false;
    memset(buf, 0, 8);
    memcpy(buf + 8, hash, 32);
    memcpy(buf + 40, em + SALT, 32);
    tls_hash(buf, sizeof buf, digest);
    return tls_equal(em + DB, digest, 32);
}

bool tls_rsa_check(const tls_rsa_t *key, bool pss, const uint8_t hash[32],
                   const uint8_t signature[TLS_MODULUS])
{
    integer_t n, s, x;
    if (!(key->n[0] & 128) || !(key->n[TLS_MODULUS - 1] & 1))
        return false;
    read_number(n, key->n);
    read_number(s, signature);
    if (!smaller(s, n))
        return false;
    uint32_t inverse = 1;
    for (unsigned i = 0; i < 5; ++i)
        inverse *= 2 - n[0] * inverse;
    memcpy(x, s, sizeof x);
    /* Convert s to sR. The final multiplication by ordinary s removes R. */
    for (unsigned i = 0; i < 32 * WORDS; ++i) {
        uint32_t carry = 0;
        for (unsigned j = 0; j < WORDS; ++j) {
            uint32_t top = x[j] >> 31;
            x[j] = x[j] << 1 | carry;
            carry = top;
        }
        reduce(x, carry, n);
    }
    for (unsigned i = 0; i < 16; ++i)
        product(x, x, n, 0u - inverse);
    product(x, s, n, 0u - inverse);
    uint8_t em[TLS_MODULUS];
    for (unsigned i = 0; i < TLS_MODULUS; ++i)
        em[TLS_MODULUS - 1 - i] = x[i / 4] >> (8 * (i % 4));
    if (pss)
        return verify_pss(em, hash);
    static const uint8_t prefix[] = {
        0, 0x30,0x31,0x30,0x0d,0x06,0x09,0x60,0x86,0x48,0x01,0x65,0x03,0x04,0x02,0x01,0x05,0,0x04,0x20
    };
    unsigned end = TLS_MODULUS - 32 - sizeof prefix;
    if (em[0] || em[1] != 1)
        return false;
    for (unsigned i = 2; i < end; ++i)
        if (em[i] != 255)
            return false;
    return !memcmp(em + end, prefix, sizeof prefix) && tls_equal(em + end + sizeof prefix, hash, 32);
}
