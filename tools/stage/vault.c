/* What every app but Passwords gets. tools/vault/openssl.c, linked only with that one, replaces it. */
#include "sumios/vault.h"

#define OTHERS __attribute__((weak))

OTHERS bool os_entropy(uint8_t *out, size_t bytes)
{
    (void)out, (void)bytes;
    return false;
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
