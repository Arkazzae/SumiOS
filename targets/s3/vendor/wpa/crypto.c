/* The hashes and ciphers that wpa_supplicant and the closed library ask for,
 * on wifi/crypto.c, wifi/wpa3.c and the SHA-256 of the boot loader. Only what
 * a station with CCMP calls is here; the rest refuses and is counted. */
#include "utils/includes.h"
#include "utils/common.h"
#include "crypto/aes_wrap.h"
#include "crypto/ccmp.h"
#include "crypto/crypto.h"
#include "crypto/md5.h"
#include "crypto/sha1.h"
#include "crypto/sha256.h"
#include "esp_wifi_crypto_types.h"
#include "../../wifi/wpa3.h"

enum { KEY = 16, MIC = 8 };

static int refuse(void)
{
    ++wpa_facts.refused;
    return -1;
}

int wpa_differ(const void *a, const void *b, size_t size)
{
    return !wifi_equal(a, b, size);
}

int sha256_vector(size_t num_elem, const u8 *addr[], const size_t *len, u8 *mac)
{
    s3_sha256_t h;
    s3_sha256_begin(&h);
    for (size_t i = 0; i < num_elem; ++i)
        s3_sha256_add(&h, addr[i], len[i]);
    s3_sha256_end(&h, mac);
    forced_memzero(&h, sizeof h);
    return 0;
}

int hmac_sha256_vector(const u8 *key, size_t key_len, size_t num_elem, const u8 *addr[],
                       const size_t *len, u8 *mac)
{
    wifi_hmac256_t h;
    wifi_hmac256_begin(&h, key, key_len);
    for (size_t i = 0; i < num_elem; ++i)
        wifi_hmac256_add(&h, addr[i], len[i]);
    wifi_hmac256_end(&h, mac);
    return 0;
}

int hmac_sha256(const u8 *key, size_t key_len, const u8 *data, size_t data_len, u8 *mac)
{
    return hmac_sha256_vector(key, key_len, 1, &data, &data_len, mac);
}

int hmac_sha1_vector(const u8 *key, size_t key_len, size_t num_elem, const u8 *addr[],
                     const size_t *len, u8 *mac)
{
    wifi_hmac_t h;
    wifi_hmac_begin(&h, key, key_len);
    for (size_t i = 0; i < num_elem; ++i)
        wifi_hmac_add(&h, addr[i], len[i]);
    wifi_hmac_end(&h, mac);
    return 0;
}

int hmac_sha1(const u8 *key, size_t key_len, const u8 *data, size_t data_len, u8 *mac)
{
    return hmac_sha1_vector(key, key_len, 1, &data, &data_len, mac);
}

int sha1_prf(const u8 *key, size_t key_len, const char *label, const u8 *data, size_t data_len,
             u8 *buf, size_t buf_len)
{
    wifi_prf(key, key_len, label, data, data_len, buf, buf_len);
    return 0;
}

int pbkdf2_sha1(const char *passphrase, const u8 *ssid, size_t ssid_len, int iterations, u8 *buf, size_t buflen)
{
    wifi_pbkdf2_t p;
    bool ok = iterations > 0 &&
              wifi_pbkdf2_begin(&p, passphrase, os_strlen(passphrase), ssid, ssid_len, (uint32_t)iterations, buflen);
    if (ok) {
        while (!wifi_pbkdf2_step(&p, UINT32_MAX))
            ;
        os_memcpy(buf, p.out, buflen);
    }
    forced_memzero(&p, sizeof p);
    return ok ? 0 : -1;
}

/* n is in blocks of 8 octets, without the one that the wrapped form adds. */
int aes_wrap(const u8 *kek, size_t kek_len, int n, const u8 *plain, u8 *cipher)
{
    return kek_len == KEY && n > 0 && wifi_wrap(kek, plain, 8 * (size_t)n, cipher) ? 0 : -1;
}

int aes_unwrap(const u8 *kek, size_t kek_len, int n, const u8 *cipher, u8 *plain)
{
    return kek_len == KEY && n > 0 && wifi_unwrap(kek, cipher, 8 * (size_t)n + 8, plain) ? 0 : -1;
}

