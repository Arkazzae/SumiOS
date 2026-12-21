/* NIST SP 800-38D, sections 6 and 7. SV01 fixes AES-256, 96-bit IVs,
 * empty additional data and 128-bit tags. Authenticate before opening. */
#include "vault.h"
#include "app.h"
#include "crypto/ghash.h"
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

static void authenticate(gcm_t *g, const uint8_t *cipher, size_t size)
{
    uint8_t end[16] = {0};
    big(end + 12, size * 8);
    while (size >= 16) {
        s3_ghash(g->y, g->h, cipher);
        cipher += 16;
        size -= 16;
    }
    if (size) {
        uint8_t tail[16] = {0};
        memcpy(tail, cipher, size);
        s3_ghash(g->y, g->h, tail);
    }
    s3_ghash(g->y, g->h, end);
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
