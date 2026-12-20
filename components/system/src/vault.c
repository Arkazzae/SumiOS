/* The app never waits on the slow password KDF. The worker holds its own
 * copy until completion and cannot write to a newly launched app. */
#include "sumios/vault.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "mbedtls/platform_util.h"
#include "mbedtls/private/pkcs5.h"
#include "psa/crypto.h"
#include "system/services.h"
#include <string.h>
enum { IDLE, BUSY, READY, FAILED, DISCARD };
static portMUX_TYPE guard = portMUX_INITIALIZER_UNLOCKED;
static struct {
    int state;
    char pass[97];
    uint8_t salt[16], key[32];
} job;
static bool allowed(void)
{
    const char *id = app_caller();
    return id && !strcmp(id, "passwords");
}
static void derive(void *unused)
{
    (void)unused;
    int status = mbedtls_pkcs5_pbkdf2_hmac_ext(MBEDTLS_MD_SHA256, (const unsigned char *)job.pass,
                                               strlen(job.pass), job.salt, sizeof job.salt,
                                               OS_KDF_ROUNDS, 32, job.key);
    mbedtls_platform_zeroize(job.pass, sizeof job.pass);
    taskENTER_CRITICAL(&guard);
    if (job.state == DISCARD)
        mbedtls_platform_zeroize(&job, sizeof job);
    else
        job.state = status == 0 ? READY : FAILED;
    taskEXIT_CRITICAL(&guard);
    vTaskDelete(NULL);
}
void vault_end_app(void)
{
    taskENTER_CRITICAL(&guard);
    if (job.state == BUSY || job.state == DISCARD)
        job.state = DISCARD;
    else
        mbedtls_platform_zeroize(&job, sizeof job);
    taskEXIT_CRITICAL(&guard);
}
bool os_derive(const char *pass, const uint8_t salt[16])
{
    if (!allowed() || !pass || !*pass || strlen(pass) > 96 || !salt)
        return false;
    app_hold();
    taskENTER_CRITICAL(&guard);
    bool ok = job.state == IDLE;
    if (ok) {
        job.state = BUSY;
        strcpy(job.pass, pass);
        memcpy(job.salt, salt, 16);
    }
    taskEXIT_CRITICAL(&guard);
    if (ok &&
        xTaskCreatePinnedToCore(derive, "vault", 5120, NULL, tskIDLE_PRIORITY, NULL, 0) != pdPASS) {
        mbedtls_platform_zeroize(&job, sizeof job);
        ok = false;
    }
    app_release();
    return ok;
}
int os_derived(uint8_t key[32])
{
    if (!allowed() || !key)
        return -1;
    app_hold();
    taskENTER_CRITICAL(&guard);
    int status = job.state == BUSY ? 0 : job.state == READY ? 1 : -1;
    if (status > 0)
        memcpy(key, job.key, 32);
    if (job.state == FAILED || job.state == READY)
        mbedtls_platform_zeroize(&job, sizeof job);
    taskEXIT_CRITICAL(&guard);
    app_release();
    return status;
}
bool os_entropy(uint8_t *out, size_t size)
{
    if (!allowed() || !out || size > 64)
        return false;
    app_hold();
    bool ok = psa_generate_random(out, size) == PSA_SUCCESS;
    app_release();
    return ok;
}
static bool crypt_data(const uint8_t key[32], const uint8_t iv[12], const uint8_t *input,
                       size_t size, uint8_t *out, bool seal)
{
    if (!allowed() || !input || !out || !iv || !key || size > OS_VAULT_LIMIT || !size)
        return false;
    app_hold();
    psa_key_attributes_t a = PSA_KEY_ATTRIBUTES_INIT;
    psa_set_key_type(&a, PSA_KEY_TYPE_AES);
    psa_set_key_bits(&a, 256);
    psa_set_key_algorithm(&a, PSA_ALG_GCM);
    psa_set_key_usage_flags(&a, seal ? PSA_KEY_USAGE_ENCRYPT : PSA_KEY_USAGE_DECRYPT);
    psa_key_id_t id;
    bool ok = false;
    if (psa_import_key(&a, key, 32, &id) == PSA_SUCCESS) {
        size_t used = 0;
        psa_status_t status = seal ? psa_aead_encrypt(id, PSA_ALG_GCM, iv, 12, NULL, 0, input, size,
                                                      out, size + 16, &used)
                                   : psa_aead_decrypt(id, PSA_ALG_GCM, iv, 12, NULL, 0, input,
                                                      size + 16, out, size, &used);
        ok = status == PSA_SUCCESS && used == size + (seal ? 16 : 0);
        psa_destroy_key(id);
    }
    if (!ok)
        mbedtls_platform_zeroize(out, size);
    app_release();
    return ok;
}
bool os_seal(const uint8_t key[32], const uint8_t iv[12], const uint8_t *input, size_t size,
             uint8_t *out)
{
    return crypt_data(key, iv, input, size, out, true);
}
bool os_unseal(const uint8_t key[32], const uint8_t iv[12], const uint8_t *input, size_t size,
               uint8_t *out)
{
    return crypt_data(key, iv, input, size, out, false);
}
bool os_totp_mac(const uint8_t *key, size_t size, const uint8_t counter[8], uint8_t mac[20])
{
    if (!allowed() || !key || !size || size > 64 || !counter || !mac)
        return false;
    app_hold();
    psa_key_attributes_t a = PSA_KEY_ATTRIBUTES_INIT;
    psa_set_key_type(&a, PSA_KEY_TYPE_HMAC);
    psa_set_key_usage_flags(&a, PSA_KEY_USAGE_SIGN_MESSAGE);
    psa_set_key_algorithm(&a, PSA_ALG_HMAC(PSA_ALG_SHA_1));
    psa_key_id_t id;
    bool ok = false;
    if (psa_import_key(&a, key, size, &id) == PSA_SUCCESS) {
        size_t used;
        ok = psa_mac_compute(id, PSA_ALG_HMAC(PSA_ALG_SHA_1), counter, 8, mac, 20, &used) ==
                 PSA_SUCCESS &&
             used == 20;
        psa_destroy_key(id);
    }
    app_release();
    return ok;
}