int omac1_aes_128(const u8 *key, const u8 *data, size_t data_len, u8 *mac)
{
    wifi_cmac_t c;
    wifi_cmac_begin(&c, key);
    wifi_cmac_add(&c, data, data_len);
    wifi_cmac_end(&c, mac);
    return 0;
}

/* The two below serve ccmp.c. Its frames for ESP-NOW have no tag to check, so
 * they are refused. */
int aes_ccm_ae(const u8 *key, size_t key_len, const u8 *nonce, size_t M, const u8 *plain,
               size_t plain_len, const u8 *aad, size_t aad_len, u8 *crypt, u8 *auth)
{
    if (key_len != KEY || M != MIC)
        return refuse();
    wifi_aes_t aes;
    wifi_aes_key(&aes, key);
    os_memmove(crypt, plain, plain_len);
    wifi_ccm_seal(&aes, nonce, aad, aad_len, crypt, plain_len, auth);
    forced_memzero(&aes, sizeof aes);
    return 0;
}

int aes_ccm_ad(const u8 *key, size_t key_len, const u8 *nonce, size_t M, const u8 *crypt,
               size_t crypt_len, const u8 *aad, size_t aad_len, const u8 *auth, u8 *plain)
{
    if (key_len != KEY || M != MIC)
        return refuse();
    wifi_aes_t aes;
    wifi_aes_key(&aes, key);
    os_memmove(plain, crypt, crypt_len);
    bool ok = wifi_ccm_open(&aes, nonce, aad, aad_len, plain, crypt_len, auth);
    forced_memzero(&aes, sizeof aes);
    return ok ? 0 : -1;
}

/* TKIP: its descriptors are signed with MD5 and carry keys under RC4. */
int hmac_md5(const u8 *key, size_t key_len, const u8 *data, size_t data_len, u8 *mac)
{
    (void)key, (void)key_len, (void)data, (void)data_len, (void)mac;
    return refuse();
}

int rc4_skip(const u8 *key, size_t keylen, size_t skip, u8 *data, size_t data_len)
{
    (void)key, (void)keylen, (void)skip, (void)data, (void)data_len;
    return refuse();
}

/* ESP-NOW's, and BIP-GMAC's, which no WPA2 or WPA3-Personal network needs. */
static int no_cbc(const u8 *key, const u8 *iv, u8 *data, int size)
{
    (void)key, (void)iv, (void)data, (void)size;
    return refuse();
}

static int no_gmac(const u8 *key, size_t key_len, const u8 *iv, size_t iv_len, const u8 *aad,
                   size_t aad_len, u8 *mic)
{
    (void)key, (void)key_len, (void)iv, (void)iv_len, (void)aad, (void)aad_len, (void)mic;
    return refuse();
}

/* Theirs says int or unsigned int where the supplicant says size_t, which is
 * the same on the chip. */
const struct wpa_crypto_funcs_t wpa_crypto = {
    .size = sizeof(struct wpa_crypto_funcs_t),
    .version = ESP_WIFI_CRYPTO_VERSION,
    .hmac_sha256_vector = (esp_hmac_sha256_vector_t)(void *)hmac_sha256_vector,
    .pbkdf2_sha1 = (esp_pbkdf2_sha1_t)(void *)pbkdf2_sha1,
    .aes_128_encrypt = no_cbc,
    .aes_128_decrypt = no_cbc,
    .omac1_aes_128 = (esp_omac1_aes_128_t)omac1_aes_128,
    .ccmp_decrypt = (esp_ccmp_decrypt_t)ccmp_decrypt,
    .ccmp_encrypt = (esp_ccmp_encrypt_t)ccmp_encrypt,
    .aes_gmac = (esp_aes_gmac_t)no_gmac,
    .sha256_vector = (esp_sha256_vector_t)sha256_vector,
    .aes_wrap = (esp_aes_wrap_t)aes_wrap,
    .aes_unwrap = (esp_aes_unwrap_t)aes_unwrap,
};
