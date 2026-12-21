/* Internal primitives of the TLS client. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include "../boot/loader/sha256.h"
#include "../crypto/bn.h"
#include "../crypto/ec.h"
#include "../crypto/sha512.h"
#include "../vault.h"

static inline bool tls_equal(const uint8_t *a, const uint8_t *b, size_t n)
{
    uint8_t diff = 0;
    for (size_t i = 0; i < n; ++i)
        diff |= a[i] ^ b[i];
    return diff == 0;
}

/* SHA-256, SHA-384 or SHA-512, chosen by the output size in bytes. */
enum { TLS_HASH_MAX = 64 };
typedef struct {
    unsigned size;
    union {
        s3_sha256_t s256;
        s3_sha512_t s512;
    } u;
} tls_digest_t;
void tls_digest_begin(tls_digest_t *d, unsigned size);
void tls_digest_add(tls_digest_t *d, const void *p, size_t n);
void tls_digest_end(tls_digest_t *d, uint8_t *out);
void tls_digest_peek(const tls_digest_t *d, uint8_t *out);
void tls_hash(unsigned size, const void *p, size_t n, uint8_t *out);

typedef struct {
    tls_digest_t inner, outer;
} tls_hmac_t;
void tls_hmac_begin(tls_hmac_t *h, unsigned size, const uint8_t *key, size_t key_size);
void tls_hmac_add(tls_hmac_t *h, const void *p, size_t n);
void tls_hmac_end(tls_hmac_t *h, uint8_t *out);
void tls_hmac(unsigned size, const uint8_t *key, size_t key_size, const uint8_t *text, size_t n,
              uint8_t *out);
/* HKDF-Extract with a hash-sized salt and key. NULL stands for zeros. */
void tls_extract(unsigned size, const uint8_t *salt, const uint8_t *key, size_t key_size, uint8_t *out);
void tls_expand_label(unsigned size, const uint8_t *secret, const char *label, const uint8_t *context,
                      size_t context_size, uint8_t *out, size_t out_size);
/* P_hash(secret, label + seed + more), RFC 5246 section 5. */
void tls_prf(unsigned size, const uint8_t *secret, size_t secret_size, const char *label,
             const uint8_t *seed, size_t seed_size, const uint8_t *more, size_t more_size,
             uint8_t *out, size_t out_size);

/* AEAD ciphers with 12-byte nonces and 16-byte tags. Open checks the tag
 * before it decrypts. */
enum { TLS_CHACHA = 1, TLS_AES128, TLS_AES256 };
void tls_seal(unsigned cipher, const uint8_t *key, const uint8_t nonce[12], const uint8_t *aad,
              size_t aad_size, uint8_t *text, size_t size, uint8_t tag[16]);
bool tls_open(unsigned cipher, const uint8_t *key, const uint8_t nonce[12], const uint8_t *aad,
              size_t aad_size, uint8_t *text, size_t size, const uint8_t tag[16]);
void tls_chacha_seal(const uint8_t key[32], const uint8_t nonce[12], const uint8_t *aad, size_t aad_size,
                     uint8_t *text, size_t size, uint8_t tag[16]);
bool tls_chacha_open(const uint8_t key[32], const uint8_t nonce[12], const uint8_t *aad, size_t aad_size,
                     uint8_t *text, size_t size, const uint8_t tag[16]);
/* Raw ChaCha20 and Poly1305 for SSH's chacha20-poly1305@openssh.com. The
 * stream starts at block 1. Poly1305 takes any length, with no padding. */
void tls_chacha_block(const uint8_t key[32], const uint8_t nonce[12], uint32_t counter, uint8_t out[64]);
void tls_chacha_xor(const uint8_t key[32], const uint8_t nonce[12], uint8_t *data, size_t size);
void tls_poly1305(const uint8_t key[32], const uint8_t *data, size_t size, uint8_t tag[16]);

/* Records, shared by the client and the server. version is 13 or 12. */
typedef struct {
    uint8_t key[32], iv[12];
    uint64_t sequence;
} tls_traffic_t;
/* Seals n bytes of the given content type into out: a 5-byte header, the
 * TLS 1.2 explicit nonce for AES-GCM, the text, the TLS 1.3 inner type
 * and the tag. Returns the record size, 0 once the sequence is used up. */
