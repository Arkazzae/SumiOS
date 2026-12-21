/* RSA signatures, RFC 8017 sections 8 and 9, for moduli of 2048 to
 * 4096 bits. Verification works on public values in steps. Signing uses
 * the Chinese remainder theorem with a Montgomery ladder over every bit
 * of each private exponent, so its timing depends only on key sizes. */
#include "crypto.h"

static void read_words(uint32_t *x, unsigned words, const uint8_t *bytes, size_t size)
{
    bn_read(x, words, bytes, size);
}

/* x = 2x mod m for x < m. */
static void twice(uint32_t *x, const uint32_t *m, unsigned words)
{
    bn_add_mod(x, x, x, m, words);
}

bool tls_rsa_start(tls_rsa_job_t *j, const uint8_t *n, size_t n_size, uint32_t e,
                   const uint8_t *sig, size_t sig_size)
{
    memset(j, 0, sizeof *j);
    uint32_t m[BN_MAX];
    if (n_size < TLS_RSA_MIN || n_size > TLS_RSA_BYTES || !(n[0] & (n_size == TLS_RSA_MIN ? 128 : 255)) ||
        !(n[n_size - 1] & 1) || e < 3 || !(e & 1) || sig_size != n_size)
        return false;
    j->words = (n_size + 3) / 4;
    j->e = e;
    read_words(m, j->words, n, n_size);
    read_words(j->base, j->words, sig, sig_size);
    if (!bn_less(j->base, m, j->words))
        return false;
    j->bit = 32 * j->words;
    return true;
}

/* Stage 0 turns s into s * R mod n by doubling. Stage 1 raises it to e. */
bool tls_rsa_step(tls_rsa_job_t *j, const uint8_t *n, size_t n_size, unsigned budget)
{
    if (!j->words)
        return true;
    uint32_t m[BN_MAX];
    unsigned w = j->words;
    read_words(m, w, n, n_size);
    uint32_t factor = bn_factor(m[0]);
    while (budget && j->stage < 2) {
        if (j->stage == 0) {
            if (j->bit) {
                twice(j->base, m, w);
                --j->bit;
                budget = budget > 3 * w ? budget - 3 * w : 0;
                continue;
            }
            memcpy(j->acc, j->base, 4 * w);
            j->bit = 31;
            while (!((j->e >> j->bit) & 1))
                --j->bit;
            j->stage = 1;
        }
        if (j->bit) {
            --j->bit;
            bn_mont(j->acc, j->acc, j->acc, m, factor, w);
            if ((j->e >> j->bit) & 1)
                bn_mont(j->acc, j->acc, j->base, m, factor, w);
            budget = budget > 4 * w * w ? budget - 4 * w * w : 0;
        } else {
            bn_mont(j->acc, j->acc, bn_one, m, factor, w);
            j->stage = 2;
        }
    }
    return j->stage == 2;
}

static void mgf(unsigned hash_size, const uint8_t *seed, uint8_t *out, size_t size)
{
    uint8_t block[TLS_HASH_MAX + 4], mask[TLS_HASH_MAX];
    memcpy(block, seed, hash_size);
    for (uint32_t counter = 0; size; ++counter) {
        for (unsigned i = 0; i < 4; ++i)
            block[hash_size + i] = counter >> (24 - 8 * i);
        tls_hash(hash_size, block, hash_size + 4, mask);
        size_t take = size < hash_size ? size : hash_size;
        for (size_t i = 0; i < take; ++i)
            *out++ ^= mask[i];
        size -= take;
    }
}

static void pss_hash(unsigned hash_size, const uint8_t *hash, const uint8_t *salt, size_t salt_size,
                     uint8_t *out)
{
    static const uint8_t zeros[8];
    tls_digest_t d;
    tls_digest_begin(&d, hash_size);
    tls_digest_add(&d, zeros, 8);
    tls_digest_add(&d, hash, hash_size);
    tls_digest_add(&d, salt, salt_size);
    tls_digest_end(&d, out);
}

static const uint8_t *digest_info(unsigned hash_size)
{
    /* DER DigestInfo prefixes for SHA-256, SHA-384 and SHA-512, NULL parameters. */
    static const uint8_t prefix[3][19] = {
        {0x30,0x31,0x30,0x0d,0x06,0x09,0x60,0x86,0x48,0x01,0x65,0x03,0x04,0x02,0x01,0x05,0x00,0x04,0x20},
        {0x30,0x41,0x30,0x0d,0x06,0x09,0x60,0x86,0x48,0x01,0x65,0x03,0x04,0x02,0x02,0x05,0x00,0x04,0x30},
        {0x30,0x51,0x30,0x0d,0x06,0x09,0x60,0x86,0x48,0x01,0x65,0x03,0x04,0x02,0x03,0x05,0x00,0x04,0x40},
    };
    return prefix[hash_size == 32 ? 0 : hash_size == 48 ? 1 : 2];
}

