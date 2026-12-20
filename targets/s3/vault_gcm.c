/* NIST SP 800-38D, sections 6 and 7. SV01 fixes AES-256, 96-bit IVs,
 * empty additional data and 128-bit tags. Authenticate before opening. */
#include "vault.h"
#include "app.h"
#include "sumios/vault.h"
#include <string.h>

static void big(uint8_t *p, uint32_t v)
{
    p[0] = v >> 24;
    p[1] = v >> 16;
    p[2] = v >> 8;
    p[3] = v;
}

static uint32_t word(const uint8_t *p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (unsigned)p[2] << 8 | p[3];
}

typedef struct {
    uint32_t h[4], y[4];
    uint8_t counter[16], mask[16], stream[16];
} gcm_t;

static void absorb(gcm_t *g, const uint8_t block[16])
{
    /* Algorithm 1. Scan all 128 bits in fixed order with no secret-indexed tables. */
    uint32_t a = g->h[0], b = g->h[1], c = g->h[2], d = g->h[3];
    for (unsigned i = 0; i < 4; ++i)
        g->y[i] ^= word(block + 4 * i);
    uint32_t x[4] = {0};
    for (unsigned i = 0; i < 4; ++i) {
        uint32_t bits = g->y[i];
        for (unsigned j = 0; j < 32; ++j) {
            uint32_t mask = 0u - (bits >> 31);
            x[0] ^= mask & a;
            x[1] ^= mask & b;
            x[2] ^= mask & c;
            x[3] ^= mask & d;
            uint32_t reduce = (0u - (d & 1u)) & 0xe1000000u;
            d = d >> 1 | c << 31;
            c = c >> 1 | b << 31;
            b = b >> 1 | a << 31;
            a = (a >> 1) ^ reduce;
            bits <<= 1;
        }
    }
    memcpy(g->y, x, sizeof x);
    vault_wipe(x, sizeof x);
}

static void authenticate(gcm_t *g, const uint8_t *cipher, size_t size)
{
    uint8_t end[16] = {0};
    big(end + 12, size * 8);
    while (size >= 16) {
        absorb(g, cipher);
        cipher += 16;
        size -= 16;
    }
    if (size) {
        uint8_t tail[16] = {0};
        memcpy(tail, cipher, size);
        absorb(g, tail);
    }
    absorb(g, end);
    for (unsigned i = 0; i < 4; ++i)
        big(g->mask + 4 * i, word(g->mask + 4 * i) ^ g->y[i]);
}

static bool crypt(gcm_t *g, const uint8_t *in, size_t size, uint8_t *out)
{
    uint32_t count = 1;
    while (size) {
        big(g->counter + 12, ++count);
        if (!vault_aes(g->counter, g->stream))
            return false;
        size_t used = size > 16 ? 16 : size;
        for (size_t i = 0; i < used; ++i)
            *out++ = *in++ ^ g->stream[i];
        size -= used;
    }
    return true;
}

static bool run(bool seal, const uint8_t *key, const uint8_t *nonce, const uint8_t *in,
                size_t size, uint8_t *out)
{
    if (strcmp(s3_app_id(), "passwords") || !key || !nonce || !in || !out ||
        !size || size > OS_VAULT_LIMIT)
        return false;
    gcm_t g = {0};
    vault_acquire();
    /* A non-responsive peripheral must not turn CTR into a plaintext copy. */
    static const uint8_t zero[32] = {0};
    bool ok = vault_aes_key(zero) && vault_aes(zero, g.stream) &&
              !memcmp(g.stream, "\xdc\x95\xc0\x78\xa2\x40\x89\x89\xad\x48\xa2\x14\x92\x84\x20\x87", 16) &&
              vault_aes_key(key) && vault_aes(g.counter, g.stream);
    if (ok) {
        for (unsigned i = 0; i < 4; ++i)
            g.h[i] = word(g.stream + 4 * i);
        memcpy(g.counter, nonce, 12);
        g.counter[15] = 1;
        ok = vault_aes(g.counter, g.mask);
    }
    if (ok && !seal) {
        authenticate(&g, in, size);
        volatile unsigned difference = 0;
        for (unsigned i = 0; i < 16; ++i)
            difference |= g.mask[i] ^ in[size + i];
        ok = difference == 0;
    }
    ok = ok && crypt(&g, in, size, out);
    if (ok && seal) {
        authenticate(&g, out, size);
        memcpy(out + size, g.mask, 16);
    }
    vault_release();
    vault_wipe(&g, sizeof g);
    if (!ok)
        vault_wipe(out, size + (seal ? 16 : 0));
    return ok;
}

bool os_seal(const uint8_t key[32], const uint8_t nonce[12], const uint8_t *in, size_t size,
             uint8_t *out)
{
    return run(true, key, nonce, in, size, out);
}

bool os_unseal(const uint8_t key[32], const uint8_t nonce[12], const uint8_t *in, size_t size,
               uint8_t *out)
{
    return run(false, key, nonce, in, size, out);
}
