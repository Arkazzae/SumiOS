/* SHA-2 dispatch, HMAC (RFC 2104), HKDF (RFC 5869) with the TLS 1.3
 * labels of RFC 8446 section 7.1, and the TLS 1.2 PRF of RFC 5246
 * section 5. The hash is chosen by its output size: 32, 48 or 64. */
#include "crypto.h"

void tls_digest_begin(tls_digest_t *d, unsigned size)
{
    d->size = size;
    if (size == 32)
        s3_sha256_begin(&d->u.s256);
    else
        s3_sha512_begin(&d->u.s512, size == 48);
}

void tls_digest_add(tls_digest_t *d, const void *p, size_t n)
{
    if (d->size == 32)
        s3_sha256_add(&d->u.s256, p, n);
    else
        s3_sha512_add(&d->u.s512, p, n);
}

void tls_digest_end(tls_digest_t *d, uint8_t *out)
{
    if (d->size == 32)
        s3_sha256_end(&d->u.s256, out);
    else
        s3_sha512_end(&d->u.s512, out, d->size);
    vault_wipe(&d->u, sizeof d->u);
}

void tls_digest_peek(const tls_digest_t *d, uint8_t *out)
{
    tls_digest_t copy = *d;
    tls_digest_end(&copy, out);
}

void tls_hash(unsigned size, const void *p, size_t n, uint8_t *out)
{
    tls_digest_t d;
    tls_digest_begin(&d, size);
    tls_digest_add(&d, p, n);
    tls_digest_end(&d, out);
}

void tls_hmac_begin(tls_hmac_t *h, unsigned size, const uint8_t *key, size_t key_size)
{
    uint8_t pad[128] = {0};
    unsigned block = size == 32 ? 64 : 128;
    if (key_size > block)
        tls_hash(size, key, key_size, pad);
    else
        memcpy(pad, key, key_size);
    for (unsigned i = 0; i < block; ++i)
        pad[i] ^= 0x36;
    tls_digest_begin(&h->inner, size);
    tls_digest_add(&h->inner, pad, block);
    for (unsigned i = 0; i < block; ++i)
        pad[i] ^= 0x36 ^ 0x5c;
    tls_digest_begin(&h->outer, size);
    tls_digest_add(&h->outer, pad, block);
    vault_wipe(pad, sizeof pad);
}

void tls_hmac_add(tls_hmac_t *h, const void *p, size_t n)
{
    tls_digest_add(&h->inner, p, n);
}

void tls_hmac_end(tls_hmac_t *h, uint8_t *out)
{
    uint8_t inner[TLS_HASH_MAX];
    unsigned size = h->inner.size;
    tls_digest_end(&h->inner, inner);
    tls_digest_add(&h->outer, inner, size);
    tls_digest_end(&h->outer, out);
    vault_wipe(inner, sizeof inner);
}

void tls_hmac(unsigned size, const uint8_t *key, size_t key_size, const uint8_t *text, size_t n,
              uint8_t *out)
{
    tls_hmac_t h;
    tls_hmac_begin(&h, size, key, key_size);
    tls_hmac_add(&h, text, n);
    tls_hmac_end(&h, out);
}

void tls_extract(unsigned size, const uint8_t *salt, const uint8_t *key, size_t key_size, uint8_t *out)
{
    static const uint8_t zeros[TLS_HASH_MAX];
    tls_hmac(size, salt ? salt : zeros, size, key ? key : zeros, key ? key_size : size, out);
}

void tls_expand_label(unsigned size, const uint8_t *secret, const char *label, const uint8_t *context,
                      size_t context_size, uint8_t *out, size_t out_size)
{
    uint8_t info[2 + 1 + 6 + 32 + 1 + TLS_HASH_MAX], block[TLS_HASH_MAX];
    size_t n = strlen(label);
    info[0] = out_size >> 8;
    info[1] = out_size;
    info[2] = 6 + n;
    memcpy(info + 3, "tls13 ", 6);
    memcpy(info + 9, label, n);
    n += 9;
    info[n++] = context_size;
    if (context_size)
        memcpy(info + n, context, context_size);
    n += context_size;
    for (uint8_t counter = 1; out_size; ++counter) {
        tls_hmac_t h;
        tls_hmac_begin(&h, size, secret, size);
        if (counter > 1)
            tls_hmac_add(&h, block, size);
        tls_hmac_add(&h, info, n);
        tls_hmac_add(&h, &counter, 1);
        tls_hmac_end(&h, block);
        size_t take = out_size < size ? out_size : size;
        memcpy(out, block, take);
        out += take;
        out_size -= take;
    }
    vault_wipe(block, sizeof block);
}

void tls_prf(unsigned size, const uint8_t *secret, size_t secret_size, const char *label,
             const uint8_t *seed, size_t seed_size, const uint8_t *more, size_t more_size,
             uint8_t *out, size_t out_size)
{
    uint8_t a[TLS_HASH_MAX], block[TLS_HASH_MAX];
    tls_hmac_t h;
    size_t label_size = strlen(label);
    /* A(1) = HMAC(secret, label + seed) */
    tls_hmac_begin(&h, size, secret, secret_size);
    tls_hmac_add(&h, label, label_size);
    tls_hmac_add(&h, seed, seed_size);
    tls_hmac_add(&h, more, more_size);
    tls_hmac_end(&h, a);
    while (out_size) {
        tls_hmac_begin(&h, size, secret, secret_size);
        tls_hmac_add(&h, a, size);
        tls_hmac_add(&h, label, label_size);
        tls_hmac_add(&h, seed, seed_size);
        tls_hmac_add(&h, more, more_size);
        tls_hmac_end(&h, block);
        size_t take = out_size < size ? out_size : size;
        memcpy(out, block, take);
        out += take;
        out_size -= take;
        tls_hmac(size, secret, secret_size, a, size, a);
    }
    vault_wipe(a, sizeof a);
    vault_wipe(block, sizeof block);
}