/* Bits of the modulus minus one, the size of the PSS encoding. */
static unsigned em_bits(const uint8_t *n, size_t n_size)
{
    unsigned top = 8;
    while (!((n[0] >> (top - 1)) & 1))
        --top;
    return 8 * (n_size - 1) + top - 1;
}

bool tls_rsa_result(tls_rsa_job_t *j, const uint8_t *n, size_t n_size, int salt, unsigned hash_size,
                    const uint8_t *hash)
{
    uint8_t em[TLS_RSA_BYTES];
    bool ok = false;
    if (j->stage != 2 || (hash_size != 32 && hash_size != 48 && hash_size != 64))
        goto done;
    bn_write(em, n_size, j->acc, j->words);
    if (salt < 0) {
        size_t end = n_size - hash_size - 19;
        if (em[0] || em[1] != 1 || end < 11)
            goto done;
        for (size_t i = 2; i < end - 1; ++i)
            if (em[i] != 255)
                goto done;
        ok = !em[end - 1] && !memcmp(em + end, digest_info(hash_size), 19) &&
             tls_equal(em + end + 19, hash, hash_size);
        goto done;
    }
    /* EMSA-PSS-VERIFY, section 9.1.2. */
    unsigned bits = em_bits(n, n_size), size = (bits + 7) / 8, clear = 8 * size - bits;
    const uint8_t *e = em + n_size - size;
    if (n_size != size && em[0])
        goto done;
    if (size < hash_size + (unsigned)salt + 2 || e[size - 1] != 0xbc || (e[0] >> (8 - clear)))
        goto done;
    size_t db = size - hash_size - 1;
    uint8_t *mask = em + n_size - size;
    mgf(hash_size, e + db, mask, db);
    mask[0] &= 255 >> clear;
    size_t zeros = db - salt - 1;
    for (size_t i = 0; i < zeros; ++i)
        if (mask[i])
            goto done;
    if (mask[zeros] != 1)
        goto done;
    uint8_t check[TLS_HASH_MAX];
    pss_hash(hash_size, hash, mask + db - salt, salt, check);
    ok = tls_equal(check, e + db, hash_size);
done:
    vault_wipe(j, sizeof *j);
    vault_wipe(em, sizeof em);
    return ok;
}

void tls_rsa_encode(const tls_rsa_private_t *key, int salt_size, const uint8_t *salt, unsigned hash_size,
                    const uint8_t *hash, uint8_t *io)
{
    size_t k = key->n_size;
    if (salt_size < 0) {
        size_t end = k - hash_size - 19;
        io[0] = 0;
        io[1] = 1;
        memset(io + 2, 255, end - 3);
        io[end - 1] = 0;
        memcpy(io + end, digest_info(hash_size), 19);
        memcpy(io + end + 19, hash, hash_size);
        return;
    }
    unsigned bits = em_bits(key->n, k), size = (bits + 7) / 8, clear = 8 * size - bits;
    uint8_t *e = io + k - size;
    memset(io, 0, k);
    size_t db = size - hash_size - 1;
    pss_hash(hash_size, hash, salt, salt_size, e + db);
    e[size - 1] = 0xbc;
    e[db - salt_size - 1] = 1;
    memcpy(e + db - salt_size, salt, salt_size);
    mgf(hash_size, e + db, e, db);
    e[0] &= 255 >> clear;
}

/* Signing. The first two thirds of r are the ladder registers, the last
 * keeps the result modulo p while the q half runs. */
enum { HALF = BN_MAX / 2 };

void tls_rsa_sign_start(tls_rsa_sign_t *j)
{
    memset(j, 0, sizeof *j);
}

/* R^2 mod m for a prime of exactly 32 * w bits: start from 2^s * R and
 * square j times, where 32 * w = s * 2^j with s odd. */
static void square_r(uint32_t *rr, const uint32_t *m, unsigned w, uint32_t factor)
{
    static const uint32_t zero[HALF];
    bn_sub(rr, zero, m, w); /* R - m = R mod m */
    unsigned bits = 32 * w, squares = 0;
    while (!(bits & 1)) {
        bits >>= 1;
        ++squares;
    }
    for (unsigned i = 0; i < bits; ++i)
        twice(rr, m, w);
    for (unsigned i = 0; i < squares; ++i)
        bn_mont(rr, rr, rr, m, factor, w);
}

/* x mod m for x below 2^(32 w), one masked subtraction because m > 2^(32 w - 1). */
static void reduce_once(uint32_t *x, const uint32_t *m, unsigned w)
{
    uint32_t d[HALF];
    uint32_t borrow = bn_sub(d, x, m, w);
    bn_select(x, x, d, 0u - borrow, w);
    vault_wipe(d, sizeof d);
}

