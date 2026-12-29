/* RFC 2104, RFC 8018 section 5.2, RFC 6238. SV01 needs one PBKDF2
 * block. Both HMAC prefixes survive a yield but no app pointers do. */
#include "vault.h"
#include "app.h"
#include "sumios/vault.h"
#include <string.h>

typedef union {
    struct {
        uint8_t inner[32], outer[32];
    };
    uint32_t words[2][8];
} prefixes_t;

static vault_kdf_t job;
_Static_assert(sizeof(prefixes_t) == sizeof job.hmac, "both HMAC prefixes");

static bool caller(void)
{
    return !strcmp(s3_app_id(), "passwords");
}

bool os_entropy(uint8_t *out, size_t size)
{
    if (!(caller() || s3_app_sushi()) || !out || !size || size > 64)
        return false;
    if (vault_random(out, size))
        return true;
    vault_wipe(out, size);
    return false;
}

/* The last partial block always follows one full block. Its largest
 * possible input is 32 bytes (a second passphrase chunk or SHA-256). */
static bool last(bool sha1, uint8_t state[32], const uint8_t *input, size_t n)
{
    uint8_t block[64] = {0};
    memcpy(block, input, n);
    block[n] = 128;
    block[62] = (uint8_t)((64 + n) >> 5);
    block[63] = (uint8_t)(n << 3);
    bool ok = vault_sha(sha1, false, state, block);
    vault_wipe(block, sizeof block);
    return ok;
}

static bool prefixes(prefixes_t *p, bool sha1, const uint8_t *key, size_t n)
{
    uint8_t pad[64] = {0};
    bool ok = true;
    if (n > sizeof pad) {
        ok = vault_sha(false, true, pad, key) && last(false, pad, key + 64, n - 64);
    } else {
        memcpy(pad, key, n);
    }
    for (unsigned i = 0; i < sizeof pad; ++i)
        pad[i] ^= 0x36;
    ok = ok && vault_sha(sha1, true, p->inner, pad);
    for (unsigned i = 0; i < sizeof pad; ++i)
        pad[i] ^= 0x36 ^ 0x5c;
    ok = ok && vault_sha(sha1, true, p->outer, pad);
    vault_wipe(pad, sizeof pad);
    return ok;
}

static bool mac(const prefixes_t *p, bool sha1, const uint8_t *data, size_t n, uint8_t *out)
{
    prefixes_t work = *p;
    unsigned bytes = sha1 ? 20 : 32;
    bool ok = last(sha1, work.inner, data, n) && last(sha1, work.outer, work.inner, bytes);
    if (ok)
        memcpy(out, work.outer, bytes);
    vault_wipe(&work, sizeof work);
    return ok;
}

bool os_totp_mac(const uint8_t *key, size_t n, const uint8_t counter[8], uint8_t out[20])
{
    if (!caller() || !key || !n || n > 64 || !counter || !out)
        return false;
    prefixes_t p = {0};
    vault_acquire();
    bool ok = prefixes(&p, true, key, n) && mac(&p, true, counter, 8, out);
    vault_release();
    vault_wipe(&p, sizeof p);
    if (!ok)
        vault_wipe(out, 20);
    return ok;
}

void s3_vault_close(void)
{
    vault_wipe(&job, sizeof job);
}

/* A disabled engine can appear idle while returning all zeroes. Test
 * both SHA continuations before using the caller's passphrase. */
static bool check_sha(void)
{
    prefixes_t p;
    uint32_t u[8];
    uint8_t first[20] = {[19] = 1};
    return prefixes(&p, false, (const uint8_t *)"test", 4) &&
           mac(&p, false, first, sizeof first, (uint8_t *)u) && vault_round(p.words, u) &&
           !memcmp(u, "\x8b\x3b\x01\xa1\x78\x9b\x87\x05\x2a\x0b\xcc\x7c\x43\x00\x3e\x0a"
                      "\x9e\x74\xf0\xdb\xbc\xba\xc0\x2a\xc3\x93\x5e\x0e\x4f\xe3\xdf\x9c", 32);
}

bool vault_kdf_start(vault_kdf_t *k, const char *pass, size_t n, const uint8_t salt[16])
{
    prefixes_t hmac;
    uint8_t first[20] = {[19] = 1};
    memcpy(first, salt, 16);
    vault_acquire();
    bool ok = check_sha() && prefixes(&hmac, false, (const uint8_t *)pass, n) &&
              mac(&hmac, false, first, sizeof first, (uint8_t *)k->u);
    vault_release();
    memcpy(k->hmac, hmac.words, sizeof k->hmac);
    memcpy(k->key, k->u, sizeof k->u);
    k->rounds = 1;
    vault_wipe(&hmac, sizeof hmac);
    if (!ok)
        vault_wipe(k, sizeof *k);
    return ok;
}

bool vault_kdf_turn(vault_kdf_t *k, unsigned rounds)
{
    bool ok = true;
    vault_acquire();
    for (unsigned n = 0; ok && n < VAULT_TURN && k->rounds < rounds; ++n) {
        ok = vault_round(k->hmac, k->u);
        for (unsigned i = 0; i < 8; ++i)
            k->key[i] ^= k->u[i];
        ++k->rounds;
    }
    vault_release();
    if (!ok)
        vault_wipe(k, sizeof *k);
    return ok;
}

bool os_derive(const char *pass, const uint8_t salt[16])
{
    if (!caller() || job.rounds || !pass || !*pass || !salt)
        return false;
    size_t n = 0;
    while (n <= 96 && pass[n])
        ++n;
    if (n > 96)
        return false;

    return vault_kdf_start(&job, pass, n, salt);
}

bool s3_vault_pending(void)
{
    return job.rounds && job.rounds < OS_KDF_ROUNDS;
}

void s3_vault_step(void)
{
    if (!s3_vault_pending())
        return;
    if (!caller()) {
        s3_vault_close();
        return;
    }
    vault_kdf_turn(&job, OS_KDF_ROUNDS);
}

int os_derived(uint8_t key[32])
{
    if (!caller() || !key || !job.rounds)
        return -1;
    if (s3_vault_pending())
        return 0;
    memcpy(key, job.key, sizeof job.key);
    s3_vault_close();
    return 1;
}
