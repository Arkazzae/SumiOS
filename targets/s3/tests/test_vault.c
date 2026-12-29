#include "test.h"
#include "../app.h"
#include "../vault.h"
#include "sumios/vault.h"
#include <string.h>

static const char *app = "passwords";
extern bool no_sha, no_aes;
const char *s3_app_id(void) { return app; }
static bool genuine; /* The gate's verdict, as app_host.c joins it with the id. */
bool s3_app_sushi(void) { return genuine && !strcmp(app, S3_SUSHI); }

static bool zeroed(const uint8_t *p, size_t n)
{
    while (n--)
        if (*p++)
            return false;
    return true;
}

static void derive(void)
{
    uint8_t salt[16], key[32] = {0};
    for (unsigned i = 0; i < 16; ++i)
        salt[i] = i;
    char pass[98];
    for (unsigned i = 0; i < 96; ++i)
        pass[i] = "1234567890abcdef"[i % 16];
    pass[96] = '!';
    pass[97] = 0;
    CHECK(!os_derive(pass, salt));
    CHECK(!os_derive("", salt));
    CHECK(!os_derive(NULL, salt));
    pass[96] = 0;
    CHECK(!os_derive(pass, NULL));
    no_sha = true;
    CHECK(!os_derive(pass, salt));
    no_sha = false;
    CHECK(os_derive(pass, salt));
    no_sha = true;
    s3_vault_step();
    CHECK_EQ(os_derived(key), -1);
    CHECK(!s3_vault_pending());
    no_sha = false;
    CHECK(os_derive(pass, salt));
    CHECK(!os_derive(pass, salt));
    CHECK_EQ(os_derived(key), 0);
    s3_vault_step();
    CHECK_EQ(os_derived(key), 0);
    CHECK(zeroed(key, sizeof key));
    s3_vault_close();
    CHECK_EQ(os_derived(key), -1);
    CHECK(os_derive(pass, salt));
    memset(pass, 0, sizeof pass);
    memset(salt, 0, sizeof salt);
    unsigned calls = 0;
    while (s3_vault_pending() && calls < OS_KDF_ROUNDS) {
        s3_vault_step();
        ++calls;
    }
    CHECK_EQ(calls, (OS_KDF_ROUNDS - 1 + 63) / 64);
    CHECK_EQ(os_derived(key), 1);
    /* hashlib.pbkdf2_hmac("sha256", b"1234567890abcdef"*6, bytes(range(16)), 600000) */
    CHECK(!memcmp(key, "\x65\x3a\x68\x2e\xe7\x4a\xdc\x17\xbe\x35\xe9\x54\xeb\x0a\xca\x00"
                       "\x6b\x0b\x2a\x1d\x2f\xcd\xbf\xd3\x7f\xf3\x12\xca\x48\xeb\x03\x29", 32));
    CHECK_EQ(os_derived(key), -1);
    CHECK(os_derive("sample passphrase", salt));
    app = "notes";
    s3_vault_step();
    CHECK(!s3_vault_pending());
    CHECK(!os_derive("sample passphrase", salt));
    CHECK_EQ(os_derived(key), -1);
    CHECK(!os_entropy(key, 32));
    CHECK(!os_totp_mac(key, 32, salt, key));
    CHECK(!os_seal(key, salt, key, 1, key));
    CHECK(!os_unseal(key, salt, key, 1, key));
    app = "passwords";
    CHECK_EQ(os_derived(key), -1);
}

/* Sushi gets the random numbers and nothing else, and its id gives nothing. */
static void sushi(void)
{
    uint8_t salt[16] = {1}, key[32] = {0}, sealed[17], out[20];
    app = "passwords";
    CHECK(os_seal(key, salt, key, 1, sealed) && os_derive("sample passphrase", salt));
    app = S3_SUSHI;
    CHECK(!os_entropy(key, 32) && zeroed(key, sizeof key));
    genuine = true;
    CHECK(os_entropy(key, 32) && !zeroed(key, sizeof key));
    CHECK(!os_entropy(key, 0) && !os_entropy(key, 65) && !os_entropy(NULL, 32));
    CHECK_EQ(os_derived(key), -1); /* Not that of another app either. */
    s3_vault_step();
    CHECK(!s3_vault_pending() && !os_derive("sample passphrase", salt));
    CHECK(!os_totp_mac(key, 32, salt, out) && !os_seal(key, salt, key, 1, sealed));
    memset(key, 0, sizeof key);
    CHECK(!os_unseal(key, salt, sealed, 1, out));
    app = "notes";
    CHECK(!os_entropy(key, 32));
    genuine = false;
    app = "passwords";
}

static void gcm(void)
{
    uint8_t key[32] = {0}, iv[12] = {0};
    static uint8_t plain[OS_VAULT_LIMIT], cipher[OS_VAULT_LIMIT + 16], out[OS_VAULT_LIMIT];
    CHECK(!os_seal(key, iv, plain, 0, cipher));
    CHECK(!os_unseal(key, iv, cipher, OS_VAULT_LIMIT+1, out));
    no_aes = true;
    memset(cipher, 1, 32);
    CHECK(!os_seal(key, iv, plain, 16, cipher));
    CHECK(zeroed(cipher, 32));
    no_aes = false;
    CHECK(os_seal(key, iv, plain, 16, cipher));
    CHECK(!memcmp(cipher, "\xce\xa7\x40\x3d\x4d\x60\x6b\x6e\x07\x4e\xc5\xd3\xba\xf3\x9d\x18"
                          "\xd0\xd1\xc8\xa7\x99\x99\x6b\xf0\x26\x5b\x98\xb5\xd4\x8a\xb9\x19", 32));
    for (size_t i = 0; i < sizeof plain; ++i)
        plain[i] = (uint8_t)(i * 197 + 35);
    const size_t sizes[] = {1, 15, 16, 17, 10561, OS_VAULT_LIMIT};
    for (unsigned i = 0; i < sizeof sizes / sizeof *sizes; ++i) {
        size_t n = sizes[i];
        key[31]++;
        iv[0]++;
        CHECK(os_seal(key, iv, plain, n, cipher));
        CHECK(os_unseal(key, iv, cipher, n, out));
        CHECK(!memcmp(plain, out, n));
        for (size_t j = n - 1; j < n + 16; ++j) {
            memset(out, 0x55, n);
            cipher[j] ^= 0x80;
            CHECK(!os_unseal(key, iv, cipher, n, out));
            CHECK(zeroed(out, n));
            cipher[j] ^= 0x80;
        }
        iv[3]++;
        CHECK(!os_unseal(key, iv, cipher, n, out));
        iv[3]--;
        CHECK(os_unseal(key, iv, cipher, n, cipher));
        CHECK(!memcmp(plain, cipher, n));
    }
}

int main(void)
{
    uint8_t code[20], tick[8] = {[7] = 1};
    CHECK(os_totp_mac((const uint8_t *)"12345678901234567890", 20, tick, code));
    CHECK(!memcmp(code, "\x75\xa4\x8a\x19\xd4\xcb\xe1\x00\x64\x4e"
                        "\x8a\xc1\x39\x7e\xea\x74\x7a\x2d\x33\xab", 20));
    CHECK(!os_totp_mac(code, 65, tick, code));
    CHECK(!os_entropy(code, 65));
    CHECK(!os_entropy(NULL, 16));
    derive();
    gcm();
    sushi();
    TEST_END();
}