/* The ladder registers for one prime: io mod m in Montgomery form into
 * the second (r + HALF), and R mod m, the Montgomery one, into the first. */
static void prime_start(tls_rsa_sign_t *j, const uint32_t *m, unsigned w, uint32_t factor,
                        const uint8_t *io, size_t k)
{
    uint32_t rr[HALF], hi[HALF], lo[HALF];
    static const uint32_t zero[HALF];
    square_r(rr, m, w, factor);
    read_words(lo, w, io + k - 4 * w, 4 * w);
    read_words(hi, w, io, k - 4 * w);
    reduce_once(lo, m, w);
    reduce_once(hi, m, w);
    bn_mont(hi, hi, rr, m, factor, w);
    bn_add_mod(hi, hi, lo, m, w);
    bn_mont(j->r + HALF, hi, rr, m, factor, w);
    bn_sub(j->r, zero, m, w);
    vault_wipe(rr, sizeof rr);
    vault_wipe(hi, sizeof hi);
    vault_wipe(lo, sizeof lo);
}

static void swap_registers(tls_rsa_sign_t *j, uint32_t bit, unsigned w)
{
    uint32_t mask = 0u - bit;
    for (unsigned i = 0; i < w; ++i) {
        uint32_t d = mask & (j->r[i] ^ j->r[HALF + i]);
        j->r[i] ^= d;
        j->r[HALF + i] ^= d;
    }
}

/* Stages: 0 start p, 1 ladder dp, 2 start q, 3 ladder dq, 4 combine. */
bool tls_rsa_sign_step(tls_rsa_sign_t *j, const tls_rsa_private_t *key, uint8_t *io, unsigned budget)
{
    unsigned w = key->half / 4;
    size_t k = key->n_size;
    uint32_t m[HALF], x[HALF];
    bool second = j->stage >= 2;
    read_words(m, w, second ? key->q : key->p, key->half);
    uint32_t factor = bn_factor(m[0]);
    while (budget && j->stage < 5) {
        if (j->stage == 0 || j->stage == 2) {
            prime_start(j, m, w, factor, io, k);
            j->bit = 32 * w;
            ++j->stage;
            budget = budget > 40 * w * w ? budget - 40 * w * w : 0;
        } else if (j->stage == 1 || j->stage == 3) {
            if (j->bit) {
                --j->bit;
                if (j->stage == 1)
                    read_words(x, w, key->dp, key->dp_size);
                else
                    read_words(x, w, key->dq, key->dq_size);
                uint32_t bit = (x[j->bit / 32] >> (j->bit % 32)) & 1;
                swap_registers(j, bit, w);
                bn_mont(j->r + HALF, j->r, j->r + HALF, m, factor, w);
                bn_mont(j->r, j->r, j->r, m, factor, w);
                swap_registers(j, bit, w);
                budget = budget > 4 * w * w ? budget - 4 * w * w : 0;
                continue;
            }
            bn_mont(j->r + (j->stage == 1 ? 2 * HALF : 0), j->r, bn_one, m, factor, w);
            if (++j->stage == 2) {
                read_words(m, w, key->q, key->half);
                factor = bn_factor(m[0]);
            }
        } else {
            /* Garner: h = qinv (mp - mq) mod p, s = mq + h q. */
            uint32_t rr[HALF], mq[HALF], q[HALF], h[HALF];
            memcpy(q, m, sizeof q);
            memcpy(mq, j->r, sizeof mq);
            read_words(m, w, key->p, key->half);
            factor = bn_factor(m[0]);
            memcpy(h, mq, sizeof h);
            reduce_once(h, m, w);
            bn_sub_mod(h, j->r + 2 * HALF, h, m, w);
            square_r(rr, m, w, factor);
            bn_mont(h, h, rr, m, factor, w);
            read_words(x, w, key->qinv, key->qinv_size);
            bn_mont(h, h, x, m, factor, w);
            uint32_t *s = j->r;
            bn_mul(s, h, w, q, w);
            uint64_t carry = 0;
            for (unsigned i = 0; i < 2 * w; ++i) {
                carry += (uint64_t)s[i] + (i < w ? mq[i] : 0);
                s[i] = (uint32_t)carry;
                carry >>= 32;
            }
            bn_write(io, k, s, 2 * w);
            vault_wipe(rr, sizeof rr);
            vault_wipe(mq, sizeof mq);
            vault_wipe(h, sizeof h);
            vault_wipe(q, sizeof q);
            vault_wipe(j, sizeof *j);
            j->stage = 5;
        }
    }
    vault_wipe(m, sizeof m);
    vault_wipe(x, sizeof x);
    return j->stage == 5;
}
