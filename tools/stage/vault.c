/* What every app but Passwords gets. That one links tools/vault/openssl.c, which replaces it. */
#include "stage/internal.h"
#include "stage/stage.h"
#include "sumios/vault.h"

#define OTHERS __attribute__((weak))

/* SplitMix64, apart from os_random, so that a test sees which of the two an app took. */
static uint64_t state = 1;

void stage_entropy(uint32_t seed)
{
    state = seed;
}

OTHERS bool os_entropy(uint8_t *out, size_t bytes)
{
    if (!stage_is_sushi() || !out || !bytes || bytes > 64)
        return false;
    uint64_t z = 0;
    for (size_t i = 0; i < bytes; i++, z >>= 8) {
        if (i % 8 == 0) {
            z = state += UINT64_C(0x9e3779b97f4a7c15);
            z = (z ^ (z >> 30)) * UINT64_C(0xbf58476d1ce4e5b9);
            z = (z ^ (z >> 27)) * UINT64_C(0x94d049bb133111eb);
            z ^= z >> 31;
        }
        out[i] = (uint8_t)z;
    }
    return true;
}

OTHERS bool os_derive(const char *passphrase, const uint8_t salt[16])
{
    (void)passphrase, (void)salt;
    return false;
}

OTHERS int os_derived(uint8_t key[32])
{
    (void)key;
    return -1;
}

OTHERS bool os_seal(const uint8_t key[32], const uint8_t nonce[12], const uint8_t *plain,
                    size_t bytes, uint8_t *out)
{
    (void)key, (void)nonce, (void)plain, (void)bytes, (void)out;
    return false;
}

OTHERS bool os_unseal(const uint8_t key[32], const uint8_t nonce[12], const uint8_t *input,
                      size_t bytes, uint8_t *plain)
{
    (void)key, (void)nonce, (void)input, (void)bytes, (void)plain;
    return false;
}

OTHERS bool os_totp_mac(const uint8_t *key, size_t size, const uint8_t counter[8],
                        uint8_t mac[20])
{
    (void)key, (void)size, (void)counter, (void)mac;
    return false;
}
