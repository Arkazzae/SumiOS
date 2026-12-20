/* Native simulator backend. Same bytes as the PSA implementations. */
#include "sumios/vault.h"
#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <openssl/rand.h>
#include <string.h>
static uint8_t derived[32];
static bool ready;
bool os_derive(const char *pass, const uint8_t salt[16])
{
    ready = pass && *pass && strlen(pass) <= 96 && salt &&
            PKCS5_PBKDF2_HMAC(pass, -1, salt, 16, OS_KDF_ROUNDS, EVP_sha256(), 32, derived) == 1;
    return ready;
}
int os_derived(uint8_t key[32])
{
    if (!ready || !key)
        return -1;
    memcpy(key, derived, 32);
    OPENSSL_cleanse(derived, sizeof derived);
    ready = false;
    return 1;
}
bool os_entropy(uint8_t *out, size_t bytes)
{
    return out && bytes <= 64 && RAND_bytes(out, (int)bytes) == 1;
}
static bool crypt_data(const uint8_t key[32], const uint8_t iv[12], const uint8_t *in, size_t size,
                       uint8_t *out, bool seal)
{
    if (!size || size > OS_VAULT_LIMIT || !key || !iv || !in || !out)
        return false;
    EVP_CIPHER_CTX *ctx = EVP_CIPHER_CTX_new();
    int n = 0, last = 0;
    bool ok =
        ctx && EVP_CipherInit_ex(ctx, EVP_aes_256_gcm(), NULL, key, iv, seal) == 1 &&
        EVP_CipherUpdate(ctx, out, &n, in, (int)size) == 1 && (size_t)n == size &&
        (seal || EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_TAG, 16, (void *)(in + size)) == 1) &&
        EVP_CipherFinal_ex(ctx, out + n, &last) == 1 && !last &&
        (!seal || EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_GET_TAG, 16, out + n) == 1);
    EVP_CIPHER_CTX_free(ctx);
    if (!ok)
        OPENSSL_cleanse(out, size);
    return ok;
}
bool os_seal(const uint8_t key[32], const uint8_t iv[12], const uint8_t *in, size_t size,
             uint8_t *out)
{
    return crypt_data(key, iv, in, size, out, true);
}
bool os_unseal(const uint8_t key[32], const uint8_t iv[12], const uint8_t *in, size_t size,
               uint8_t *out)
{
    return crypt_data(key, iv, in, size, out, false);
}
bool os_totp_mac(const uint8_t *key, size_t size, const uint8_t counter[8], uint8_t mac[20])
{
    unsigned len = 0;
    return key && counter && mac && size && size <= 64 &&
           HMAC(EVP_sha1(), key, (int)size, counter, 8, mac, &len) && len == 20;
}