size_t tls_record_seal(unsigned version, unsigned cipher, tls_traffic_t *k, unsigned type, const uint8_t *data,
                       size_t n, uint8_t *out);
/* Opens the record body after header in place and leaves the plaintext at
 * body. type and size come in as the header says and leave as the inner
 * content type and the plaintext size. */
bool tls_record_open(unsigned version, unsigned cipher, tls_traffic_t *k, const uint8_t header[5], uint8_t *body,
                     unsigned *type, unsigned *size);
/* TLS 1.3 key and IV of a traffic secret, section 7.3. */
void tls_traffic13(unsigned hash, unsigned cipher, tls_traffic_t *k, const uint8_t *secret);

/* ECDSA P-256 for CertificateVerify. The nonce is hedged: HMAC-SHA256 of
 * a per-connection secret seed, the private key and the hash, so neither
 * a repeated seed nor a weak one alone exposes the key. */
bool tls_ecdsa_nonce(const uint8_t seed[32], const uint8_t d[32], const uint8_t *hash, size_t hash_size,
                     uint8_t k[32]);
/* Ecdsa-Sig-Value: a SEQUENCE of two positive INTEGERs, at most 72 bytes. */
unsigned tls_ecdsa_der(const uint8_t r[32], const uint8_t s[32], uint8_t *out);

/* X25519, RFC 7748. */
typedef uint16_t fe_t[17];
typedef struct {
    uint8_t scalar[32];
    fe_t x, u, v, w, z, inverse;
    unsigned bit;
} tls_ladder_t;
/* Exactly 510 single-bit operations. Only read the result after completion. */
void tls_x_start(tls_ladder_t *job, const uint8_t key[32], const uint8_t point[32]);
bool tls_x_step(tls_ladder_t *job, unsigned budget);
bool tls_x_finish(tls_ladder_t *job, uint8_t result[32]);
/* The field arithmetic under it, mod 2^255 - 19, for Ed25519. Inputs are
 * any carried elements, outputs are carried: every limb at most 15 bits. */
void tls_fe_add(fe_t r, const fe_t a, const fe_t b);
void tls_fe_sub(fe_t r, const fe_t a, const fe_t b);
void tls_fe_mul(fe_t r, const fe_t a, const fe_t b);

/* RSA, RFC 8017. Moduli of 2048 to 4096 bits. The public operation is
 * variable time. Signing uses the CRT in constant time. */
enum { TLS_RSA_BYTES = 512, TLS_RSA_MIN = 256 };
typedef struct {
    uint16_t words, stage, bit;
    uint32_t e;
    uint32_t acc[BN_MAX], base[BN_MAX];
} tls_rsa_job_t;
/* n is the modulus without leading zeros. The job reads it again at each step. */
bool tls_rsa_start(tls_rsa_job_t *j, const uint8_t *n, size_t n_size, uint32_t e,
                   const uint8_t *sig, size_t sig_size);
bool tls_rsa_step(tls_rsa_job_t *j, const uint8_t *n, size_t n_size, unsigned budget);
/* salt < 0 checks PKCS#1 v1.5, else PSS with MGF1 of the same hash. */
bool tls_rsa_result(tls_rsa_job_t *j, const uint8_t *n, size_t n_size, int salt, unsigned hash_size,
                    const uint8_t *hash);

typedef struct {
    const uint8_t *n, *p, *q, *dp, *dq, *qinv;
    uint16_t n_size, half;              /* bytes of n and of each prime, half = n_size / 2 */
    uint16_t dp_size, dq_size, qinv_size; /* at most half */
    uint32_t e;
} tls_rsa_private_t;
typedef struct {
    uint16_t stage, bit;
    uint32_t r[3 * BN_MAX / 2];
} tls_rsa_sign_t;
/* The message representative, n_size bytes, in io. */
void tls_rsa_encode(const tls_rsa_private_t *key, int salt_size, const uint8_t *salt, unsigned hash_size,
                    const uint8_t *hash, uint8_t *io);
void tls_rsa_sign_start(tls_rsa_sign_t *j);
/* Replaces io with the signature once it returns true. */
bool tls_rsa_sign_step(tls_rsa_sign_t *j, const tls_rsa_private_t *key, uint8_t *io, unsigned budget);
