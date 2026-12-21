/* The scripted WireGuard peer on OpenSSL 3 alone. See wg_peer.h. */
#include "wg_peer.h"
#include <openssl/core_names.h>
#include <openssl/evp.h>
#include <openssl/kdf.h>
#include <openssl/rand.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MUST(cond)                                                          \
    do {                                                                    \
        if (!(cond)) {                                                      \
            fprintf(stderr, "wg_peer.c:%d: %s\n", __LINE__, #cond);         \
            abort();                                                        \
        }                                                                   \
    } while (0)

static const char CONSTRUCTION[] = "Noise_IKpsk2_25519_ChaChaPoly_BLAKE2s";
static const char IDENTIFIER[] = "WireGuard v1 zx2c4 Jason@zx2c4.com";

static void hash(uint8_t out[32], const void *a, size_t an, const void *b, size_t bn)
{
    EVP_MD *md = EVP_MD_fetch(NULL, "BLAKE2S-256", NULL);
    EVP_MD_CTX *c = EVP_MD_CTX_new();
    unsigned n = 0;
    MUST(md && c && EVP_DigestInit_ex(c, md, NULL) && EVP_DigestUpdate(c, a, an) &&
         (!bn || EVP_DigestUpdate(c, b, bn)) && EVP_DigestFinal_ex(c, out, &n) && n == 32);
    EVP_MD_CTX_free(c);
    EVP_MD_free(md);
}

void peer_blake2s(const uint8_t *key, size_t key_size, size_t out_size, const void *data, size_t n, uint8_t *out)
{
    EVP_MAC *mac = EVP_MAC_fetch(NULL, "BLAKE2SMAC", NULL);
    EVP_MAC_CTX *c = EVP_MAC_CTX_new(mac);
    size_t size = out_size, got = 0;
    OSSL_PARAM params[] = {OSSL_PARAM_construct_size_t(OSSL_MAC_PARAM_SIZE, &size), OSSL_PARAM_END};
    MUST(mac && c && EVP_MAC_init(c, key, key_size, params) && EVP_MAC_update(c, data, n) &&
         EVP_MAC_final(c, out, &got, out_size) && got == out_size);
    EVP_MAC_CTX_free(c);
    EVP_MAC_free(mac);
}

static void mac16(uint8_t out[16], const uint8_t key[32], const void *data, size_t n)
{
    peer_blake2s(key, 32, 16, data, n, out);
}

void peer_hmac(const uint8_t *key, size_t key_size, const void *data, size_t n, uint8_t out[32])
{
    EVP_MAC *mac = EVP_MAC_fetch(NULL, "HMAC", NULL);
    EVP_MAC_CTX *c = EVP_MAC_CTX_new(mac);
    char digest[] = "BLAKE2S-256";
    OSSL_PARAM params[] = {OSSL_PARAM_construct_utf8_string(OSSL_MAC_PARAM_DIGEST, digest, 0), OSSL_PARAM_END};
    size_t got = 0;
    static const uint8_t empty[1];
    MUST(mac && c && EVP_MAC_init(c, key, key_size, params) && EVP_MAC_update(c, n ? data : empty, n) &&
         EVP_MAC_final(c, out, &got, 32) && got == 32);
    EVP_MAC_CTX_free(c);
    EVP_MAC_free(mac);
}

void peer_hkdf(const uint8_t salt[32], const void *input, size_t n, uint8_t *out, size_t out_size)
{
    EVP_KDF *kdf = EVP_KDF_fetch(NULL, "HKDF", NULL);
    EVP_KDF_CTX *c = EVP_KDF_CTX_new(kdf);
    char digest[] = "BLAKE2S-256";
    OSSL_PARAM params[] = {
        OSSL_PARAM_construct_utf8_string(OSSL_KDF_PARAM_DIGEST, digest, 0),
        OSSL_PARAM_construct_octet_string(OSSL_KDF_PARAM_SALT, (void *)salt, 32),
        OSSL_PARAM_construct_octet_string(OSSL_KDF_PARAM_KEY, (void *)input, n),
        OSSL_PARAM_END,
    };
    MUST(kdf && c && EVP_KDF_derive(c, out, out_size, params) > 0);
    EVP_KDF_CTX_free(c);
    EVP_KDF_free(kdf);
}

/* KDF1..3 by hand on HMAC, since HKDF in OpenSSL wants a non-empty key. */
static void kdf(const uint8_t key[32], const void *input, size_t n, uint8_t *t1, uint8_t *t2, uint8_t *t3)
{
    uint8_t prk[32], t[33];
    peer_hmac(key, 32, input, n, prk);
    t[0] = 1;
    peer_hmac(prk, 32, t, 1, t);
    if (t1)
        memcpy(t1, t, 32);
    t[32] = 2;
    peer_hmac(prk, 32, t, 33, t);
    if (t2)
        memcpy(t2, t, 32);
    t[32] = 3;
    peer_hmac(prk, 32, t, 33, t);
    if (t3)
        memcpy(t3, t, 32);
}

void peer_public(const uint8_t secret[32], uint8_t public_key[32])
{
    EVP_PKEY *k = EVP_PKEY_new_raw_private_key(EVP_PKEY_X25519, NULL, secret, 32);
    size_t n = 32;
    MUST(k && EVP_PKEY_get_raw_public_key(k, public_key, &n) && n == 32);
    EVP_PKEY_free(k);
}

void peer_keys(uint8_t secret[32], uint8_t public_key[32])
{
    MUST(RAND_bytes(secret, 32) == 1);
    peer_public(secret, public_key);
}

/* False for a public key that gives an all-zero secret. */
static bool dh(uint8_t out[32], const uint8_t secret[32], const uint8_t public_key[32])
{
    EVP_PKEY *k = EVP_PKEY_new_raw_private_key(EVP_PKEY_X25519, NULL, secret, 32);
    EVP_PKEY *p = EVP_PKEY_new_raw_public_key(EVP_PKEY_X25519, NULL, public_key, 32);
    EVP_PKEY_CTX *c = EVP_PKEY_CTX_new(k, NULL);
    size_t n = 32;
    bool ok = k && p && c && EVP_PKEY_derive_init(c) > 0 && EVP_PKEY_derive_set_peer(c, p) > 0 &&
              EVP_PKEY_derive(c, out, &n) > 0 && n == 32;
    EVP_PKEY_CTX_free(c);
    EVP_PKEY_free(p);
    EVP_PKEY_free(k);
    return ok;
}

static void nonce_for(uint8_t nonce[12], uint64_t counter)
{
    memset(nonce, 0, 12);
    for (unsigned i = 0; i < 8; ++i)
        nonce[4 + i] = (uint8_t)(counter >> 8 * i);
}

static void seal(const uint8_t key[32], const uint8_t nonce[12], const uint8_t *aad, size_t an,
                 const uint8_t *plain, size_t n, uint8_t *out)
{
    EVP_CIPHER_CTX *c = EVP_CIPHER_CTX_new();
    int len = 0;
    MUST(c && EVP_EncryptInit_ex(c, EVP_chacha20_poly1305(), NULL, key, nonce));
    MUST(!an || EVP_EncryptUpdate(c, NULL, &len, aad, (int)an));
    MUST(!n || EVP_EncryptUpdate(c, out, &len, plain, (int)n));
    MUST(EVP_EncryptFinal_ex(c, out + n, &len));
    MUST(EVP_CIPHER_CTX_ctrl(c, EVP_CTRL_AEAD_GET_TAG, 16, out + n));
    EVP_CIPHER_CTX_free(c);
}

static bool open_(const uint8_t key[32], const uint8_t nonce[12], const uint8_t *aad, size_t an,
                  const uint8_t *in, size_t n, uint8_t *out)
{
    EVP_CIPHER_CTX *c = EVP_CIPHER_CTX_new();
    int len = 0;
    uint8_t tag[16];
    memcpy(tag, in + n, 16);
    MUST(c && EVP_DecryptInit_ex(c, EVP_chacha20_poly1305(), NULL, key, nonce));
    MUST(!an || EVP_DecryptUpdate(c, NULL, &len, aad, (int)an));
    MUST(!n || EVP_DecryptUpdate(c, out, &len, in, (int)n));
    MUST(EVP_CIPHER_CTX_ctrl(c, EVP_CTRL_AEAD_SET_TAG, 16, tag));
    bool ok = EVP_DecryptFinal_ex(c, out + n, &len) > 0;
    EVP_CIPHER_CTX_free(c);
    return ok;
}

static uint32_t get32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static void set32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

void peer_hchacha(const uint8_t key[32], const uint8_t nonce[16], uint8_t out[32])
{
    /* OpenSSL's ChaCha20 takes the 16-byte counter and nonce block as its
     * IV, which is exactly HChaCha20's input words 12 to 15. The block is
     * the rounds plus the input state; take the input away again. */
    static const uint8_t zero[64];
    uint8_t block[64];
    int len = 0;
    EVP_CIPHER_CTX *c = EVP_CIPHER_CTX_new();
    MUST(c && EVP_EncryptInit_ex(c, EVP_chacha20(), NULL, key, nonce) &&
         EVP_EncryptUpdate(c, block, &len, zero, 64) && len == 64);
    EVP_CIPHER_CTX_free(c);
    static const char sigma[] = "expand 32-byte k";
    for (unsigned i = 0; i < 4; ++i) {
        set32(out + 4 * i, get32(block + 4 * i) - get32((const uint8_t *)sigma + 4 * i));
        set32(out + 16 + 4 * i, get32(block + 48 + 4 * i) - get32(nonce + 4 * i));
    }
}

void peer_tai64n(uint64_t seconds, uint32_t nanos, uint8_t out[12])
{
    uint64_t label = (UINT64_C(1) << 62) + 10 + seconds;
    for (int i = 7; i >= 0; --i, label >>= 8)
        out[i] = (uint8_t)label;
    for (int i = 11; i >= 8; --i, nanos >>= 8)
        out[i] = (uint8_t)nanos;
}

void peer_base64(const uint8_t key[32], char out[45])
{
    MUST(EVP_EncodeBlock((unsigned char *)out, key, 32) == 44);
}

static void mac1_key(uint8_t out[32], const uint8_t public_key[32])
{
    hash(out, "mac1----", 8, public_key, 32);
}

void peer_restamp(const uint8_t receiver_public[32], uint8_t *msg, size_t size)
{
    uint8_t key[32];
    mac1_key(key, receiver_public);
    mac16(msg + size - 32, key, msg, size - 32);
    memset(msg + size - 16, 0, 16);
}

static void start(uint8_t ck[32], uint8_t h[32], const uint8_t responder[32])
{
    hash(ck, CONSTRUCTION, strlen(CONSTRUCTION), NULL, 0);
    hash(h, ck, 32, IDENTIFIER, strlen(IDENTIFIER));
    hash(h, h, 32, responder, 32);
}

static const uint8_t *psk_of(peer_t *p, uint8_t other[32])
{
    if (!p->wrong_psk)
        return p->psk;
    memcpy(other, p->psk, 32);
    other[0] ^= 0x80;
    return other;
}

int peer_respond(peer_t *p, const uint8_t *in, size_t size, uint8_t *out)
{
    uint8_t key[32], mac[16], ck[32], h[32], k[32], shared[32], plain[32], stamp[12];
    if (size != 148 || get32(in) != 1)
        goto refuse;
    mac1_key(key, p->public_key);
    mac16(mac, key, in, 116);
    if (memcmp(mac, in + 116, 16))
        goto refuse;
    memcpy(p->last_mac1, in + 116, 16);
    if (p->under_load) {
        peer_blake2s(p->cookie, 16, 16, in, 132, mac);
        if (memcmp(mac, in + 132, 16)) {
            /* A cookie reply instead (protocol page, "Cookie MACs"). */
            uint8_t ckey[32], nonce[12], sub[32];
            memset(out, 0, 64);
            out[0] = 3;
            memcpy(out + 4, in + 4, 4);
            MUST(RAND_bytes(out + 8, 24) == 1);
            hash(ckey, "cookie--", 8, p->public_key, 32);
            peer_hchacha(ckey, out + 8, sub);
            memset(nonce, 0, 4);
            memcpy(nonce + 4, out + 24, 8);
            seal(sub, nonce, p->last_mac1, 16, p->cookie, 16, out + 32);
            ++p->cookies;
            return 64;
        }
    }
    start(ck, h, p->public_key);
    memcpy(p->remote_e, in + 8, 32);
    kdf(ck, p->remote_e, 32, ck, NULL, NULL);
    hash(h, h, 32, p->remote_e, 32);
    static const uint8_t zero[12];
    if (!dh(shared, p->secret, p->remote_e))
        goto refuse;
    kdf(ck, shared, 32, ck, k, NULL);
    if (!open_(k, zero, h, 32, in + 40, 32, plain) || memcmp(plain, p->peer, 32))
        goto refuse;
    hash(h, h, 32, in + 40, 48);
    MUST(dh(shared, p->secret, p->peer));
    kdf(ck, shared, 32, ck, k, NULL);
    if (!open_(k, zero, h, 32, in + 88, 12, stamp) || memcmp(stamp, p->greatest, 12) <= 0)
        goto refuse;
    memcpy(p->greatest, stamp, 12);
    memcpy(p->last_stamp, stamp, 12);
    hash(h, h, 32, in + 88, 28);
    ++p->initiations;

    uint8_t e[32], e_public[32], other[32];
    peer_keys(e, e_public);
    memset(out, 0, 92);
    out[0] = 2;
    MUST(RAND_bytes(out + 4, 4) == 1);
    memcpy(out + 8, in + 4, 4);
    memcpy(out + 12, e_public, 32);
    kdf(ck, e_public, 32, ck, NULL, NULL);
    hash(h, h, 32, e_public, 32);
    MUST(dh(shared, e, p->remote_e));
    kdf(ck, shared, 32, ck, NULL, NULL);
    MUST(dh(shared, e, p->peer));
    kdf(ck, shared, 32, ck, NULL, NULL);
    uint8_t tau[32];
    kdf(ck, psk_of(p, other), 32, ck, tau, k);
    hash(h, h, 32, tau, 32);
    seal(k, zero, h, 32, NULL, 0, out + 44);
    hash(h, h, 32, out + 44, 16);
    mac1_key(key, p->peer);
    mac16(out + 60, key, out, 60);
    kdf(ck, NULL, 0, p->receive, p->send, NULL);
    p->local = get32(out + 4);
    p->remote = get32(in + 4);
    p->sent = 0;
    p->session = true;
    ++p->responses;
    return 92;
refuse:
    ++p->refused;
    return -1;
}

size_t peer_initiate(peer_t *p, const uint8_t stamp[12], uint8_t *out)
{
    uint8_t e_public[32], shared[32], k[32], key[32];
    static const uint8_t zero[12];
    memset(out, 0, 148);
    out[0] = 1;
    MUST(RAND_bytes(out + 4, 4) == 1);
    p->hs_local = get32(out + 4);
    peer_keys(p->e, e_public);
    start(p->ck, p->h, p->peer);
    kdf(p->ck, e_public, 32, p->ck, NULL, NULL);
    memcpy(out + 8, e_public, 32);
    hash(p->h, p->h, 32, e_public, 32);
    MUST(dh(shared, p->e, p->peer));
    kdf(p->ck, shared, 32, p->ck, k, NULL);
    seal(k, zero, p->h, 32, p->public_key, 32, out + 40);
    hash(p->h, p->h, 32, out + 40, 48);
    MUST(dh(shared, p->secret, p->peer));
    kdf(p->ck, shared, 32, p->ck, k, NULL);
    seal(k, zero, p->h, 32, stamp, 12, out + 88);
    hash(p->h, p->h, 32, out + 88, 28);
    mac1_key(key, p->peer);
    mac16(out + 116, key, out, 116);
    return 148;
}

bool peer_consume(peer_t *p, const uint8_t *in, size_t size)
{
    uint8_t key[32], mac[16], ck[32], h[32], shared[32], tau[32], k[32], other[32], none[1];
    static const uint8_t zero[12];
    if (size != 92 || get32(in) != 2 || get32(in + 8) != p->hs_local)
        return false;
    mac1_key(key, p->public_key);
    mac16(mac, key, in, 60);
    if (memcmp(mac, in + 60, 16))
        return false;
    memcpy(ck, p->ck, 32);
    memcpy(h, p->h, 32);
    kdf(ck, in + 12, 32, ck, NULL, NULL);
    hash(h, h, 32, in + 12, 32);
    if (!dh(shared, p->e, in + 12))
        return false;
    kdf(ck, shared, 32, ck, NULL, NULL);
    MUST(dh(shared, p->secret, in + 12));
    kdf(ck, shared, 32, ck, NULL, NULL);
    kdf(ck, psk_of(p, other), 32, ck, tau, k);
    hash(h, h, 32, tau, 32);
    if (!open_(k, zero, h, 32, in + 44, 0, none))
        return false;
    kdf(ck, NULL, 0, p->send, p->receive, NULL);
    p->local = p->hs_local;
    p->remote = get32(in + 4);
    p->sent = 0;
    p->session = true;
    return true;
}

size_t peer_seal(peer_t *p, const uint8_t *plain, size_t n, uint8_t *out)
{
    size_t padded = (n + 15) / 16 * 16;
    uint8_t *buffer = calloc(1, padded + 1), nonce[12];
    MUST(buffer);
    if (n)
        memcpy(buffer, plain, n);
    memset(out, 0, 16);
    out[0] = 4;
    set32(out + 4, p->remote);
    for (unsigned i = 0; i < 8; ++i)
        out[8 + i] = (uint8_t)(p->sent >> 8 * i);
    nonce_for(nonce, p->sent++);
    seal(p->send, nonce, NULL, 0, buffer, padded, out + 16);
    free(buffer);
    return 16 + padded + 16;
}

int peer_open(peer_t *p, const uint8_t *in, size_t size, uint8_t *out)
{
    if (size < 32 || get32(in) != 4 || get32(in + 4) != p->local || !p->session)
        return -1;
    uint64_t counter = 0;
    for (unsigned i = 0; i < 8; ++i)
        counter |= (uint64_t)in[8 + i] << 8 * i;
    uint8_t nonce[12];
    nonce_for(nonce, counter);
    if (!open_(p->receive, nonce, NULL, 0, in + 16, size - 32, out))
        return -1;
    if (counter + 1 > p->received_max)
        p->received_max = counter + 1;
    ++p->opened;
    return (int)(size - 32);
}
